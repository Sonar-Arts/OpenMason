#include "uidoc/hierarchy.hpp"

#include "core/files.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/override_commands.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

using Row = HierarchyRow;

std::string file_of(std::string_view id) { return std::string(id.substr(id.rfind('/') + 1)); }

// The first characters, and dots when there are more.
std::string shortened(const std::string& text, int most) {
    std::size_t end = 0;
    for (int n = 0; end < text.size(); end++) {
        if ((text[end] & 0xC0) != 0x80 && n++ == most) return text.substr(0, end) + "...";
    }
    return text;
}

Row row_of(const ui::Node& n, int depth, bool expandable, bool expanded) {
    std::string detail = n.instance ? file_of(n.instance->component) : n.type;
    const ui::Value* const v = n.props.contains("text") ? &n.props.at("text") : nullptr;
    if (v != nullptr && v->string() != nullptr && !v->string()->empty()) detail += "  \"" + shortened(*v->string(), 18) + "\"";
    return {Row::Kind::node, n.id, depth, n.type, n.name.empty() ? n.id : n.name, std::move(detail), expandable, expanded};
}

bool fits(const ui::Node& n, std::string_view query) {
    return lower(n.id).contains(query) || lower(n.name).contains(query) || lower(n.type).contains(query) ||
           std::ranges::any_of(n.classes, [&](const std::string& c) { return c.contains(query); }) || (n.instance && n.instance->component.contains(query));
}

struct Tree {
    const DocumentView& view;
    Screen* screen;
    std::vector<Row> rows = {};

    // The slots the component says it has, then others the instance fills.
    std::vector<std::string> slots_of(const ui::ComponentUse& use) const {
        std::vector<std::string> names;
        const ArchivePtr component = screen != nullptr ? screen->assets().component(use.component) : nullptr;
        if (component && component->document.component) {
            for (const ui::Slot& s : component->document.component->slots) names.push_back(s.name);
        }
        for (const auto& [slot, nodes] : use.slots) {
            if (!std::ranges::contains(names, slot)) names.push_back(slot);
        }
        return names;
    }

    void add(const ui::Node& n, int depth) {
        const bool has_any = !n.children.empty() || n.instance, expanded = has_any && !view.collapsed.contains(n.id);
        rows.push_back(row_of(n, depth, has_any, expanded));
        if (!expanded) return;
        if (!n.instance) {
            for (const NodePtr& c : n.children) add(*c, depth + 1);
            return;
        }
        for (const std::string& slot : slots_of(*n.instance)) {
            rows.push_back({Row::Kind::slot, n.id + "#slot:" + slot, depth + 1, "Slot", slot, "slot", false, true, n.id, slot});
            if (const auto in = n.instance->slots.find(slot); in != n.instance->slots.end()) {
                for (const NodePtr& c : in->second) add(*c, depth + 2);
            }
        }
        if (screen == nullptr || !view.show_internals.contains(n.id)) return;
        if (const Element made = screen->find(n.id)) {
            for (const Element& c : made.children()) add_inner(c, depth + 1, n.id);
        }
    }

    void add_inner(const Element& e, int depth, const std::string& instance) {
        if (!is_inner(e.key())) return;  // put there by this document: it is listed below its slot
        rows.push_back({Row::Kind::inner, e.key(), depth, e.type(), e.label(), e.type(), false, true, instance});
        for (const Element& c : e.children()) add_inner(c, depth + 1, instance);
    }
};

}  // namespace

std::vector<HierarchyRow> hierarchy(const UiDocument& doc, const DocumentView& view, Screen* screen, std::string_view query) {
    Tree tree{view, screen};
    if (query.empty()) {
        tree.add(doc.root(), 0);
    } else {
        author::each_node(doc.root(), [&](const ui::Node& n) {
            if (fits(n, query)) tree.rows.push_back(row_of(n, 0, false, false));
        });
    }
    return std::move(tree.rows);
}

std::map<std::string, ui::Diagnostic::Severity> troubled_elements(Screen* screen) {
    using Severity = ui::Diagnostic::Severity;
    std::map<std::string, Severity> out;
    if (screen == nullptr) return out;
    for (const ui::Diagnostic& d : screen->diagnostics()) {
        if (d.severity == Severity::kInfo || d.element.empty()) continue;
        if (Severity& worst = out.try_emplace(d.element, d.severity).first->second; d.severity == Severity::kError) worst = d.severity;
    }
    return out;
}

void reveal_selection(const UiDocument& doc, DocumentView& view) {
    const std::string chosen = doc.primary(), head(head_of(chosen));
    if (chosen.empty()) return;
    for (const std::string& id : path_to(doc.root(), head)) {
        if (id != chosen) view.collapsed.erase(id);
    }
    if (is_inner(chosen)) view.show_internals.insert(head);
}

bool is_overridden(const UiDocument& doc, std::string_view key) {
    const std::optional<OverrideTarget> t = override_target(key);
    const ui::Node* const n = t ? find(doc.root(), t->instance) : nullptr;
    return n != nullptr && n->instance && override_of(*n->instance, t->target) != nullptr;
}

Keys row_range(const std::vector<HierarchyRow>& rows, std::string_view from, std::string_view to) {
    Keys out;
    bool in = false;
    for (const Row& r : rows) {
        if (r.kind == Row::Kind::slot) continue;
        const bool edge = r.key == from || r.key == to;
        if (edge || in) out.push_back(r.key);
        if (edge && from != to) in = !in;
    }
    return out;
}

std::optional<Place> drop_place(const UiDocument& doc, const HierarchyRow& row, float at) {
    if (row.kind == Row::Kind::slot) return find(doc.root(), row.instance) == nullptr ? std::nullopt : std::optional(Place{row.instance, row.slot, kLast});
    const ui::Node* const n = find(doc.root(), row.key);
    if (n == nullptr) return std::nullopt;
    const bool container = accepts_children(n->type);
    std::optional<Place> own = locate(doc.root(), row.key);
    if (!own || (container && at > 0.25f && at < 0.75f)) return container ? std::optional(end_of(n->id)) : std::nullopt;
    if (at >= 0.5f) own->index++;
    return own;
}

}  // namespace mason::editor::uidoc
