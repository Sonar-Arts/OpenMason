// The editor: everything put together, one frame at a time.
#pragma once

#include "app/animation_workspace.hpp"
#include "app/asset/asset_editors.hpp"
#include "app/character_workspace.hpp"
#include "app/face_editing.hpp"
#include "app/file_dialog.hpp"
#include "app/fx_workspace.hpp"
#include "app/graph_workspace.hpp"
#include "app/hub.hpp"
#include "app/import_dialog.hpp"
#include "app/mesh_workspace.hpp"
#include "app/preferences_window.hpp"
#include "app/save_flow.hpp"
#include "app/texture_workspace.hpp"
#include "app/uidoc/ui_workspace.hpp"
#include "app/viewer.hpp"
#include "app/workspaces.hpp"
#include "core/project.hpp"
#include "uidoc/game_ui.hpp"

namespace mason::editor {

class Agents;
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
    // An .omp opens as a project, a game's asset in its window, anything else in the workspace registered for its type.
    bool open_path(const fs::path& file);
    // The same, but an asset shows its model in the viewer.
    bool look_at(const fs::path& file);
    // From the desktop. The Texture Editor and the Particles workspace take pictures into what is open there.
    void drop(const std::vector<fs::path>& files);
    // Of the workspace in front; null when it edits nothing.
    Document* document();
    const std::string& status() const { return status_; }  // the last thing it said there

    Viewer& viewer() { return *viewer_; }
    MeshWorkspace& models() { return *models_; }
    CharacterWorkspace& characters() { return *characters_; }
    GraphWorkspace& graphs() { return *graphs_; }
    AnimationWorkspace& animations() { return *animations_; }
    TextureWorkspace& textures() { return *textures_; }
    FxWorkspace& particles() { return *particles_; }
    UiWorkspace& ui_documents() { return *uis_; }
    AssetEditors& assets() { return *assets_; }
    FaceEditing& faces() { return faces_; }
    Workspaces& workspaces() { return workspaces_; }
    ProjectBrowser& browser() { return browser_; }
    SaveFlow& saving() { return saving_; }
    Contributions& contributions() { return known_; }
    Preferences& preferences() { return preferences_; }
    const PluginHost& plugins() const { return plugins_; }
    const Contributions& known() const { return known_; }
    const GameTargets& targets() const { return targets_; }
    const ProjectSession& session() const { return session_; }
    bool in_hub() const { return in_hub_; }
    void leave_hub() { in_hub_ = false; }
    Agents& agents() { return *agents_; }

private:
    friend class Agents;
    void register_core();
    void register_model_commands();
    void register_texture_commands();
    void register_ui_commands();
    void wire_ui_documents();
    AssetEditors::Around around_assets();
    void register_asset_commands();
    // A model or a texture that is about to be exported: saved. Its file; "" while there is none, or somebody is being asked.
    std::string saved_file(DocumentSet& documents);
    bool opens(std::string_view type) const;  // a file of this type
    bool is_texture_container(std::string_view extension) const;
    std::vector<TextureWorkspace::PluginEntry> texture_entries();
    void create_project(const std::string& name, const fs::path& folder, const ProjectTemplate& t, const std::string& target);
    void close_project();
    void open_textures();  // brings the Texture Editor to the front
    void new_character();  // of a model somebody picks
    void new_animation(std::string title, std::vector<std::string> extensions);  // asks for a file of these types
    std::vector<std::string> model_extensions() const;
    fs::path folder() const;  // where dialogs begin
    fs::path scene_folder() const;
    void save_scenes();  // with the project, without asking: those without a file go to its "Scenes"
    void save_ui_documents();  // the same for these
    std::optional<SessionState> session_now() const;  // what the project would say of its workspaces
    void session_changed();    // the project is to be saved when that is not what it said
    void run_keys(bool allowed);
    void apply_look();
    void apply_general();
    void draw_menus();
    void draw_home_button();
    void draw_file_menu();
    void draw_edit_menu();
    void draw_view_menu();
    void draw_layout_menu();
    void draw_target_menu();
    void draw_status();
    void draw_dialogs();
    void draw_about();
    void say(std::string text);
    // Everything that is open: the project, and the documents of the workspaces.
    std::vector<std::shared_ptr<Savable>> all_open() const;
    std::shared_ptr<Savable> active();  // what Save saves; may be null
    // Runs it at once, or after everything unsaved was dealt with.
    void after_saving(std::function<void()> then, SaveFlow::Leaving leaving = SaveFlow::Leaving::project);
    void title();

    class OpenProject;  // the project as something to save

    AppPaths paths_;
    Window* window_;
    Preferences preferences_;
    Contributions known_;
    GameTargets targets_;
    PluginHost plugins_;
    uidoc::GameUis game_uis_{known_, targets_};
    Keybinds keys_;
    ProjectSession session_;
    ProjectList projects_;
    std::shared_ptr<Savable> project_;
    FileDialog dialog_;
    SaveFlow saving_;
    ProjectBrowser browser_;
    Workspaces workspaces_;
    std::shared_ptr<Viewer> viewer_;
    std::shared_ptr<MeshWorkspace> models_;
    ImportDialog import_;
    std::shared_ptr<CharacterWorkspace> characters_;
    std::shared_ptr<GraphWorkspace> graphs_;
    std::shared_ptr<AnimationWorkspace> animations_;
    std::shared_ptr<TextureWorkspace> textures_;
    std::shared_ptr<FxWorkspace> particles_;
    std::shared_ptr<UiWorkspace> uis_;
    std::unique_ptr<AssetEditors> assets_;
    FaceEditing faces_;
    Hub hub_;
    PreferencesWindow preferences_window_;

    bool in_hub_ = true, quit_ = false, about_ = false, home_tried_ = false;
    std::string about_what_ = "Model Editor";
    unsigned home_icon_ = 0, logo_ = 0;  // 0 too when it cannot be read
    std::string status_, title_;
    std::optional<SessionState> recorded_session_;  // when the project was opened or saved
    std::vector<std::string> not_saved_;            // UI documents the last save of the project had to leave out
    double status_until_ = 0;
    std::unique_ptr<Agents> agents_;  // the last: its tools use all of this
};

}  // namespace mason::editor
