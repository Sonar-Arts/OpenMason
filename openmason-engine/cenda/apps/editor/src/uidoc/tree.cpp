#include "uidoc/tree.hpp"

#include "vocabulary.hpp"

#include <algorithm>
#include <charconv>

namespace mason::editor::uidoc {

namespace {

// Calls fn(slot, list) for the children ("") and every slot, until one returns true.
template <typename Fn>
bool any_list(const ui::Node& n, Fn&& fn) {
    if (fn(std::string_view(), n.children)) return true;
    if (n.instance) {
        for (const auto& [slot, list] : n.instance->slots) {
            if (fn(std::string_view(slot), list)) return true;
        }
    }
    return false;
}

bool collect_path(const ui::Node& n, std::string_view id, Keys& out) {
    out.push_back(n.id);
    if (n.id == id) return true;
    if (any_list(n, [&](std::string_view, const ui::NodeList& list) {
            return std::ranges::any_of(list, [&](const NodePtr& c) { return collect_path(*c, id, out); });
        })) {
        return true;
    }
    out.pop_back();
    return false;
}

bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

std::string cut(std::string s, std::size_t reserve) {
    if (s.size() > 64 - reserve) s.resize(64 - reserve);
    return s;
}

}  // namespace

const ui::Node* find(const ui::Node& root, std::string_view id) {
    if (root.id == id) return &root;
    const ui::Node* hit = nullptr;
    any_list(root, [&](std::string_view, const ui::NodeList& list) {
        return std::ranges::any_of(list, [&](const NodePtr& c) { return (hit = find(*c, id)) != nullptr; });
    });
    return hit;
}

NodePtr find(const NodePtr& root, std::string_view id) {
    if (root->id == id) return root;
    NodePtr hit;
    any_list(*root, [&](std::string_view, const ui::NodeList& list) {
        return std::ranges::any_of(list, [&](const NodePtr& c) { return (hit = find(c, id)) != nullptr; });
    });
    return hit;
}

std::optional<Place> locate(const ui::Node& root, std::string_view id) {
    std::optional<Place> at;
    any_list(root, [&](std::string_view slot, const ui::NodeList& list) {
        for (std::size_t i = 0; i < list.size() && !at; i++) {
            if (list[i]->id == id) at = Place{root.id, std::string(slot), static_cast<int>(i)};
            else at = locate(*list[i], id);
        }
        return at.has_value();
    });
    return at;
}

Keys path_to(const ui::Node& root, std::string_view id) {
    Keys out;
    collect_path(root, id, out);
    return out;
}

bool contains(const ui::Node& root, std::string_view ancestor, std::string_view descendant) {
    const ui::Node* a = find(root, ancestor);
    return a != nullptr && find(*a, descendant) != nullptr;
}

const ui::NodeList& list_of(const ui::Node& parent, std::string_view slot) {
    static const ui::NodeList none;
    if (slot.empty()) return parent.children;
    if (!parent.instance) return none;
    const auto at = parent.instance->slots.find(slot);
    return at == parent.instance->slots.end() ? none : at->second;
}

Keys ids(const ui::Node& root) {
    Keys out;
    author::each_node(root, [&](const ui::Node& n) { out.push_back(n.id); });
    return out;
}

Names names(const ui::Node& root) {
    Names out;
    author::each_node(root, [&](const ui::Node& n) {
        if (!n.name.empty()) out.insert(n.name);
    });
    return out;
}

Keys topmost(const ui::Node& root, const Keys& ids) {
    const Names wanted(ids.begin(), ids.end());
    Keys out;
    const auto walk = [&](const auto& self, const ui::Node& n) -> void {
        if (wanted.contains(n.id)) return out.push_back(n.id);
        any_list(n, [&](std::string_view, const ui::NodeList& list) {
            for (const NodePtr& c : list) self(self, *c);
            return false;
        });
    };
    walk(walk, root);
    return out;
}

NodePtr replace(const NodePtr& root, std::string_view id, const Change& change) {
    if (root->id == id) {
        auto copy = std::make_shared<ui::Node>(*root);
        change(*copy);
        return copy;
    }
    NodePtr next;
    any_list(*root, [&](std::string_view slot, const ui::NodeList& list) {
        for (std::size_t i = 0; i < list.size(); i++) {
            NodePtr changed = replace(list[i], id, change);
            if (changed == list[i]) continue;
            ui::NodeList copy = list;
            copy[i] = std::move(changed);
            next = with_list(*root, slot, std::move(copy));
            return true;
        }
        return false;
    });
    return next ? next : root;
}

NodePtr with_list(const ui::Node& parent, std::string_view slot, ui::NodeList list) {
    auto copy = std::make_shared<ui::Node>(parent);
    if (slot.empty()) copy->children = std::move(list);
    else if (!copy->instance) return copy;
    else if (list.empty()) copy->instance->slots.erase(std::string(slot));
    else copy->instance->slots.insert_or_assign(std::string(slot), std::move(list));
    return copy;
}

NodePtr remove(const NodePtr& root, std::string_view id) {
    const std::optional<Place> at = locate(*root, id);
    if (!at) return root;
    return replace(root, at->parent, [&](ui::Node& parent) {
        ui::NodeList list = list_of(parent, at->slot);
        list.erase(list.begin() + at->index);
        parent = *with_list(parent, at->slot, std::move(list));
    });
}

NodePtr insert(const NodePtr& root, const Place& at, NodePtr node) {
    return replace(root, at.parent, [&](ui::Node& parent) {
        ui::NodeList list = list_of(parent, at.slot);
        list.insert(list.begin() + std::min(at.index, static_cast<int>(list.size())), std::move(node));
        parent = *with_list(parent, at.slot, std::move(list));
    });
}

NodePtr make_node(std::string id, std::string type) {
    auto n = std::make_shared<ui::Node>();
    n->id = std::move(id);
    n->type = std::move(type);
    return n;
}

void put(ui::ValueMap& map, const std::string& key, const std::optional<ui::Value>& value) {
    if (value) map.insert_or_assign(key, ui::canonical(*value));
    else map.erase(key);
}

const ui::Binding* binding(const ui::Node& n, std::string_view target) {
    const auto at = std::ranges::find(n.bindings, target, &ui::Binding::target);
    return at == n.bindings.end() ? nullptr : &*at;
}

void put_binding(ui::Node& n, std::string_view target, std::optional<ui::Binding> b) {
    std::erase_if(n.bindings, [&](const ui::Binding& old) { return old.target == target; });
    if (b) n.bindings.insert(std::ranges::upper_bound(n.bindings, b->target, {}, &ui::Binding::target), std::move(*b));
}

const ui::Override* override_of(const ui::ComponentUse& use, std::string_view target) {
    const auto at = std::ranges::find(use.overrides, target, &ui::Override::target);
    return at == use.overrides.end() ? nullptr : &*at;
}

void put_override(ui::ComponentUse& use, ui::Override o) {
    std::erase_if(use.overrides, [&](const ui::Override& old) { return old.target == o.target; });
    if (!o.props.empty() || !o.style.empty() || !o.add_classes.empty() || !o.remove_classes.empty() || !o.unknown.empty()) {
        use.overrides.insert(std::ranges::upper_bound(use.overrides, o.target, {}, &ui::Override::target), std::move(o));
    }
}

std::string joined(const Keys& words, std::string_view separator) {
    std::string out;
    for (std::size_t i = 0; i < words.size(); i++) out.append(i > 0 ? separator : "").append(words[i]);
    return out;
}

// --- Ids ---------------------------------------------------------------------------------------------------

std::string sanitized(std::string_view base) {
    if (const std::size_t colon = base.find(':'); colon != std::string_view::npos) base.remove_prefix(colon + 1);
    if (const std::size_t slash = base.rfind('/'); slash != std::string_view::npos) base.remove_prefix(slash + 1);
    std::string s;
    for (std::size_t i = 0; i < base.size(); i++) {
        const char c = base[i];
        if (is_upper(c) && i > 0 && is_lower(base[i - 1])) s += '_';
        if (is_upper(c)) s += static_cast<char>(c - 'A' + 'a');
        else if (is_lower(c) || is_digit(c) || c == '_' || c == '-') s += c;
        else if (c == ' ' || c == '.') s += '_';
    }
    if (s.empty() || !(is_lower(s[0]) || s[0] == '_')) s = "n_" + s;
    s = cut(std::move(s), 0);
    return author::is_local_id(s) ? s : "node";
}

std::string fresh_id(std::string_view base, const Names& taken) {
    std::string stem = sanitized(base);
    int n = 1;
    std::size_t digits = stem.size();
    while (digits > 0 && is_digit(stem[digits - 1])) digits--;
    if (digits < stem.size() && digits > 0 && stem[digits - 1] == '_') {
        std::from_chars(stem.data() + digits, stem.data() + stem.size(), n);
        stem.resize(digits - 1);
    }
    if (n == 1 && !taken.contains(stem)) return stem;
    for (int i = std::max(2, n);; i++) {
        const std::string end = "_" + std::to_string(i);
        std::string candidate = cut(stem, end.size()) + end;
        if (!taken.contains(candidate)) return candidate;
    }
}

NodePtr remapped(const ui::Node& node, Names& ids, Names& names, std::map<std::string, std::string>& renamed) {
    auto copy = std::make_shared<ui::Node>(node);
    copy->id = fresh_id(node.id, ids);
    ids.insert(copy->id);
    renamed[node.id] = copy->id;
    if (!node.name.empty()) {
        copy->name = fresh_id(node.name, names);
        names.insert(copy->name);
    }
    for (NodePtr& c : copy->children) c = remapped(*c, ids, names, renamed);
    if (copy->instance) {
        for (auto& [slot, list] : copy->instance->slots) {
            for (NodePtr& c : list) c = remapped(*c, ids, names, renamed);
        }
    }
    return copy;
}

}  // namespace mason::editor::uidoc
