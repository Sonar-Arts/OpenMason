#include "core/value.hpp"

#include "mason/lua_host.h"

#include <bit>
#include <stdexcept>

namespace mason::editor {

namespace {

template <typename T>
void put(std::vector<std::uint8_t>& out, T v) {
    for (std::size_t i = 0; i < sizeof v; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

void put_string(std::vector<std::uint8_t>& out, std::string_view s) {
    out.push_back(CL_TAG_STRING);
    put(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

class Reader {
public:
    Reader(std::span<const std::uint8_t> bytes, std::size_t& at) : bytes_(bytes), at_(at) {}

    Value value(int depth) {
        if (depth > CL_MAX_DEPTH) throw std::runtime_error("value nested too deep");
        const std::uint8_t tag = take(1)[0];
        switch (tag) {
            case CL_TAG_NIL: return {};
            case CL_TAG_FALSE: return false;
            case CL_TAG_TRUE: return true;
            case CL_TAG_NUMBER: return std::bit_cast<double>(number<std::uint64_t>());
            case CL_TAG_INTEGER: return static_cast<std::int64_t>(number<std::uint64_t>());
            case CL_TAG_STRING: return string();
            case CL_TAG_ARRAY: {
                Array a;
                for (std::uint32_t n = number<std::uint32_t>(); n > 0; --n) a.push_back(value(depth + 1));
                return a;
            }
            case CL_TAG_MAP: {
                Object o;
                for (std::uint32_t n = number<std::uint32_t>(); n > 0; --n) {
                    if (take(1)[0] != CL_TAG_STRING) throw std::runtime_error("map key is no string");
                    std::string key = string();
                    o.emplace_back(std::move(key), value(depth + 1));
                }
                return o;
            }
            default: throw std::runtime_error("unknown value tag " + std::to_string(tag));
        }
    }

private:
    std::span<const std::uint8_t> take(std::size_t n) {
        if (bytes_.size() - at_ < n) throw std::runtime_error("value truncated");
        at_ += n;
        return bytes_.subspan(at_ - n, n);
    }
    template <typename T>
    T number() {
        T v = 0;
        const auto b = take(sizeof v);
        for (std::size_t i = 0; i < sizeof v; ++i) v |= static_cast<T>(b[i]) << (8 * i);
        return v;
    }
    std::string string() {
        const auto b = take(number<std::uint32_t>());
        return {b.begin(), b.end()};
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t& at_;
};

}  // namespace

void encode(const Value& v, std::vector<std::uint8_t>& out) {
    if (const bool* b = v.boolean()) {
        out.push_back(*b ? CL_TAG_TRUE : CL_TAG_FALSE);
    } else if (v.is_integer()) {
        out.push_back(CL_TAG_INTEGER);
        put(out, static_cast<std::uint64_t>(v.as_integer(0)));
    } else if (v.is_number()) {
        out.push_back(CL_TAG_NUMBER);
        put(out, std::bit_cast<std::uint64_t>(v.as_number(0)));
    } else if (const std::string* s = v.string()) {
        put_string(out, *s);
    } else if (const Array* a = v.array()) {
        out.push_back(CL_TAG_ARRAY);
        put(out, static_cast<std::uint32_t>(a->size()));
        for (const Value& e : *a) encode(e, out);
    } else if (const Object* o = v.object()) {
        out.push_back(CL_TAG_MAP);
        put(out, static_cast<std::uint32_t>(o->size()));
        for (const auto& [key, field] : *o) {
            put_string(out, key);
            encode(field, out);
        }
    } else {
        out.push_back(CL_TAG_NIL);
    }
}

Value decode(std::span<const std::uint8_t> bytes, std::size_t& at) { return Reader(bytes, at).value(0); }

}  // namespace mason::editor
