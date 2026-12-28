// The editor: everything put together, one frame at a time.
#pragma once

#include "app/file_dialog.hpp"
#include "app/hub.hpp"
#include "app/preferences_window.hpp"
#include "app/viewer.hpp"
#include "app/workspaces.hpp"
#include "core/project.hpp"

namespace mason::editor {

class Window;

class Editor {
public:
    // plugins: the folders they are read from.
    Editor(const AppPaths& paths, const std::vector<fs::path>& plugins, Window* window);
    ~Editor();
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    void start();  // the first theme and the plugins' "started"; after ImGui is there
    void draw(float seconds);
    // True once nothing unsaved holds it back.
    bool wants_to_quit() const { return quit_; }
    void ask_to_quit();

    bool open_project(const fs::path& file);
    // An .omp opens as a project, anything else in the viewer.
    bool open_path(const fs::path& file);
    bool save_project();

    Viewer& viewer() { return *viewer_; }
    Workspaces& workspaces() { return workspaces_; }
    Preferences& preferences() { return preferences_; }
    const PluginHost& plugins() const { return plugins_; }
    const Contributions& known() const { return known_; }
    const GameTargets& targets() const { return targets_; }
    const ProjectSession& session() const { return session_; }
    bool in_hub() const { return in_hub_; }

private:
    void register_core();
    void create_project(const std::string& name, const fs::path& folder, const ProjectTemplate& t, const std::string& target);
    void close_project();
    void capture();  // the viewer's state into the project
    void apply_look();
    void apply_general();
    void draw_menus();
    void draw_status();
    void draw_dialogs();
    // Runs it at once, or after the unsaved project was dealt with.
    void after_saving(std::function<void()> then);
    void title();

    AppPaths paths_;
    Window* window_;
    Preferences preferences_;
    Contributions known_;
    GameTargets targets_;
    PluginHost plugins_;
    Keybinds keys_;
    ProjectSession session_;
    ProjectList projects_;
    FileDialog dialog_;
    Workspaces workspaces_;
    std::shared_ptr<Viewer> viewer_;
    Hub hub_;
    PreferencesWindow preferences_window_;

    bool in_hub_ = true, quit_ = false, about_ = false, ask_save_ = false;
    std::function<void()> then_;
    std::string status_, title_, save_error_;
    double status_until_ = 0;
};

}  // namespace mason::editor
