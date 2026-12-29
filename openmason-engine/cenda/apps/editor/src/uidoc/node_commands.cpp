#include "uidoc/node_commands.hpp"

#include "fx/names.hpp"
#include "references.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

// "Delete quit" or "Delete 3 elements"
std::string label_for(std::string_view verb, const Keys& keys) {
    return std::string(verb) + " " + (keys.size() == 1 ? keys.front() : std::to_string(keys.size()) + " elements");
}

Names ids_in(const NodePtr& root) {
    const Keys all = ids(*root);
    return {all.begin(), all.end()};
}

bool includes(const Keys& ids, const std::string& id) { return std::ranges::find(ids, id) != ids.end(); }

// The same change to each of them.
void change_each(Edit& e, const Keys& ids, const Change& what) {
    for (const std::string& id : ids) e.change(id, what);
}

bool gone(const std::optional<ui::Value>& v) { return !v || v->is_null(); }

}  // namespace

Keys document_nodes(const Keys& keys) {
    Keys out;
    std::ranges::copy_if(keys, std::back_inserter(out), [](const std::string& k) { return !is_inner(k); });
    return out;
}

// --- Create and delete -----------------------------------------------------------------------------------------

Command create_node(const std::string& type, const Place& at, const Change& init) {
    return {"Add " + type, [=](Edit& e) {
                require_container(e.require(at.parent), at.slot);
                NodePtr node = make_node(fresh_id(type, ids_in(e.root())), type);
                if (init) node = replace(node, node->id, init);
                e.set_root(insert(e.root(), at, node));
                e.selection = {node->id};
            }};
}

Command insert_node(std::string label, NodePtr node, const Place& at) {
    return {std::move(label), [=](Edit& e) {
                require_container(e.require(at.parent), at.slot);
                for (const std::string& id : ids(*node)) {
                    if (find(*e.root(), id) != nullptr) throw Refused("Element id '" + id + "' is already used");
                }
                e.set_root(insert(e.root(), at, node));
                e.selection = {node->id};
            }};
}

Command delete_nodes(const Keys& keys) {
    return {label_for("Delete", keys), [=](Edit& e) {
                const Keys ids = topmost(*e.root(), document_nodes(keys));
                if (ids.empty()) throw Refused("Nothing to delete (component internals are reset, not deleted)");
                if (includes(ids, e.root()->id)) throw Refused("The root element cannot be deleted");
                const std::optional<Place> first = locate(*e.root(), ids.front());
                for (const std::string& id : ids) e.set_root(remove(e.root(), id));
                e.selection = first ? Keys{first->parent} : Keys{};
            }};
}

// --- Move and order -------------------------------------------------------------------------------------------

Command move_nodes(const Keys& keys, const Place& target) {
    return {label_for("Move", keys), [=](Edit& e) {
                const Keys ids = topmost(*e.root(), document_nodes(keys));
                if (ids.empty()) throw Refused("Nothing to move (component internals stay inside their component)");
                require_container(e.require(target.parent), target.slot);
                for (const std::string& id : ids) {
                    if (id == e.root()->id) throw Refused("The root element cannot be moved");
                    if (contains(*e.root(), id, target.parent)) throw Refused("Cannot move " + id + " into itself");
                }
                Place to = target;
                ui::NodeList moving;
                NodePtr root = e.root();
                for (const std::string& id : ids) {
                    const Place from = *locate(*root, id);
                    if (from.same_list(to) && from.index < to.index) to.index--;  // the place moves up with those before it
                    moving.push_back(find(root, id));
                    root = remove(root, id);
                }
                to.index = std::min(to.index, static_cast<int>(list_of(*find(*root, to.parent), to.slot).size()));
                for (const NodePtr& n : moving) {
                    root = insert(root, to, n);
                    to.index++;
                }
                e.set_root(root);
                e.selection = ids;
            }};
}

Command reorder(const std::string& id, int delta) {
    return {delta > 0 ? "Bring Forward" : "Send Backward", [=](Edit& e) {
                std::optional<Place> at = locate(*e.root(), id);
                if (!at) throw Refused("The root has no siblings");
                const int size = static_cast<int>(list_of(e.require(at->parent), at->slot).size()), to = std::clamp(at->index + delta, 0, size - 1);
                if (to == at->index) return;
                at->index = to;
                const NodePtr node = find(e.root(), id);
                e.set_root(insert(remove(e.root(), id), *at, node));
            }};
}

Command reorder_to_end(const std::string& id, bool to_front) {
    return {to_front ? "Bring to Front" : "Send to Back", [=](Edit& e) {
                std::optional<Place> at = locate(*e.root(), id);
                if (!at) return;
                at->index = to_front ? kLast : 0;
                const NodePtr node = find(e.root(), id);
                e.set_root(insert(remove(e.root(), id), *at, node));
            }};
}

