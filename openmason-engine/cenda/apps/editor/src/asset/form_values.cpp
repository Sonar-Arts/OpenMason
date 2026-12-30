#include "asset/form_values.hpp"

#include <algorithm>

namespace mason::editor::asset {

Value packed(const Value& v, std::string_view mark) {
    if (const Array* a = v.array()) {
        if (a->empty()) return Object{{std::string(kEmptyList), true}};
        Array out;
        out.reserve(a->size());
        for (const Value& e : *a) out.push_back(packed(e, mark));
        return out;
    }
    if (const Object* o = v.object()) {
        Object out;
        out.reserve(o->size() + 1);
        Array names;
        for (const auto& [key, e] : *o) {
            out.emplace_back(key, packed(e, mark));
            if (!e.is_null()) names.push_back(key);
        }
        if (!mark.empty() && !names.empty()) out.emplace_back(mark, std::move(names));
        return out;
    }
    return v;
}

Value with_marked_nulls(const Value& v) {
    if (v.is_null()) return Object{{std::string(kNull), true}};
    Value out = v;
    if (Array* const a = out.array()) {
        for (Value& e : *a) e = with_marked_nulls(e);
    } else if (Object* const o = out.object()) {
        for (Field& f : *o) f.second = with_marked_nulls(f.second);
    }
    return out;
}

Value without_marked_nulls(Value v) {
    if (Array* const a = v.array()) {
        for (Value& e : *a) e = without_marked_nulls(std::move(e));
    } else if (Object* const o = v.object()) {
        if (o->size() == 1 && o->front().first == kNull) return {};
        for (Field& f : *o) f.second = without_marked_nulls(std::move(f.second));
    }
    return v;
}

namespace {

// On the way through a script null is lost.
bool untouched(const Value& now, const Value& before) {
    if (now.is_number()) return before.is_number() && now.as_number(0) == before.as_number(0) && now.is_integer() == before.is_integer();
    if (const Array* const a = now.array()) {
        const Array* const old = before.array();
        if (!old || a->size() > old->size()) return false;
        for (std::size_t i = 0; i < old->size(); ++i) {
            if (i < a->size() ? !untouched((*a)[i], (*old)[i]) : !(*old)[i].is_null()) return false;
        }
        return true;
    }
    if (const Object* const o = now.object()) {
        const Object* const old = before.object();
        return old && std::ranges::all_of(*o, [&](const Field& f) { return before.find(f.first) != nullptr; }) && std::ranges::all_of(*old, [&](const Field& f) {
            const Value* const v = now.find(f.first);
            return v ? untouched(*v, f.second) : f.second.is_null();
        });
    }
    return now == before;
}

const Schema* schema_of(const Schema* s, std::string_view key) {
    if (!s) return nullptr;
    const auto it = std::ranges::find_if(s->properties, [&](const auto& p) { return p.first == key; });
    return it == s->properties.end() ? nullptr : &it->second;
}

Object unpacked_fields(Object fields, const Value& before, const Schema* schema) {
    const auto marked = [&](std::string_view mark) {
        const auto it = std::ranges::find(fields, mark, &Field::first);
        if (it == fields.end()) return Array{};
        Array names = it->second.array() ? std::move(*it->second.array()) : Array{};
        fields.erase(it);
        return names;
    };
    const Array wanted = marked(kOrder), usual = marked(kFormOrder);
    std::ranges::sort(fields, {}, &Field::first);
    Object out;
    out.reserve(fields.size());
    const auto take = [&](const std::string& key) {
        const auto it = std::ranges::find(fields, key, &Field::first);
        if (it == fields.end()) return;
        out.emplace_back(key, unpacked(std::move(it->second), before[key], schema_of(schema, key)));
        fields.erase(it);
    };
    for (const Value& name : wanted) take(name.as_string());
    if (schema && wanted.empty()) {
        for (const auto& [key, s] : schema->properties) take(key);
    }
    for (const Value& name : usual) take(name.as_string());
    if (const Object* old = before.object()) {
        for (const auto& [key, v] : *old) take(key);
    }
    while (!fields.empty()) take(std::string(fields.front().first));
    return out;
}

}  // namespace

Value unpacked(Value v, const Value& before, const Schema* schema) {
    using Type = Schema::Type;
    const Type wanted = schema ? schema->type : Type::any;
    if (v.is_number()) {
        if (wanted == Type::number) return v.as_number(0);
        if (wanted == Type::integer && static_cast<double>(v.as_integer(0)) == v.as_number(0)) return v.as_integer(0);
        return v;
    }
    Value now = std::move(v);
    if (Array* a = now.array()) {
        const Array* const old = before.array();
        const Schema* const element = schema && !schema->items.empty() ? &schema->items.front() : nullptr;
        for (std::size_t i = 0; i < a->size(); ++i) (*a)[i] = unpacked(std::move((*a)[i]), old && i < old->size() ? (*old)[i] : Value(), element);
    } else if (Object* o = now.object()) {
        if (o->size() == 1 && o->front().first == kEmptyList) return Array{};
        if (o->empty() && (wanted == Type::array || (!schema && before.array()))) return Array{};
        now = unpacked_fields(std::move(*o), before, schema);
    } else {
        return now;
    }
    return !schema && untouched(now, before) ? before : now;
}

std::pair<std::string, std::string> parted(const std::string& pointer) {
    const std::size_t slash = pointer.rfind('/');
    std::string name;
    for (std::size_t i = slash + 1; i < pointer.size(); ++i) {
        const bool escape = pointer[i] == '~' && i + 1 < pointer.size();
        name += escape ? (pointer[++i] == '1' ? '/' : '~') : pointer[i];
    }
    return {pointer.substr(0, slash), name};
}

Value* object_at(Value& root, const std::string& pointer, bool make) {
    if (pointer.empty()) {
        if (make && !root.object()) root = Object{};
        return root.object() ? &root : nullptr;
    }
    const auto [above, name] = parted(pointer);
    Value* const holder = object_at(root, above, make);
    if (!holder) return nullptr;
    Value* v = holder->find(name);
    if (make && (!v || !v->object())) v = &holder->set(name, Object{});
    return v && v->object() ? v : nullptr;
}

void arrange(Value& object, const std::vector<std::string>& order) {
    Object out;
    for (const std::string& key : order) {
        if (Value* v = object.find(key)) {
            out.emplace_back(key, std::move(*v));
            object.erase(key);
        }
    }
    for (Field& f : *object.object()) out.push_back(std::move(f));
    object = std::move(out);
}

void prune(Value& root, std::string pointer, const Value& before) {
    for (bool own = true; !pointer.empty(); own = false) {
        const auto [above, name] = parted(pointer);
        Value* const holder = object_at(root, above, false);
        const Value* const v = holder ? holder->find(name) : nullptr;
        if (!v || !v->object() || !v->object()->empty() || (!own && before.at_pointer(pointer).object())) return;
        holder->erase(name);
        pointer = above;
    }
}

}  // namespace mason::editor::asset
