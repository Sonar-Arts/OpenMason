#include "core/value.hpp"

#include "json_util.hpp"  // libomformat's
#include "mason/lua_host.h"
#include "omo_json.hpp"  // libomformat's: the JSON layout of every file Open Mason writes

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace mason::editor {

namespace {

const Value kNull;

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

Value from_yyjson(yyjson_val* v) {
    switch (yyjson_get_type(v)) {
        case YYJSON_TYPE_BOOL: return yyjson_get_bool(v);
        case YYJSON_TYPE_NUM:
            if (yyjson_is_sint(v)) return static_cast<std::int64_t>(yyjson_get_sint(v));
            if (yyjson_is_uint(v) && yyjson_get_uint(v) <= static_cast<std::uint64_t>(INT64_MAX)) {
                return static_cast<std::int64_t>(yyjson_get_uint(v));
            }
            return yyjson_get_num(v);
        case YYJSON_TYPE_STR: return std::string(yyjson_get_str(v), yyjson_get_len(v));
        case YYJSON_TYPE_ARR: {
            Array a;
            a.reserve(yyjson_arr_size(v));
            yyjson_arr_iter it = yyjson_arr_iter_with(v);
            while (yyjson_val* e = yyjson_arr_iter_next(&it)) a.push_back(from_yyjson(e));
            return a;
        }
        case YYJSON_TYPE_OBJ: {
            Object o;
            o.reserve(yyjson_obj_size(v));
            yyjson_obj_iter it = yyjson_obj_iter_with(v);
            while (yyjson_val* k = yyjson_obj_iter_next(&it)) {
                o.emplace_back(std::string(yyjson_get_str(k), yyjson_get_len(k)), from_yyjson(yyjson_obj_iter_get_val(k)));
            }
            return o;
        }
        default: return {};
    }
}

void write(cenda::omformat::jackson::Writer& w, const Value& v) {
    if (const bool* b = v.boolean()) {
        w.boolean(*b);
    } else if (v.is_integer()) {
        w.integer(v.as_integer(0));
    } else if (v.is_number()) {
        w.number(v.as_number(0));
    } else if (const std::string* s = v.string()) {
        w.string(*s);
    } else if (const Array* a = v.array()) {
        w.begin_array();
        for (const Value& e : *a) write(w, e);
        w.end_array();
    } else if (const Object* o = v.object()) {
        w.begin_object();
        for (const auto& [key, field] : *o) {
            w.key(key);
            write(w, field);
        }
        w.end_object();
    } else {
        w.null();
    }
}

}  // namespace

bool Value::as_bool(bool fallback) const { return boolean() ? *boolean() : fallback; }

std::int64_t Value::as_integer(std::int64_t fallback) const {
    if (const auto* i = std::get_if<std::int64_t>(&data_)) return *i;
    if (const auto* d = std::get_if<double>(&data_); d && std::abs(*d) < 9.0e18) return static_cast<std::int64_t>(*d);
    return fallback;
}

double Value::as_number(double fallback) const {
    if (const auto* i = std::get_if<std::int64_t>(&data_)) return static_cast<double>(*i);
    if (const auto* d = std::get_if<double>(&data_)) return *d;
    return fallback;
}

std::string Value::as_string(std::string_view fallback) const { return string() ? *string() : std::string(fallback); }

const Value* Value::find(std::string_view key) const {
    if (const Object* o = object()) {
        for (const auto& [name, value] : *o) {
            if (name == key) return &value;
        }
    }
    return nullptr;
}

Value* Value::find(std::string_view key) { return const_cast<Value*>(std::as_const(*this).find(key)); }

const Value& Value::operator[](std::string_view key) const {
    const Value* v = find(key);
    return v ? *v : kNull;
}

Value& Value::set(std::string_view key, Value value) {
    if (is_null()) data_ = Object{};
    if (Value* existing = find(key)) return *existing = std::move(value);
    Object* o = object();
    if (!o) throw std::logic_error("set on a value that is no object");
    return o->emplace_back(std::string(key), std::move(value)).second;
}

void Value::erase(std::string_view key) {
    if (Object* o = object()) std::erase_if(*o, [&](const Field& f) { return f.first == key; });
}

const Value& Value::at_pointer(std::string_view pointer) const {
    const Value* at = this;
    while (!pointer.empty()) {
        if (pointer.front() != '/') return kNull;
        pointer.remove_prefix(1);
        const std::size_t end = std::min(pointer.find('/'), pointer.size());
        std::string token;
        for (std::size_t i = 0; i < end; ++i) {
            const bool escape = pointer[i] == '~' && i + 1 < end;
            token += escape ? (pointer[++i] == '1' ? '/' : '~') : pointer[i];
        }
        pointer.remove_prefix(end);
        if (const Array* a = at->array()) {
            std::size_t index = 0;
            const auto r = std::from_chars(token.data(), token.data() + token.size(), index);
            if (r.ec != std::errc{} || r.ptr != token.data() + token.size() || index >= a->size()) return kNull;
            at = &(*a)[index];
        } else {
            at = &(*at)[token];
        }
    }
    return *at;
}

std::string_view Value::kind() const {
    constexpr std::string_view names[] = {"null", "boolean", "integer", "number", "string", "array", "object"};
    return names[data_.index()];
}

std::optional<Value> parse_json(std::string_view text, std::string* error) {
    yyjson_read_err err{};
    // yyjson takes a mutable pointer but only writes with INSITU.
    const cenda::omformat::json::DocPtr doc(
        yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_ALLOW_BOM, nullptr, &err));
    if (!doc) {
        if (error) *error = std::string(err.msg ? err.msg : "malformed JSON") + " at byte " + std::to_string(err.pos);
        return std::nullopt;
    }
    return from_yyjson(yyjson_doc_get_root(doc.get()));
}

std::string write_json(const Value& value) {
    cenda::omformat::jackson::Writer w(false);
    write(w, value);
    return w.take();
}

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
