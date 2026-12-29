// The scene viewer: places models in a space (.omsc). Its three panels lie in the Model workspace, as in the Java editor: "Scene Viewer"
// beside the model editor, "Scene Outliner" and "Scene Inspector" at the right.
#pragma once

#include "app/save_flow.hpp"
#include "app/viewport_panel.hpp"
#include "core/preferences.hpp"
#include "model/scene_document.hpp"
#include "view/scene_space.hpp"

#include <map>

namespace mason::editor {

// An open scene, what is chosen in it, and how it is looked at. That goes into its file, too, but is no change of it.
struct OpenScene final : SceneDocument {
    OpenScene(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf, const OpenScene* before);
    // What the file does not say is as in the one that was open before.
    OpenScene(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf, const fs::path& file, const OpenScene* before);

    SceneSelection chosen;
    Camera camera;
    bool grid = true, axes = true, unrendered = false, snap = false;
    float snap_step = 0.25f;

    std::vector<std::string> chosen_ids() const { return chosen.in_order(placed()); }  // in the order of the list
    const SceneInstance* first() const { return chosen.empty() ? nullptr : instance(chosen.first()); }
    void forget_gone();
    PlacedBox box_of(const SceneInstance& i) const;

protected:
    void put_view(omsc::Document& into) const override;

private:
    void look_as(const OpenScene* before);
};

class SceneViewer {
public:
    static constexpr const char* kContext = "scene";  // of its commands
    static constexpr const char *kView = "Scene Viewer###scene.view", *kOutliner = "Scene Outliner###scene.outliner", *kInspector = "Scene Inspector###scene.inspector";

    SceneViewer(ProjectSession& session, Preferences& preferences, SaveFlow& saving) : session_(session), preferences_(preferences), saving_(saving) {}

    void create();  // an empty one
    // There is always one: the empty one that is there to begin with goes when another opens, unless somebody edited it.
    void create_default();
    bool open_file(const fs::path& file, std::string* error);
    OpenScene* active() const { return static_cast<OpenScene*>(documents_.active()); }
    DocumentSet& documents() { return documents_; }

    // ---- Commands. Each does nothing when there is nothing for it to do.
    void place(const fs::path& omo, const Vec3& at);
    void duplicate_chosen();
    void delete_chosen();
    void choose_all();
    void choose_nothing();
    void focus();      // on what is chosen, or on everything
    void frame_all();
    void toggle_grid();
    void set_gizmo(Gizmo::Mode mode) { gizmo_.mode = mode; }
    void edit_model();  // of the first one that is chosen
    void import_models();
    // A model was saved: every open scene shows it as it is now.
    void model_saved(const fs::path& omo);
    bool dragging() const { return gizmo_.dragging(); }
    bool walking() const { return active() && active()->camera.mode() == Camera::Mode::walk; }

    struct Shown {
        bool viewer = true, outliner = true, inspector = true;
    };
    Shown& shown() { return shown_; }
    Gizmo& gizmo() { return gizmo_; }
    std::size_t models_on_card() const { return on_card_.size(); }

    void draw(float seconds);  // the windows of its panels
    void draw_tabs();          // of the open scenes, into the current window
    bool keeps(const KeyChord& key) const { return panel_.keeps(key); }
    // Of the last frame.
    bool visible() const { return visible_; }  // the view itself
    bool focused() const { return focused_; }
    ImVec2 on_screen(const Vec3& p) const;     // where a point of the scene is

    std::function<void()> on_add;                          // somebody asks for a model to place
    std::function<void(const fs::path&)> on_edit;          // and for one to edit
    std::function<std::string(const char*)> key_of;        // a command's key, "" for none
    std::function<void(const char*)> run;                  // a command
    std::function<void(const std::string&)> say;

private:
    void drop_default();
    void draw_toolbar(OpenScene& s);
    void draw_view(OpenScene& s);
    void render(OpenScene& s, int width, int height);
    void draw_outliner(OpenScene& s);
    void draw_row(OpenScene& s, const SceneInstance& i, std::function<void()>& then);
    void draw_rename(OpenScene& s, const SceneInstance& i, std::function<void()>& then);
    void draw_inspector(OpenScene& s);
    void draw_instance(OpenScene& s, const SceneInstance& i);
    void place_gizmo(OpenScene& s);
    ViewportPanel::Hold hold(OpenScene& s);
    void look_at(OpenScene& s, std::span<const PlacedBox> all);
    void take_click(OpenScene& s);
    void take_drop(OpenScene& s);
    bool matches_filter(const std::string& name) const;
    std::string tip(const std::string& text, const char* command) const;
    void told(const std::string& text) const { if (say) say(text); }

    ProjectSession& session_;
    Preferences& preferences_;
    SaveFlow& saving_;
    std::shared_ptr<ModelShelf> shelf_ = std::make_shared<ModelShelf>();
    DocumentSet documents_;
    std::weak_ptr<Savable> default_;
    // The models on the graphics card: one each, however often it is placed.
    struct OnCard {
        std::weak_ptr<const ModelAsset> of;
        std::unique_ptr<GpuModel> model;
    };
    std::map<const ModelAsset*, OnCard> on_card_;
    ViewportPanel panel_;
    ViewportPanel::Result view_;
    Gizmo gizmo_;
    std::vector<std::pair<std::string, Transform>> grabbed_;  // what the gizmo moves, as it was; the first one leads
    std::string drag_label_;
    Shown shown_;
    bool visible_ = false, focused_ = false;

    std::string filter_, renaming_, new_name_;
    bool rename_starts_ = false;
    // The fields of the inspector, and what they were read from.
    std::string inspected_, name_;
    std::array<float, 3> position_{}, rotation_{}, scale_{};
};

}  // namespace mason::editor