// --- Duplicate and wrap ----------------------------------------------------------------------------------------

Command duplicate(const Keys& keys) {
    return {label_for("Duplicate", keys), [=](Edit& e) {
                Keys ids = topmost(*e.root(), document_nodes(keys));
                std::erase(ids, e.root()->id);
                if (ids.empty()) throw Refused("Select elements to duplicate (the root cannot be)");
                Names taken = ids_in(e.root()), taken_names = names(*e.root());
                e.selection.clear();
                for (const std::string& id : ids) {
                    Place at = *locate(*e.root(), id);
                    at.index++;
                    std::map<std::string, std::string> renamed;
                    const NodePtr copy = remapped(e.require(id), taken, taken_names, renamed);
                    e.set_root(insert(e.root(), at, copy));
                    e.selection.push_back(copy->id);
                }
            }};
}

Command wrap(const Keys& keys, const std::string& type) {
    return {"Wrap in " + type, [=](Edit& e) {
                if (!accepts_children(type)) throw Refused(type + " cannot hold children");
                const Keys ids = topmost(*e.root(), document_nodes(keys));
                if (ids.empty() || includes(ids, e.root()->id)) throw Refused("Select elements other than the root to wrap");
                Place at = *locate(*e.root(), ids.front());
                auto wrapper = std::make_shared<ui::Node>(*make_node(fresh_id(type, ids_in(e.root())), type));
                for (const std::string& id : ids) {
                    const Place place = *locate(*e.root(), id);
                    if (!place.same_list(at)) throw Refused("Only siblings can be wrapped together");
                    at.index = std::min(at.index, place.index);
                    wrapper->children.push_back(find(e.root(), id));
                }
                for (const std::string& id : ids) e.set_root(remove(e.root(), id));
                e.set_root(insert(e.root(), at, wrapper));
                e.selection = {wrapper->id};
            }};
}

// --- Fields ---------------------------------------------------------------------------------------------------

Command rename_node(const std::string& id, const std::string& new_name) {
    return {"Rename " + id, [=](Edit& e) {
                const ui::Node& n = e.require(id);
                const std::string name = fx::trimmed(new_name);
                if (!name.empty() && !ui::is_identifier(name)) throw Refused("'" + name + "' is not a valid name (letters, digits, _ and -)");
                if (name == n.name) return;
                if (!name.empty() && names(*e.root()).contains(name)) throw Refused("Another element is already named '" + name + "'");
                if (!n.name.empty() && !name.empty()) {
                    author::RenameImpact impact = author::rename_impact(e.doc, id, name);
                    for (auto& [sheet, changed] : impact.sheets) e.doc.styles.insert_or_assign(sheet, std::move(changed));
                }
                e.change(id, [&](ui::Node& c) { c.name = name; });
            }};
}

Command set_prop(const Keys& ids, const std::string& prop, const std::optional<ui::Value>& value) {
    return {(value ? "Set " : "Reset ") + prop, [=](Edit& e) { change_each(e, ids, [&](ui::Node& n) { put(n.props, prop, value); }); },
            "prop:" + prop + ":" + joined(ids, ",")};
}

void declare(ui::ValueMap& style, const Declarations& declarations) {
    for (const auto& [property, value] : declarations) put(style, property, gone(value) ? std::nullopt : value);
}

std::string merge_key(const Declarations& declarations) {
    Keys properties;
    for (const auto& [property, value] : declarations) properties.push_back(property);
    return joined(properties, ",");
}

Command set_style(const Keys& ids, const Declarations& declarations, std::string label) {
    return {std::move(label), [=](Edit& e) { change_each(e, ids, [&](ui::Node& n) { declare(n.style, declarations); }); },
            "style:" + merge_key(declarations) + ":" + joined(ids, ",")};
}

Command set_style(const Keys& ids, const std::string& property, const std::optional<ui::Value>& value) {
    return set_style(ids, Declarations{{property, value}}, (value ? "Set " : "Reset ") + property);
}

Command set_classes(const std::string& id, const std::vector<std::string>& classes) {
    return {"Edit classes of " + id, [=](Edit& e) {
                for (const std::string& c : classes) {
                    if (!ui::is_identifier(c)) throw Refused("'" + c + "' is not a valid class name");
                }
                e.change(id, [&](ui::Node& n) { n.classes = ui::sorted_unique(classes); });
            }};
}

Command set_data_source(const std::string& id, const std::string& path) {
    return {"Set data source of " + id, [=](Edit& e) { e.change(id, [&](ui::Node& n) { n.data_source = path; }); }};
}

Command set_binding(const std::string& id, const std::string& target, const std::optional<ui::Binding>& binding) {
    return {(binding ? "Bind " : "Unbind ") + target, [=](Edit& e) { e.change(id, [&](ui::Node& n) { put_binding(n, target, binding); }); }};
}

}  // namespace mason::editor::uidoc
