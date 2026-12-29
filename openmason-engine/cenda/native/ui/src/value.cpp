#include "value.hpp"

#include "mason/lua_host.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace mason::ui {

const Value* Value::field(std::string_view key) const {
    const Object* o = object();
    if (o == nullptr) return nullptr;
    const auto it = std::ranges::find(*o, key, &Field::first);
    return it == o->end() ? nullptr : &it->second;
}

std::string_view Value::type_name() const {
    static constexpr std::string_view kNames[] = {"null", "boolean", "number", "string", "array", "object"};
    return kNames[data_.index()];
}

bool operator==(const Value& a, const Value& b) {
    if (a.data_.index() != b.data_.index()) return false;
    if (const Array* x = a.array()) return x == b.array() || *x == *b.array();
    if (const Object* x = a.object()) {
        const Object* y = b.object();
        return x == y || (x->size() == y->size() && std::ranges::all_of(*x, [&, i = std::size_t{0}](const Field& f) mutable {
            const Field& same_place = (*y)[i++];  // mostly
            const Value* other = same_place.first == f.first ? &same_place.second : b.field(f.first);
            return other != nullptr && f.second == *other;
        }));
    }
    return a.data_ == b.data_;
}

bool is_integral(double n) { return n == std::rint(n) && std::abs(n) <= 9007199254740992.0; }

namespace {

// Java's Double/Float.toString: shortest digits that round-trip, at least one decimal, scientific outside
// [1e-3, 1e7).
template <typename T>
std::string java_number(T n) {
    if (std::isnan(n)) return "NaN";
    if (std::isinf(n)) return n > 0 ? "Infinity" : "-Infinity";
    if (n == 0) return std::signbit(n) ? "-0.0" : "0.0";
    char buf[64];
    const T magnitude = std::abs(n);
    const bool plain = magnitude >= static_cast<T>(1e-3) && magnitude < static_cast<T>(1e7);
    const auto end = std::to_chars(buf, buf + sizeof buf, n, plain ? std::chars_format::fixed : std::chars_format::scientific);
    std::string text(buf, end.ptr);
    if (plain) return text.find('.') == std::string::npos ? text + ".0" : text;
    // "1e+07" -> "1.0E7", "1.5e-05" -> "1.5E-5"
    const std::size_t e = text.find('e');
    std::string mantissa = text.substr(0, e);
    if (mantissa.find('.') == std::string::npos) mantissa += ".0";
    return mantissa + "E" + std::to_string(std::stoi(text.substr(e + 1)));
}

template <typename T>
void put(std::vector<uint8_t>& out, T value) {
    static_assert(std::endian::native == std::endian::little);
    const auto* p = reinterpret_cast<const uint8_t*>(&value);
    out.insert(out.end(), p, p + sizeof value);
}

void put_text(std::vector<uint8_t>& out, std::string_view s) {
    put(out, static_cast<uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

struct Reader {
    std::span<const uint8_t> bytes;
    std::size_t& at;
    int max_depth;

    const uint8_t* take(std::size_t n) {
        if (n > bytes.size() - at) throw std::runtime_error("encoded value is truncated");
        const uint8_t* p = bytes.data() + at;
        at += n;
        return p;
    }

    template <typename T>
    T get() {
        T value;
        std::memcpy(&value, take(sizeof value), sizeof value);
        return value;
    }

    std::string text() {
        const auto n = get<uint32_t>();
        return std::string(reinterpret_cast<const char*>(take(n)), n);
    }

    // An element count: every element takes at least a byte, so a corrupt count cannot reserve memory.
    std::size_t count() {
        const auto n = get<uint32_t>();
        if (n > bytes.size() - at) throw std::runtime_error("encoded value is truncated");
        return n;
    }

    Value value(int depth) {
        if (depth > max_depth) throw std::runtime_error("encoded value is nested too deep");
        const uint8_t tag = *take(1);
        switch (tag) {
            case CL_TAG_NIL: return {};
            case CL_TAG_FALSE: return false;
            case CL_TAG_TRUE: return true;
            case CL_TAG_NUMBER: return get<double>();
            case CL_TAG_INTEGER: return static_cast<double>(get<int64_t>());
            case CL_TAG_STRING: return text();
            case CL_TAG_ARRAY: {
                Array items(count());
                for (Value& item : items) item = value(depth + 1);
                return items;
            }
            case CL_TAG_MAP: {
                Object fields(count());
                for (Field& f : fields) {
                    if (*take(1) != CL_TAG_STRING) throw std::runtime_error("map key is not a string");
                    f.first = text();
                    f.second = value(depth + 1);
                }
                return fields;
            }
            default: throw std::runtime_error("unknown value tag " + std::to_string(tag));
        }
    }
};

}  // namespace

std::string java_text(double n) { return java_number(n); }
std::string java_text(float n) { return java_number(n); }

std::string java_text(const Value& v) {
    if (const std::string* s = v.string()) return "Str[value=" + *s + "]";
    if (const double* n = v.number()) return "Num[value=" + java_text(*n) + "]";
    if (const bool* b = v.boolean()) return *b ? "Bool[value=true]" : "Bool[value=false]";
    if (v.is_null()) return "Null[]";
    std::string out;
    const auto item = [&out](const std::string& s) { out += (out.empty() ? "" : ", ") + s; };
    if (const Array* a = v.array()) {
        for (const Value& x : *a) item(java_text(x));
        return "Arr[items=[" + out + "]]";
    }
    for (const Field& f : *v.object()) item(f.first + "=" + java_text(f.second));
    return "Obj[fields={" + out + "}]";
}

void encode(const Value& value, std::vector<uint8_t>& out) {
    if (value.is_null()) {
        out.push_back(CL_TAG_NIL);
    } else if (const bool* b = value.boolean()) {
        out.push_back(*b ? CL_TAG_TRUE : CL_TAG_FALSE);
    } else if (const double* n = value.number(); n != nullptr && is_integral(*n)) {  // Lua shows 3, not 3.0
        out.push_back(CL_TAG_INTEGER);
        put(out, static_cast<int64_t>(*n));
    } else if (n != nullptr) {
        out.push_back(CL_TAG_NUMBER);
        put(out, *n);
    } else if (const std::string* s = value.string()) {
        out.push_back(CL_TAG_STRING);
        put_text(out, *s);
    } else if (const Array* a = value.array()) {
        out.push_back(CL_TAG_ARRAY);
        put(out, static_cast<uint32_t>(a->size()));
        for (const Value& item : *a) encode(item, out);
    } else {
        const Object& o = *value.object();
        out.push_back(CL_TAG_MAP);
        put(out, static_cast<uint32_t>(o.size()));
        for (const Field& f : o) {
            out.push_back(CL_TAG_STRING);
            put_text(out, f.first);
            encode(f.second, out);
        }
    }
}

Value decode(std::span<const uint8_t> bytes, std::size_t& at, int max_depth) {
    static_assert(kValueDepth == CL_MAX_DEPTH);
    return Reader{bytes, at, max_depth}.value(0);
}

}  // namespace mason::ui
