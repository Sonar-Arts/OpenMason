#include "agent/loose_args.hpp"

#include "agent/json_text.hpp"

namespace mason::editor::agent {

double loose_number(const Value& v) {
    if (const std::string* const s = v.string()) {
        const auto read = parse_json(*s);
        return read && read->is_number() ? read->as_number(0) : 0;
    }
    return v.boolean() ? (*v.boolean() ? 1 : 0) : v.as_number(0);
}

bool loose_flag(const Value& v) {
    if (v.string()) return *v.string() == "true";
    return v.is_number() ? v.as_number(0) != 0 : v.as_bool(false);
}

std::string loose_text(const Value& v) {
    if (v.string()) return *v.string();
    return v.is_null() || v.array() || v.object() ? std::string() : compact_json(v);
}

std::vector<std::string> loose_texts(const Value& v) {
    std::vector<std::string> out;
    if (v.is_null()) return out;
    if (!v.array()) return {loose_text(v)};
    for (const Value& e : *v.array()) out.push_back(loose_text(e));
    return out;
}

Value without_nulls(Value v) {
    if (Object* const o = v.object()) {
        std::erase_if(*o, [](const Field& f) { return f.second.is_null(); });
        for (auto& [name, value] : *o) value = without_nulls(std::move(value));
    } else if (Array* const a = v.array()) {
        for (Value& e : *a) e = without_nulls(std::move(e));
    }
    return v;
}

}  // namespace mason::editor::agent
