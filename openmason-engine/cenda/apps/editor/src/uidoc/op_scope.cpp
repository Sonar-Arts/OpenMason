// How an op reads its fields and finds what they name (op_catalog.hpp).
#include "omui.hpp"
#include "uidoc/inspector.hpp"
#include "uidoc/op_catalog.hpp"
#include "uidoc/op_json.hpp"

#include <algorithm>
#include <limits>

namespace mason::editor::uidoc {

namespace {

// The source of a component that is embedded in `owner`; null: it is not, or cannot be read.
ArchivePtr embedded(const author::Archive& owner, const std::string& id) {
    const author::Dependency* row = owner.dependencies.find(id);
    if (row == nullptr || !row->embedded() || !row->entry) return nullptr;
    const auto bytes = owner.assets.find(*row->entry);
    if (bytes == owner.assets.end()) return nullptr;
    try {
        return std::make_shared<const author::Archive>(author::read_omui(bytes->second.text()).archive);
    } catch (const std::exception&) {
        return nullptr;
    }
}

bool short_integer(const Value& v) {
    const std::int64_t n = v.as_integer(0);
    return v.is_integer() && n >= std::numeric_limits<int>::min() && n <= std::numeric_limits<int>::max();
}

bool filled(const Value& v) { return v.string() != nullptr && !blank(*v.string()); }

}  // namespace

bool blank(std::string_view s) { return s.find_first_not_of(" \t\n\v\f\r\x1c\x1d\x1e\x1f") == std::string_view::npos; }

bool given(const Value& o, std::string_view field) { return !o[field].is_null(); }

std::string text_of(const Value& v) {
    if (const std::string* s = v.string()) return *s;
    if (const bool* b = v.boolean()) return *b ? "true" : "false";
    if (v.is_integer()) return std::to_string(v.as_integer(0));
    if (v.is_number()) return ui::java_text(v.as_number(0));
    return v.is_null() ? "null" : "";
}

std::vector<std::string> texts(const Value& o, std::string_view field) {
    std::vector<std::string> out;
    if (const Array* a = o[field].array()) for (const Value& s : *a) out.push_back(text_of(s));
    return out;
}

std::optional<ui::Value> value_or_none(const Value& o, std::string_view field) {
    return given(o, field) ? std::optional(document_value(o[field])) : std::nullopt;
}

std::string_view expected(Shape s) {
    switch (s) {
        case Shape::string: return "a string";
        case Shape::nullable_string: return "a string or null";
        case Shape::integer: return "an integer";
        case Shape::boolean: return "true or false";
        case Shape::any: return "any JSON value";
        case Shape::object: return "a JSON object";
        case Shape::strings: return "an array of strings";
        case Shape::key: return "an element key or $alias";
        case Shape::keys: return "an element key or an array of them";
        case Shape::rule: return "a rule index or its selector";
        case Shape::bindings: return "an array of {target, path, mode?, converter?}";
    }
    return {};
}

bool accepts(Shape s, const Value& v) {
    const Array* a = v.array();
    switch (s) {
        case Shape::string:
        case Shape::key: return filled(v);
        case Shape::nullable_string: return v.is_null() || v.string() != nullptr;
        case Shape::integer: return short_integer(v);
        case Shape::boolean: return v.boolean() != nullptr;
        case Shape::any: return true;
        case Shape::object: return v.object() != nullptr;
        case Shape::strings: return a != nullptr && std::ranges::all_of(*a, filled);
        case Shape::keys: return filled(v) || (a != nullptr && !a->empty() && std::ranges::all_of(*a, filled));
        case Shape::rule: return short_integer(v) || filled(v);
        case Shape::bindings: return a != nullptr;
    }
    return false;
}

std::string OpScope::key(const Value& o, std::string_view field) const { return resolve(text(o, field)).front(); }

Keys OpScope::keys(const Value& o, std::string_view field) const {
    const Array* list = o[field].array();
    if (list == nullptr) return resolve(text(o, field));
    Keys out;
    for (const Value& k : *list) for (std::string& key : resolve(text_of(k))) out.push_back(std::move(key));
    return out;
}

Keys OpScope::resolve(const std::string& raw) const {
    if (raw.starts_with('#')) {
        try {
            return {resolve_key(*edit.root(), raw)};
        } catch (const std::invalid_argument& e) {
            throw Refused(e.what());
        }
    }
    if (!raw.starts_with('$')) return {raw};
    const std::string alias(head_of(std::string_view(raw).substr(1)));
    const auto bound = aliases_.find(alias);
    if (bound == aliases_.end() || bound->second.empty()) throw Refused("$" + alias + " is not bound (the op that binds it created nothing)");
    Keys out = bound->second;
    for (std::string& key : out) key += raw.substr(1 + alias.size());
    return out;
}

const ui::Node& OpScope::document_node(const std::string& key, std::string_view what) const {
    if (is_inner(key)) {
        throw Refused(std::string(what) + " works on document elements; '" + key + "' is inside a component instance (use set_prop/set_style/set_classes to override it," +
                      " reset_override to reset it)");
    }
    return edit.require(key);
}

Keys OpScope::document_nodes(Keys keys, std::string_view what) const {
    for (const std::string& k : keys) document_node(k, what);
    return keys;
}

ArchivePtr OpScope::component(const std::string& id, const ArchivePtr& owner, const ArchivePtr& document) const {
    ArchivePtr found = embedded(*owner, id);
    if (found == nullptr && owner != document) found = embedded(*document, id);  // an export that collected everything has them all there
    return found != nullptr || !sources.archive ? found : sources.archive(id);
}

void OpScope::require_inner(const std::string& key) const {
    std::vector<std::string> parts;
    for (std::size_t from = 0; from <= key.size();) {
        const std::size_t end = std::min(key.find('/', from), key.size());
        parts.push_back(key.substr(from, end - from));
        from = end + 1;
    }
    while (parts.size() > 1 && parts.back().empty()) parts.pop_back();

    const ui::Node* instance = &edit.require(parts.front());
    if (!instance->instance) {
        throw Refused("'" + parts.front() + "' is not a component instance, so '" + key + "' names nothing (internal keys are <instance>/<node>)");
    }
    const ArchivePtr document(ArchivePtr(), &edit.doc);  // not owned
    ArchivePtr owner = document;                         // whose table lists the component of `instance`
    std::string path = parts.front();
    for (std::size_t i = 1; i < parts.size(); i++) {
        const std::string& id = instance->instance->component;
        const ArchivePtr source = component(id, owner, document);
        if (source == nullptr) return;
        const ui::Node* n = find(*source->document.root, parts[i]);
        if (n == nullptr) {
            throw Refused("Component " + id + " has no element '" + parts[i] + "'; its elements: " + ui::bracketed(ids(*source->document.root)) +
                          " (ui_tree with internals:true lists keys)");
        }
        path += "/" + parts[i];
        if (i + 1 < parts.size() && !n->instance) throw Refused("'" + path + "' is a " + n->type + ", not a nested component instance, so '" + key + "' names nothing");
        owner = source;  // which holds `n`
        instance = n;
    }
}

Place OpScope::place(const Value& o) const {
    for (const std::string_view side : {std::string_view("before"), std::string_view("after")}) {
        if (!given(o, side)) continue;
        const std::string sibling = key(o, side);
        document_node(sibling, side);
        std::optional<Place> at = locate(*edit.root(), sibling);
        if (!at) throw Refused("The root has no siblings; use parent instead of " + std::string(side));
        if (side == "after") at->index++;
        return *at;
    }
    const std::string parent = given(o, "parent") ? key(o, "parent") : edit.root()->id;
    document_node(parent, "parent");
    const int index = given(o, "index") ? whole(o, "index") : kLast;
    if (index < 0) throw Refused("index must be 0 or more");
    return {parent, text_or_none(o, "slot"), index};
}

}  // namespace mason::editor::uidoc
