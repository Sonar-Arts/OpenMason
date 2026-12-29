// The arrangement of panels somebody made in the Java editor, for the workspace that took the place of one there. Read from its
// imgui.ini, never written.
#pragma once

#include "app/workspaces.hpp"

namespace mason::editor {

class JavaLayout {
public:
    // Of the first of the files that has any of these panels docked. Nothing when none has.
    static std::optional<JavaLayout> find(std::span<const fs::path> files, std::span<const JavaPanel> panels);
    // The text of an imgui.ini.
    static std::optional<JavaLayout> parse(std::string_view ini, std::span<const JavaPanel> panels);

    // Splits this empty dock space as it was there and docks the panels: side panels as wide as they were, smaller in a smaller
    // window, the middle takes the rest. What is not in this editor leaves no gap. A panel that floated there joins the last tabs.
    void build(ImGuiID dock_space, ImVec2 size) const;

    const fs::path& file() const { return file_; }

private:
    struct Node {
        ImGuiID id = 0, parent = 0, shown = 0;  // shown: the tab in front, by ImGui's number for tabs
        char split = 0;                         // 'X', 'Y', or 0 for a leaf
        ImVec2 size;
        bool middle = false;                    // the one that takes what is left
        bool bare = false;                      // shows no tabs
        std::vector<JavaPanel> panels;          // of a leaf, in the order of their tabs
        std::vector<std::size_t> children;      // two, or none
    };
    bool used(std::size_t node) const;
    bool holds_middle(std::size_t node) const;
    void split(std::size_t node, ImGuiID into, float scale_x, float scale_y, std::size_t last, std::span<const char* const> homeless) const;

    fs::path file_;
    std::vector<Node> nodes_;  // the first is the dock space
    std::vector<const char*> homeless_;
};

}  // namespace mason::editor
