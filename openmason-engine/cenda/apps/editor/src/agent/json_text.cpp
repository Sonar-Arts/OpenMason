#include "agent/json_text.hpp"

#include "json_util.hpp"  // libomformat's

#include <charconv>
#include <cmath>
#include <stdexcept>

namespace mason::editor::agent {

namespace {

yyjson_mut_val* to_yy(yyjson_mut_doc* doc, const Value& v) {
    if (const bool* b = v.boolean()) return yyjson_mut_bool(doc, *b);
    if (v.is_integer()) return yyjson_mut_sint(doc, v.as_integer(0));
    if (v.is_number()) {
        const double n = v.as_number(0);
        return std::isfinite(n) ? yyjson_mut_real(doc, n) : yyjson_mut_null(doc);
    }
    if (const std::string* s = v.string()) return yyjson_mut_strncpy(doc, s->data(), s->size());
    if (const Array* a = v.array()) {
        yyjson_mut_val* const out = yyjson_mut_arr(doc);
        for (const Value& e : *a) yyjson_mut_arr_append(out, to_yy(doc, e));
        return out;
    }
    if (const Object* o = v.object()) {
        yyjson_mut_val* const out = yyjson_mut_obj(doc);
        for (const auto& [name, value] : *o) yyjson_mut_obj_add(out, yyjson_mut_strncpy(doc, name.data(), name.size()), to_yy(doc, value));
        return out;
    }
    return yyjson_mut_null(doc);
}

}  // namespace

std::string compact_json(const Value& value) {
    const cenda::omformat::json::MutDocPtr doc(yyjson_mut_doc_new(nullptr));
    if (!doc) throw std::bad_alloc();
    yyjson_mut_doc_set_root(doc.get(), to_yy(doc.get(), value));
    std::size_t length = 0;
    yyjson_write_err error{};
    const cenda::omformat::json::CharPtr text(yyjson_mut_write_opts(doc.get(), YYJSON_WRITE_ALLOW_INVALID_UNICODE, nullptr, &length, &error));
    if (!text) throw std::runtime_error(std::string("no JSON: ") + (error.msg ? error.msg : "?"));
    return {text.get(), length};
}

Value exact(float number) {
    if (!std::isfinite(number)) return number;
    char text[48];
    const auto end = std::to_chars(text, text + sizeof text, number).ptr;
    double out = 0;
    std::from_chars(text, end, out);
    return out;
}

Value exact(std::span<const float> numbers) {
    Array out;
    out.reserve(numbers.size());
    for (const float n : numbers) out.push_back(exact(n));
    return out;
}

}  // namespace mason::editor::agent
