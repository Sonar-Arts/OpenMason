// The Model workspace: makes .omo models. Parts are put together from shapes, their vertices, edges and faces are edited with the mouse,
// faces get textures and shading, and "Rigging" gives the model bones, sockets, weights, shape keys and vertex groups.
// The scene viewer (scene_viewer.hpp), which places such models, has its panels here too, as in the Java editor.
#pragma once

#include "app/project_browser.hpp"
#include "app/save_flow.hpp"
#include "app/scene_viewer.hpp"
#include "app/viewport_panel.hpp"
#include "app/workspaces.hpp"
#include "model/mesh_rig.hpp"
#include "model/mesh_selection.hpp"
#include "model/mesh_tools.hpp"
#include "view/edit_model.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace mason::editor {

// An open model, what is chosen in it, and how it is looked at.
struct OpenMesh final : MeshDocument {
    using MeshDocument::MeshDocument;

    MeshSelection selection;           // vertices, edges, faces
    std::vector<std::string> parts;    // chosen ones, by id; the last is the active one
    std::string bone, socket;          // the chosen one, by id; the gizmo takes the socket before the bone, and that before the parts
    std::string key, group;            // that are shown in "Rigging", by name
    ShapePreview preview;
    WeightBrush brush;
    std::set<std::string> left_out;    // bones that weights are not bound to
    struct Said {
        std::string text;
        bool error = false;
    };
    Said skin_said, key_said, group_said;  // what came of the last thing done in a section
    // Another model at a socket, to see how it fits. Never saved.
    struct Test {
        Test(std::string label_, ModelAsset asset_) : label(std::move(label_)), asset(std::move(asset_)) {}
        std::string label;
        ModelAsset asset;
        std::unique_ptr<GpuModel> gpu;  // made when it is first drawn
    };
    std::map<std::string, std::shared_ptr<Test>> tests;  // by the socket's id
    std::unique_ptr<MeshTool> tool;    // at work
    bool boxing = false;               // the next drag chooses what is in its rectangle
    std::optional<ImVec2> box_from;    // where it began, in the view
    std::string error, note;           // of the last thing that was done
    // The file a texture was chosen from; the model keeps only what was in it.
    std::pair<std::shared_ptr<const std::string>, std::string> texture_from;

    Camera camera;
    std::unique_ptr<EditModel> gpu;    // made when it is first drawn
    std::unique_ptr<MeshOverlay> overlay;
    std::unique_ptr<WeightHeat> heat;  // while weights are painted

    bool chosen(std::string_view part) const { return std::ranges::contains(parts, part); }
    void choose_part(const std::string& id, bool more);  // more: beside the others, or no longer
    void choose_bone(const std::string& id);
    void choose_socket(const std::string& id);
    void choose_nothing() { parts.clear(), bone.clear(), socket.clear(); }
    void forget_gone();  // what was chosen or shown and is no longer there
    // Does it; what is refused becomes `error`. False then.
    bool attempt(const std::function<void()>& what);
    // Those of the chosen parts that are there, as places in the list.
    std::vector<std::int32_t> part_places() const;
    Mat4 placed() const;  // the whole model's transform
};

class MeshWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "model";
    static constexpr int kLayoutVersion = 5;

    MeshWorkspace(ProjectSession& session, Preferences& preferences, SaveFlow& saving, ProjectBrowser& browser)
        : session_(session), preferences_(preferences), saving_(saving), browser_(browser), scenes_(session, preferences, saving) {}

    SceneViewer& scenes() { return scenes_; }
    // The two views in the middle: which of them somebody works in. That one's documents have the tabs, undo and save.
    enum class Center { model, scene };
    Center center() const { return center_; }
    void bring_forward(Center which);

    void create();  // a block
    // The block there is while nothing else is open: no document until somebody edits it, and gone once another model opens.
    void create_default();
    // Something new from the bytes of an .omo. only_copy: closing it asks, though nobody has edited it. False with the reason.
    bool create(const std::string& name, std::string_view omo, bool only_copy, std::string* error);
    const DocumentSet& model_documents() const { return documents_; }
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
    // Which of its panels show; the project keeps all but "Rigging".
    PanelState& shown() { return shown_; }
    bool& shows_rigging() { return shows_rigging_; }
    bool& shows_assistant() { return shows_assistant_; }
    void show_all_panels() { shown_ = {}, shows_rigging_ = shows_assistant_ = true; }
    void toggle_view_alone();  // hides everything but the view, or shows it all again
    Gizmo& gizmo() { return gizmo_; }
    bool shows_gizmo() const { return shows_gizmo_; }
    void show_gizmo(bool on);  // as the key does
    bool gizmo_is_automatic() const;  // it shows while parts are chosen
    void follow_choice(const OpenMesh& m);
    bool& shows_edges() { return shows_edges_; }
    bool& shows_bones() { return shows_bones_; }
    void toggle_brush();  // painting weights

    std::function<void(const char* window, bool& shown)> draw_assistant;  // its panel is here, as in the Java editor
    std::function<void()> on_open;  // somebody asks for a file
    std::function<std::string(const char* command)> key_of;  // its key, "" for none
    std::function<void(const std::vector<std::string>& extensions, std::function<void(const fs::path&)>)> pick_picture;
    // Asks for a file with a model in it, a game's too.
    std::function<void(std::function<void(const fs::path&, ModelAsset)>)> pick_model;
    // "Edit Texture". What it throws is shown in the panel.
    std::function<void(const std::shared_ptr<OpenMesh>& model, int face)> on_edit_face;
    std::function<void(const std::string&)> say;
    std::function<void(const fs::path&)> on_drop;             // a file of the project onto the view
    std::function<bool(std::string_view type)> takes;         // whether that opens something

    // ---- The view while no window shows it, too
    // The model in front, which has to be there, as it is now: as large as the picture was last.
    const Viewport& picture();
    std::array<int, 2> picture_size() const { return picture_size_; }
    mdd_buffer* marks() { return panel_.viewport().shapes(); }  // what is added shows as long as its style says

    // Where a point of the model is on screen, after a frame.
    ImVec2 on_screen(const Vec3& p) const;

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return center_ == Center::scene ? &scenes_.documents() : &documents_; }
    std::vector<DocumentSet*> document_sets() override { return {&documents_, &scenes_.documents()}; }
    std::string_view command_context() const override { return center_ == Center::scene ? SceneViewer::kContext : ""; }
    void save_session(ProjectSession& project) override;
    void restore_session(const ProjectSession& project) override;
    bool keeps(const KeyChord& key) const override;

