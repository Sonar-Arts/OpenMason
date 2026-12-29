#include "uidoc/op_json.hpp"

namespace mason::editor::uidoc {

ui::Value document_value(const Value& v) {
    if (const bool* b = v.boolean()) return *b;
    if (v.is_number()) return v.as_number(0);
    if (const std::string* s = v.string()) return *s;
    if (const Array* a = v.array()) {
        ui::Array out;
        for (const Value& e : *a) out.push_back(document_value(e));
        return out;
    }
    if (const Object* o = v.object()) {
        ui::ValueMap sorted;
        for (const auto& [key, field] : *o) sorted.insert_or_assign(key, document_value(field));
        return ui::value_of(sorted);
    }
    return {};
}

std::vector<std::pair<std::string, std::optional<ui::Value>>> clearing_fields(const Value& object) {
    std::vector<std::pair<std::string, std::optional<ui::Value>>> out;
    if (const Object* o = object.object()) {
        for (const auto& [key, field] : *o) out.emplace_back(key, field.is_null() ? std::nullopt : std::optional(document_value(field)));
    }
    return out;
}

Value tool_value(const ui::Value& v) {
    if (const bool* b = v.boolean()) return *b;
    if (const double* n = v.number()) return ui::is_integral(*n) ? Value(static_cast<std::int64_t>(*n)) : Value(*n);
    if (const std::string* s = v.string()) return *s;
    if (const ui::Array* a = v.array()) {
        Array out;
        for (const ui::Value& e : *a) out.push_back(tool_value(e));
        return out;
    }
    if (const ui::Object* o = v.object()) {
        Object out;
        for (const auto& [key, field] : *o) out.emplace_back(key, tool_value(field));
        return out;
    }
    return {};
}

Value tool_value(const ui::ValueMap& m) {
    Object out;
    for (const auto& [key, field] : m) out.emplace_back(key, tool_value(field));
    return out;
}

}  // namespace mason::editor::uidoc
