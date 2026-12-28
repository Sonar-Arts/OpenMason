#include "plugin/schema.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr std::string_view kTypes[] = {"any", "boolean", "integer", "number", "string", "array", "object"};
constexpr std::string_view kFormats[] = {"folder", "file", "multiline", "color"};

[[noreturn]] void refuse(const std::string& where, std::string_view why) {
    throw std::invalid_argument(std::format("{}: {}", where, why));
}

std::string text(const std::string& where, const Value& v) {
    if (!v.string()) refuse(where, "must be a string");
    return *v.string();
}

double number(const std::string& where, const Value& v) {
    if (!v.is_number()) refuse(where, "must be a number");
    return v.as_number(0);
}

std::string label(const Value& v) { return v.string() ? *v.string() : write_json(v); }

}  // namespace

Schema Schema::parse(const Value& json, const std::string& where) {
    if (!json.object()) refuse(where, "must be an object");
    Schema s;
    const auto set_type = [&](const Value& v) {
        const std::string name = text(where + "/type", v);
        if (name == "null") {
            s.nullable = true;
            return;
        }
        const auto it = std::ranges::find(kTypes, name);
        if (it == std::end(kTypes) || it == std::begin(kTypes)) refuse(where + "/type", "unknown type '" + name + "'");
        if (s.type != Type::any) refuse(where + "/type", "more than one type besides null");
        s.type = static_cast<Type>(it - std::begin(kTypes));
    };
    for (const auto& [key, v] : *json.object()) {
        const std::string at = where + "/" + key;
        if (key == "type") {
            if (const Array* several = v.array()) std::ranges::for_each(*several, set_type);
            else set_type(v);
        } else if (key == "title") {
            s.title = text(at, v);
        } else if (key == "description") {
            s.description = text(at, v);
        } else if (key == "format") {
            s.format = text(at, v);
            if (std::ranges::find(kFormats, s.format) == std::end(kFormats)) refuse(at, "unknown format '" + s.format + "'");
        } else if (key == "default") {
            s.fallback = v;
        } else if (key == "enum") {
            if (!v.array() || v.array()->empty()) refuse(at, "must be a list of values");
            s.choices = *v.array();
        } else if (key == "minimum") {
            s.minimum = number(at, v);
        } else if (key == "maximum") {
            s.maximum = number(at, v);
        } else if (key == "properties") {
            if (!v.object()) refuse(at, "must be an object");
            for (const auto& [name, property] : *v.object()) s.properties.emplace_back(name, parse(property, at + "/" + name));
        } else if (key == "required") {
            if (!v.array()) refuse(at, "must be a list of names");
            for (const Value& name : *v.array()) s.required.push_back(text(at, name));
        } else if (key == "items") {
            s.items.push_back(parse(v, at));
        } else if (!key.starts_with("x-") && !key.starts_with("$")) {
            refuse(at, "is not supported");
        }
    }
    if (!s.properties.empty() && s.type != Type::object) refuse(where, "properties need type \"object\"");
    if (!s.items.empty() && s.type != Type::array) refuse(where, "items need type \"array\"");
    if (!s.fallback.is_null()) {
        if (const auto wrong = s.check(s.fallback); !wrong.empty()) refuse(where + "/default", wrong.front());
    }
    return s;
}

std::vector<std::string> Schema::check(const Value& value) const {
    std::vector<std::string> out;
    check(value, {}, out);
    return out;
}

void Schema::check(const Value& value, const std::string& where, std::vector<std::string>& out) const {
    const auto wrong = [&](const std::string& why) { out.push_back((where.empty() ? "/" : where) + ": " + why); };
    if (value.is_null() && nullable) return;
    const bool whole = value.is_integer() ||
                       (value.is_number() && value.as_number(0) == static_cast<double>(value.as_integer(0)));
    const bool fits = type == Type::any || (type == Type::integer && whole) || (type == Type::number && value.is_number()) ||
                      kTypes[static_cast<std::size_t>(type)] == value.kind();
    if (!fits) {
        wrong(std::format("must be {}, not {}", kTypes[static_cast<std::size_t>(type)], value.kind()));
        return;
    }
    if (!choices.empty() && std::ranges::find(choices, value) == choices.end()) {
        std::string list;
        for (const Value& c : choices) list += (list.empty() ? "" : ", ") + label(c);
        wrong("must be one of " + list);
    }
    if (value.is_number()) {
        if (value.as_number(0) < minimum) wrong(std::format("must be at least {}", minimum));
        if (value.as_number(0) > maximum) wrong(std::format("must be at most {}", maximum));
    }
    for (const std::string& name : required) {
        if (value.object() && !value.find(name)) wrong("needs " + name);
    }
    for (const auto& [name, property] : properties) {
        if (const Value* field = value.find(name)) property.check(*field, where + "/" + name, out);
    }
    if (const Array* a = value.array(); a && !items.empty()) {
        for (std::size_t i = 0; i < a->size(); ++i) items.front().check((*a)[i], where + "/" + std::to_string(i), out);
    }
}

Value Schema::defaults() const {
    if (!fallback.is_null() || type != Type::object) return fallback;
    Value out{Object{}};
    for (const auto& [name, property] : properties) {
        if (Value v = property.defaults(); !v.is_null() && !(v.object() && v.object()->empty())) out.set(name, std::move(v));
    }
    return out;
}

}  // namespace mason::editor
