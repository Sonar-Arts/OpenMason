// The rows of the hierarchy: the elements of a document, the slots of the components it uses with what is put there, and the insides of a component
// where somebody wants to see them. Java: HierarchyPanel, without its window.
#pragma once

#include "uidoc/screen.hpp"
#include "uidoc/view_state.hpp"

namespace mason::editor::uidoc {

struct HierarchyRow {
    enum class Kind { node, slot, inner } kind;  // inner: made by a component
    std::string key;
    int depth = 0;
    std::string type, label, detail;
    bool expandable = false, expanded = true;
    std::string instance = {}, slot = {};  // of a slot; the instance also of what is inside
};

// `screen` null: the document does not run, so nothing is known of its components. `query`, in lower case, gives a flat list of what fits; "": the tree.
std::vector<HierarchyRow> hierarchy(const UiDocument& doc, const DocumentView& view, Screen* screen, std::string_view query);

// The worst that is known of an element, by its key; notes do not count.
std::map<std::string, ui::Diagnostic::Severity> troubled_elements(Screen* screen);

// Unfolds everything around the element that was chosen last.
void reveal_selection(const UiDocument& doc, DocumentView& view);
bool is_overridden(const UiDocument& doc, std::string_view key);  // of an element inside a component
// From one row to another, in either direction, without slots.
Keys row_range(const std::vector<HierarchyRow>& rows, std::string_view from, std::string_view to);

// Where something goes that is dropped on a row, `at` from its upper edge (0) to the lower (1): before it, into it or behind it. None: nowhere.
std::optional<Place> drop_place(const UiDocument& doc, const HierarchyRow& row, float at);

}  // namespace mason::editor::uidoc
