// The Model workspace: makes .omo models. Parts are put together from shapes, their vertices, edges and faces are edited with the mouse,
// and faces get textures and shading.
#pragma once

#include "app/project_browser.hpp"
#include "app/save_flow.hpp"
#include "app/viewport_panel.hpp"
#include "app/workspaces.hpp"
#include "model/mesh_selection.hpp"
#include "model/mesh_tools.hpp"
#include "view/edit_model.hpp"

#include <algorithm>

namespace mason::editor {

// An open model, what is chosen in it, and how it is looked at.
struct OpenMesh final : MeshDocument {
    using MeshDocument::MeshDocument;

    MeshSelection selection;           // vertices, edges, faces
    std::vector<std::string> parts;    // chosen ones, by id; the last is the active one
    std::unique_ptr<MeshTool> tool;    // at work
    bool boxing = false;               // the next drag chooses what is in its rectangle
    std::optional<ImVec2> box_from;    // where it began, in the view
    std::string error, note;           // of the last thing that was done
    // The file a texture was chosen from; the model keeps only what was in it.
    std::pair<std::shared_ptr<const std::string>, std::string> texture_from;

    Camera camera;
    std::unique_ptr<EditModel> gpu;    // made when it is first drawn
    std::unique_ptr<MeshOverlay> overlay;

    bool chosen(std::string_view part) const { return std::ranges::contains(parts, part); }
    void choose_part(const std::string& id, bool more);  // more: beside the others, or no longer
    // Those of the chosen parts that are there, as places in the list.
    std::vector<std::int32_t> part_places() const;
    Mat4 placed() const;  // the whole model's transform
};

class MeshWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "model";
    static constexpr int kLayoutVersion = 2;

    MeshWorkspace(ProjectSession& session, Preferences& preferences, SaveFlow& saving, ProjectBrowser& browser)
        : session_(session), preferences_(preferences), saving_(saving), browser_(browser) {}

    void create();  // a block
    // The block there is while nothing else is open: no document until somebody edits it, and gone once another model opens.
    void create_default();
    // Something new from the bytes of an .omo. only_copy: closing it asks, though nobody has edited it. False with the reason.
    bool create(const std::string& name, std::string_view omo, bool only_copy, std::string* error);
    OpenMesh* active() const { return static_cast<OpenMesh*>(documents_.active()); }

    // ---- Commands. Each does nothing when there is nothing for it to do.
    void fit();         // the Java editor's: one direction, the distance stays
    void reset_view();
    void set_mode(MeshMode mode);
    void next_mode();
    enum class Tool { grab, scale, inset, extrude, knife };
    void start(Tool tool);  // the same one again confirms it
    void start_box();
    void split_chosen_edges();
    void join_chosen();
    void make_face_of_chosen();
    void delete_chosen();  // faces, or parts when no mode is on
    void delete_parts();
    void merge_chosen(MergeAt at);
    void choose_all();
    void choose_loop(bool ring);  // from what is under the mouse
    void toggle_snap();
    void toggle_walk();
    void toggle_gizmo();
    bool working() const { return active() && (active()->busy() || active()->tool || active()->boxing); }  // then nothing else may edit
    ViewOptions& options() { return options_; }
    // Which of its panels show; the project keeps all but the parts'.
    PanelState& shown() { return shown_; }
    bool& shows_parts() { return shows_parts_; }
    void show_all_panels() { shown_ = {}, shows_parts_ = true; }
    void toggle_view_alone();  // hides everything but the view, or shows it all again
    Gizmo& gizmo() { return gizmo_; }
    bool shows_gizmo() const { return shows_gizmo_; }
    bool& shows_edges() { return shows_edges_; }

    std::function<void()> on_open;  // somebody asks for a file
    std::function<std::string(const char* command)> key_of;  // its key, "" for none
    std::function<void(const std::vector<std::string>& extensions, std::function<void(const fs::path&)>)> pick_picture;
    std::function<void(const std::string&)> say;
    std::function<void(const fs::path&)> on_drop;             // a file of the project onto the view
    std::function<bool(std::string_view type)> takes;         // whether that opens something

