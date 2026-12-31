#include "omformat/value.hpp"

#include "json_util.hpp"
#include "omo_json.hpp"  // the layout

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace cenda::omformat {

namespace {

const Value kNull;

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

void write(jackson::Writer& w, const Value& v) {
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
    const json::DocPtr doc(
        yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_ALLOW_BOM, nullptr, &err));
    if (!doc) {
        if (error) *error = std::string(err.msg ? err.msg : "malformed JSON") + " at byte " + std::to_string(err.pos);
        return std::nullopt;
    }
    return from_yyjson(yyjson_doc_get_root(doc.get()));
}

std::string write_json(const Value& value) {
    jackson::Writer w(false);
    write(w, value);
    return w.take();
}

}  // namespace cenda::omformat
