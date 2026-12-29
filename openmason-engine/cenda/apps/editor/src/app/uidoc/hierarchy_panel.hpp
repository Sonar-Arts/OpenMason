// The tree of the document, with the slots and insides of components: to select, rename, hide, lock and move elements. Java: HierarchyPanel.
#pragma once

#include "app/uidoc/shared.hpp"
#include "uidoc/hierarchy.hpp"

namespace mason::editor::uiwork {

class HierarchyPanel {
public:
    static constexpr const char* kTitle = "Hierarchy###uiHierarchy";
    explicit HierarchyPanel(Shared& shared) : s_(shared) {}
    void draw();

private:
    using Rows = std::vector<HierarchyRow>;
    void row(const HierarchyRow& r, const Rows& rows, const std::map<std::string, ui::Diagnostic::Severity>& troubled);
    void name(const HierarchyRow& r, ImVec2 at, float row_x, float w, bool dimmed);
    bool marks(const HierarchyRow& r, ImVec2 at, float w, float h, bool hovered, std::optional<ui::Diagnostic::Severity> trouble);  // true: a click did it
    void row_menu(const HierarchyRow& r);
    void drag(const HierarchyRow& r, ImVec2 at, float w, float h, float inset);
    void click(const HierarchyRow& r, const Rows& rows);
    void accept_drop(const Place& at);
    void start_rename(const std::string& key);
    void keys(const Rows& rows);

    Shared& s_;
    std::string search_, renaming_, typed_, anchor_;  // anchor_: where Shift+click begins
    bool rename_focus_ = false, scroll_to_selection_ = false;
    Keys last_selection_;
};

}  // namespace mason::editor::uiwork
