// Workspaces: the editor's tabs, each a dock space with its own panels.
//
// Every workspace has a default layout that places every panel it draws (cenda/tests/editor_layout_test.cpp checks it). Its
// version goes up when panels or their places change: a layout saved by an older version is then built again, once.
#pragma once

#include "core/preferences.hpp"
#include "core/registry.hpp"

#include <imgui.h>

#include <set>

namespace mason::editor {

class Workspace {
public:
    virtual ~Workspace() = default;
    // Docks every panel (ImGui's DockBuilder) into this empty dock space.
    virtual void build_layout(ImGuiID dock_space, ImVec2 size) = 0;
    // The window names of all panels.
    virtual std::vector<std::string> panels() const = 0;
    virtual void draw_toolbar() {}
    // Begins and ends every panel's window. shown: the workspace is on screen; if not, only what goes on without it.
    virtual void draw_panels(float seconds, bool shown) = 0;
};

struct WorkspaceInfo {
    std::string id, title;
    bool closable = true;
    int layout_version = 1;
    std::shared_ptr<Workspace> workspace;
};

class Workspaces {
public:
    explicit Workspaces(Preferences& preferences) : preferences_(preferences) {}

    Registry<WorkspaceInfo>& registry() { return registry_; }
    void open(std::string_view id);  // and brings it to the front
    void close(std::string_view id);
    bool is_open(std::string_view id) const { return open_.contains(std::string(id)); }
    const std::string& active() const { return active_; }  // "" = none
    void reset_layout(std::string_view id) { reset_.insert(std::string(id)); }

    // Tab strip, toolbar and dock space into the current window, the panels after it, and the workspaces that have a window
    // of their own.
    void draw(float seconds);

    static ImGuiID dock_space_id(std::string_view workspace);

private:
    void draw_dock(WorkspaceInfo& w, float seconds);
    void place(WorkspaceInfo& w, ImGuiID dock, ImVec2 size);

    Preferences& preferences_;
    Registry<WorkspaceInfo> registry_{"workspace"};
    std::set<std::string> open_, detached_, reset_, checked_, unproven_;
    std::string active_, select_;
};

}  // namespace mason::editor