private:
    static bool attempt(OpenMesh& m, const std::function<void()>& what) { return m.attempt(what); }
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
    bool gizmo_works(const OpenMesh& m) const;  // it shows, and nothing else has the mouse
    void render(OpenMesh& m, int width, int height, float seconds);
    std::string tip(const std::string& text, const char* command) const;
    void work_tool(OpenMesh& m);
    void finish_tool(OpenMesh& m);
    void work_box(OpenMesh& m);
    void work_mouse(OpenMesh& m);
    bool work_brush(OpenMesh& m);  // before the view is drawn. True: the left button is the brush's
    void draw_tests(OpenMesh& m, std::vector<Scene>& into);
    void mark_socketed(const OpenMesh& m);
    void place_gizmo(OpenMesh& m);
    void take_drop();
    ViewportPanel::Hold hold(OpenMesh& m);
    ViewportPanel::Hold hold_rig(OpenMesh& m);  // the chosen socket or bone
    void finish_gizmo(OpenMesh& m);
    MeshTool::Input input(const OpenMesh& m) const;
    float snap() const;  // the grid's step, 0 when it is off
    unsigned kinds(const OpenMesh& m) const;

    // rigging_panel.cpp
    enum class Pane { none, camera, rendering, transform, add_part, add_bone, part_transform };
    struct Tree;
    void draw_rigging(OpenMesh& m);
    void draw_hierarchy(OpenMesh& m);
    void draw_part_node(Tree& tree, std::size_t place, int depth);
    void draw_bone_node(Tree& tree, std::size_t place, int depth);
    void draw_socket_node(Tree& tree, std::size_t place, int depth);
    void draw_below(Tree& tree, const std::string& id, int depth);
    void draw_part_menu(OpenMesh& m, const MeshState& s, std::size_t place);
    void start_rename(const std::string& id, const std::string& name) { renaming_ = id, name_ = name, rename_starts_ = true; }
    void draw_rename(OpenMesh& m, std::int32_t part);
    void attach_part(OpenMesh& m, const std::string& part, const std::string& parent);
    void remove_parts(OpenMesh& m, std::vector<std::int32_t> places);
    void draw_test_items(OpenMesh& m, const std::string& socket);
    void draw_socket_list(OpenMesh& m);
    bool draw_name(const std::string& id, const std::string& name);
    void draw_bone_inspector(OpenMesh& m);
    void draw_socket_inspector(OpenMesh& m);
    void toggle_pane(Pane pane);
    void draw_part_transform_pane(OpenMesh& m);
    void draw_add_bone_pane(OpenMesh& m);

    // rigging_skin.cpp
    void act(OpenMesh::Said& said, const char* what, const std::function<std::string()>& how);
    static void draw_said(const OpenMesh::Said& said);
    void draw_history(OpenMesh& m);
    void draw_skin(OpenMesh& m);
    void draw_bind(OpenMesh& m, const MeshState& s, const Places& parts);
    void draw_clean_up(OpenMesh& m, const Places& parts);
    void draw_brush(OpenMesh& m, const MeshState& s);

    // rigging_shapes.cpp
    void draw_shape_keys(OpenMesh& m);
    void draw_capture(OpenMesh& m);
    void draw_key(OpenMesh& m, const MeshState::Key& k, int place, int count);
    void draw_vertex_groups(OpenMesh& m);
    void draw_group(OpenMesh& m, const MeshState::Group& g, int place, int count, const std::vector<std::int32_t>& chosen);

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
    SceneViewer scenes_;
    Center center_ = Center::model;
    Center tab_ = Center::model;  // of the two, the one in front: what the project records
    Center wanted_ = Center::model;
    int asking_ = 0;              // frames in which it is still brought to the front: its window may not be there at first
    void note_center(bool model_visible, bool model_focused);
    void restore_model(const ProjectSession& project);
    DocumentSet documents_;
    std::weak_ptr<Savable> default_;
    void drop_default();
    ViewportPanel panel_;
    ViewportPanel::Result view_;
    std::array<int, 2> picture_size_{800, 600};  // in pixels
    ViewOptions options_;
    PanelState shown_;
    bool shows_rigging_ = true, shows_assistant_ = true;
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
    std::vector<std::string> seen_choice_;
    bool overridden_ = false;  // by the key, until something else is chosen
    std::optional<std::string> snap_setting_;  // none: not looked at yet
    bool shows_gizmo_ = false, shows_edges_ = false, shows_bones_ = false, snaps_ = false;
    bool brush_orbits_ = false;  // the left button went down beside the mesh: until it is let go it turns the camera
    std::pair<std::int64_t, std::vector<std::int32_t>> socketed_{-1, {}};  // faces with a socket, by the model's revision
    float snap_step_ = 0.5f;
    // What somebody is typing or choosing in the panels.
    std::string renaming_, name_;
    bool rename_starts_ = false;
    int shape_ = 0;  // for a new part, with its name
    std::string part_name_, bone_name_;
    std::string inspected_, typed_name_;  // the name of the bone or socket with this id
    bool typing_name_ = false;
    struct {
        bool all_parts = false, rigid = false;
        float falloff = 2, min_weight = 0.05f;
        int max_joints = 0;
        float prune_below = 0.05f;
        int mirror_axis = 0, mirror_direction = 0;
        float mirror_tolerance = 0.01f;
    } skin_;
    struct KeyFields {
        std::string of, name;
        float value = 0;
        std::array<float, 2> range{0, 1};
        bool typing = false;
    } key_fields_;  // of the chosen key
    std::string new_key_ = "Key", new_group_ = "Group", group_name_, group_name_of_;
    float group_weight_ = 1;
    float smooth_angle_ = 30;
    bool shows_placement_ = true, shows_texture_ = true, shows_face_material_ = true, shows_shading_ = false;  // sections that are open
};

}  // namespace mason::editor