    // Where a point of the model is on screen, after a frame.
    ImVec2 on_screen(const Vec3& p) const;

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }
    void save_session(ProjectSession& project) override;
    void restore_session(const ProjectSession& project) override;
    bool keeps(const KeyChord& key) const override;

private:
    // Does it; what the engine refuses becomes the model's message.
    static bool attempt(OpenMesh& m, const std::function<void()>& what);
    static bool edit(OpenMesh& m, const std::string& label, const MeshDocument::What& what, const std::string& merge_key = {});

    // mesh_workspace.cpp
    void draw_view(OpenMesh& m);
    void draw_header(OpenMesh& m);
    void draw_marks(OpenMesh& m);  // what is going on, over the picture
    void draw_pane(OpenMesh& m);
    void draw_pane_close();
    void draw_camera_pane(Camera& c);
    void draw_rendering_pane();
    void draw_transform_pane();
    void follow_choice(const OpenMesh& m);  // the gizmo shows while parts are chosen
    bool gizmo_is_automatic() const;
    std::string tip(const std::string& text, const char* command) const;
    void work_tool(OpenMesh& m);
    void finish_tool(OpenMesh& m);
    void work_box(OpenMesh& m);
    void work_mouse(OpenMesh& m);
    void place_gizmo(OpenMesh& m);
    void take_drop();
    ViewportPanel::Hold hold(OpenMesh& m);
    void finish_gizmo(OpenMesh& m);
    MeshTool::Input input(const OpenMesh& m) const;
    float snap() const;  // the grid's step, 0 when it is off
    unsigned kinds(const OpenMesh& m) const;

    // mesh_parts_panel.cpp
    void draw_parts(OpenMesh& m);
    void start_rename(const std::string& id, const std::string& name) { renaming_ = id, name_ = name, rename_starts_ = true; }
    void draw_part(OpenMesh& m, const MeshState& s, std::size_t part);
    void draw_transform(OpenMesh& m, const MeshState& s);

    // mesh_shapes.cpp
    void draw_add_part_pane(OpenMesh& m);
    void add_part(OpenMesh& m);

    // mesh_properties.cpp
    void draw_properties(OpenMesh* m);  // with its window
    void draw_placement(OpenMesh& m);
    void draw_texture(OpenMesh& m);
    void draw_face_material(OpenMesh& m);
    void draw_shading(OpenMesh& m);

    ProjectSession& session_;
    Preferences& preferences_;
    SaveFlow& saving_;
    ProjectBrowser& browser_;
    DocumentSet documents_;
    std::weak_ptr<Savable> default_;
    void drop_default();
    ViewportPanel panel_;
    ViewportPanel::Result view_;
    ViewOptions options_;
    PanelState shown_;
    bool shows_parts_ = true;
    enum class Pane { none, camera, rendering, transform, add_part };
    Pane pane_ = Pane::none;  // over the left edge of the view
    bool over_pane_ = false;
    ViewportState stored_;  // as the project has them
    MeshMarks marks_;
    Picked under_;            // what the mouse is over
    bool tools_press_ = false;  // the left button went down for a tool: letting it go is no click
    Gizmo gizmo_;
    std::vector<std::pair<std::int32_t, std::array<float, 12>>> grabbed_;  // the parts the gizmo moves, as they were
    Transform before_;        // what it started from
    int look_ = 0;  // the direction that was picked last
    const OpenMesh* seen_ = nullptr;
    std::vector<std::string> seen_parts_;
    bool overridden_ = false;  // by the key, until something else is chosen
    std::optional<std::string> snap_setting_;  // none: not looked at yet
    bool shows_gizmo_ = false, shows_edges_ = false, snaps_ = false;
    float snap_step_ = 0.5f;
    // What somebody is typing or choosing in the panels.
    std::string renaming_, name_;
    bool rename_starts_ = false;
    int shape_ = 0;  // for a new part, with its name
    std::string part_name_;
    float smooth_angle_ = 30;
    bool shows_placement_ = true, shows_texture_ = true, shows_face_material_ = true, shows_shading_ = false;  // sections that are open
};

}  // namespace mason::editor
