// The tree of a UI document: finding nodes in it and changing it. Nodes are immutable and shared: an edit gives a new root and keeps
// every subtree it does not touch, so a document for each step to undo costs little. A node is among its parent's children or, below
// an Instance, in one of its named slots.
#pragma once

#include "archive.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor::uidoc {

namespace ui = mason::ui;
namespace author = mason::ui::author;

using NodePtr = std::shared_ptr<const ui::Node>;
using Keys = std::vector<std::string>;  // of elements: a node's id, or "instance/inner" for one inside a component
using Names = std::set<std::string, std::less<>>;

inline constexpr std::string_view kInstance = "Instance";
inline constexpr int kLast = 0x7fffffff;  // an index: behind all others

struct Place {
    std::string parent, slot;  // slot "": the parent's children
    int index = 0;

    bool same_list(const Place& other) const { return parent == other.parent && slot == other.slot; }
    friend bool operator==(const Place&, const Place&) = default;
};

const ui::Node* find(const ui::Node& root, std::string_view id);  // null: not there
NodePtr find(const NodePtr& root, std::string_view id);
std::optional<Place> locate(const ui::Node& root, std::string_view id);  // none for the root, too
Keys path_to(const ui::Node& root, std::string_view id);                 // the ids from the root down to it; empty: not there
bool contains(const ui::Node& root, std::string_view ancestor, std::string_view descendant);  // or both are the same
const ui::NodeList& list_of(const ui::Node& parent, std::string_view slot);
Keys ids(const ui::Node& root);  // parents first
Names names(const ui::Node& root);
// Without those an ancestor of which is among them, too; in the order of the document.
Keys topmost(const ui::Node& root, const Keys& ids);

using Change = std::function<void(ui::Node&)>;  // of a copy
NodePtr replace(const NodePtr& root, std::string_view id, const Change& change);  // `root` itself when it is not there
NodePtr with_list(const ui::Node& parent, std::string_view slot, ui::NodeList list);
NodePtr remove(const NodePtr& root, std::string_view id);
NodePtr insert(const NodePtr& root, const Place& at, NodePtr node);

NodePtr make_node(std::string id, std::string type);
void put(ui::ValueMap& map, const std::string& key, const std::optional<ui::Value>& value);  // none: removes it
// Lists stay in the order of a file: bindings and overrides by their target.
const ui::Binding* binding(const ui::Node& n, std::string_view target);
void put_binding(ui::Node& n, std::string_view target, std::optional<ui::Binding> b);  // in place of the one for that target; none: removes it
const ui::Override* override_of(const ui::ComponentUse& use, std::string_view target);
// In place of the one for that target; one that says nothing is removed.
void put_override(ui::ComponentUse& use, ui::Override o);

// --- Ids ---------------------------------------------------------------------------------------------------
// They stay for life, so that clips, graphs and overrides keep what they refer to. Names are only handles of styles, and unique too.

std::string sanitized(std::string_view base);  // "ScrollView" -> "scroll_view"
std::string fresh_id(std::string_view base, const Names& taken);
// A copy of a subtree with ids and names of its own. What it takes is added to `ids` and `names`; `renamed`: from old to new ids.
NodePtr remapped(const ui::Node& node, Names& ids, Names& names, std::map<std::string, std::string>& renamed);

std::string joined(const Keys& words, std::string_view separator);

inline bool is_inner(std::string_view key) { return key.contains('/'); }
inline std::string_view head_of(std::string_view key) { return key.substr(0, key.find('/')); }  // the node of the document it belongs to

}  // namespace mason::editor::uidoc
