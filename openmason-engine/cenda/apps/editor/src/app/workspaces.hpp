// Workspaces: the editor's tabs, each a dock space with its own panels.
//
// Every workspace has a default layout that places every panel it draws (cenda/tests/editor_layout_test.cpp checks it). Its
// version goes up when panels or their places change: a layout saved by an older version is then built again, once.
#pragma once

#include "core/document.hpp"
#include "core/keybinds.hpp"
#include "core/preferences.hpp"
#include "core/project.hpp"
#include "core/registry.hpp"

#include <imgui.h>

#include <map>
#include <set>
#include <span>

namespace mason::editor {

// A panel of the Java editor by its window's title ("Canvas", "Palette###uiPalette"), and the one that took its place.
struct JavaPanel {
    const char *java, *panel;
};

class Workspace {
public:
    virtual ~Workspace() = default;
    // Docks every panel (ImGui's DockBuilder) into this empty dock space.
    virtual void build_layout(ImGuiID dock_space, ImVec2 size) = 0;
    // The window names of all panels.
    virtual std::vector<std::string> panels() const = 0;
    // Those that were in the Java editor too, the one in the middle first. Somebody's arrangement of them is taken over once,
    // instead of build_layout, when there is none yet or that was an older version's.
    virtual std::vector<JavaPanel> java_panels() const { return {}; }
    virtual void draw_toolbar() {}
    // For one with fixed columns at the left of its dock space, or a row below it. draw_beside gives the width they took.
    virtual float draw_beside(float height) { return (void)height, 0.f; }
    virtual float footer_height() const { return 0; }
    virtual void draw_footer() {}
    // Begins and ends every panel's window. shown: the workspace is on screen; if not, only what goes on without it.
    virtual void draw_panels(float seconds, bool shown) = 0;
    // Keys this workspace uses itself now, so no command gets them.
    virtual bool keeps(const KeyChord& key) const { (void)key; return false; }
    // Its panels see a key before the commands do: whether one took it is then known when keeps() is asked.
    virtual bool panels_first() const { return false; }
    // In every frame somebody may use keys here and no command took one.
    virtual void keys_left() {}

    // Opens a file of a type registered for this workspace (FileOpener), or brings it to the front. False with the reason.
    virtual bool open_file(const fs::path& file, std::string* error) {
        (void)file;
        if (error) *error = "it opens no files";
        return false;
    }
    // What it has open to edit; null for one that only shows things. Undo, redo and save go to its active one.
    virtual DocumentSet* documents() { return nullptr; }
    // All of them, for one that edits several kinds of things side by side: documents() is then the one somebody works on.
    virtual std::vector<DocumentSet*> document_sets() { return documents() ? std::vector{documents()} : std::vector<DocumentSet*>{}; }
    virtual void close_documents() {  // all of them, without asking
        for (DocumentSet* d : document_sets()) d->close_all();
    }
    // The context of its commands now; "" = its id.
    virtual std::string_view command_context() const { return {}; }

    // What it keeps in the project: written before that is saved, and taken back when one was opened, or closed (then
    // project.is_open() is false).
    virtual void save_session(ProjectSession& project) { (void)project; }
    virtual void restore_session(const ProjectSession& project) { (void)project; }
};

// Which workspace opens the files of a type.
struct FileOpener {
    std::string id;  // the file type's
    std::string workspace;
};

struct WorkspaceInfo {
    std::string id, title;
    bool closable = true;
    int layout_version = 1;
    std::shared_ptr<Workspace> workspace;
    std::string description = {};  // the tooltip of its tab
    std::string session = {};  // its name in projects: that of the Java editor's workspace it stands for; "" = not recorded
};

class Workspaces {
public:
    // java_layouts: files the Java editor may have kept its panels in, the best first.
    explicit Workspaces(Preferences& preferences, std::vector<fs::path> java_layouts = {})
        : preferences_(preferences), java_layouts_(std::move(java_layouts)) {}

    Registry<WorkspaceInfo>& registry() { return registry_; }
    Registry<FileOpener>& openers() { return openers_; }
    // The workspace registered for this file type, or null.
    WorkspaceInfo* opener_of(std::string_view file_type);

    void open(std::string_view id);  // and brings it to the front
    void close(std::string_view id);
    // As somebody asks for it: before_close may hold it.
    void ask_to_close(std::string_view id);
    std::function<void(const WorkspaceInfo& w, std::function<void()> close)> before_close;
    std::function<void()> on_change;  // another one in front, or in a window of its own
    bool is_open(std::string_view id) const { return open_.contains(std::string(id)); }
    const std::string& active() const { return active_; }  // "" = none
    // The one somebody works in: a window of its own that has the focus, else the one in front.
    const std::string& in_use() const { return focused_.empty() ? active_ : focused_; }
    bool is_detached(std::string_view id) const { return detached_.contains(std::string(id)); }
    bool can_detach(std::string_view id) const;  // one stays in the main window
    void detach(std::string_view id);            // into a window of its own
    void dock_back(std::string_view id);         // to the front of the main window
    void reset_layout(std::string_view id) { reset_.insert(std::string(id)); }
    // Arranges it as it was in the Java editor. False when no arrangement of that is found.
    bool load_java_layout(std::string_view id);

    // Tab strip, toolbar and dock space into the current window, the panels after it, and the workspaces that have a window
    // of their own.
    void draw(float seconds);

    // Which is in front and which have windows of their own, into the project and back. What the project says of workspaces
    // this editor does not have stays.
    void save_session(ProjectFile& project) const;
    void restore_session(const ProjectFile& project);

    static ImGuiID dock_space_id(std::string_view workspace);
    // For build_layout: of the panels docked in this node, the one that shows.
    static void show_first(ImGuiID node, const char* panel);
    // For build_layout: docks these in one node, their tabs in this order, whatever order they are drawn in.
    static void dock_tabs(ImGuiID node, std::span<const char* const> panels);
    static void dock_tabs(ImGuiID node, std::initializer_list<const char*> panels) { dock_tabs(node, std::span(panels.begin(), panels.size())); }

private:
    // The strip of tabs, as in the Java editor: what is chosen comes to the front, a tab dragged off the strip or by its menu gets a
    // window of its own, and leaves a button at the right end. Returns the one in front.
    WorkspaceInfo* draw_tabs(std::string& wanted_close);
    void draw_detached_tab(WorkspaceInfo& w, std::string& wanted_close);
    void draw_own_window(WorkspaceInfo& w, float seconds);
    void draw_dock(WorkspaceInfo& w, float seconds);
    void place(WorkspaceInfo& w, ImGuiID dock, ImVec2 size);

    Preferences& preferences_;
    std::vector<fs::path> java_layouts_;
    Registry<WorkspaceInfo> registry_{"workspace"};
    Registry<FileOpener> openers_{"file opener"};
    std::set<std::string> open_, detached_, reset_, as_in_java_, checked_, unproven_;
    std::string active_, select_, raise_, focused_;  // raise_: its window comes to the front
    std::map<std::string, ImVec2> torn_off_;  // where a tab was let go
    std::string restored_front_;  // what restore_session brought to the front
    std::string told_front_;      // on_change knows of these
    std::set<std::string> told_detached_;
};

}  // namespace mason::editor
