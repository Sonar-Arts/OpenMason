// The Animation workspace: makes .omanim files. A model is posed on a timeline, joint by joint or by its limbs' ends, in layers
// over each other; clips of other characters are carried over; and what a game is to hear and read while it plays is put beside it.
#pragma once

#include "app/document_header.hpp"
#include "app/held_view.hpp"
#include "app/save_flow.hpp"
#include "app/workspaces.hpp"
#include "model/animation_keys.hpp"
#include "model/animation_player.hpp"
#include "view/animation_shapes.hpp"
#include "view/eyes.hpp"
#include "view/point_drag.hpp"
#include "view/preview_camera.hpp"

namespace mason::editor {

// An open animation, what is chosen in it, and where it plays.
struct OpenAnimation final : AnimationDocument {
    OpenAnimation(const Source& source, const fs::path& model, const fs::path& project, const Contributions& known);

    void choose_joint(int joint);  // and no keys
    const std::string& layer_name(const AnimationState& s);  // of the one that is chosen; the base when that is gone

    int layer = 0, joint = -1;  // -1: none
    std::string effector;       // "": none
    KeyChoice keys;
    AnimationPlayer player;
    std::string error;        // stays until somebody has read it
    int easing = 0;           // of the next key

    // The keys that are dragged on the timeline.
    struct Drag {
        bool keys = false, playhead = false;
        float from = 0, moved = 0;
    } drag;

    PreviewCamera camera;
    EyesView eyes;
    bool first_person = false;
    std::unique_ptr<GpuModel> gpu;

    std::unique_ptr<RetargetSource> source;
    fs::path source_character;
    std::string source_layer = "Retarget";
    bool source_shown = true;
    std::unique_ptr<GpuModel> source_gpu;
};

class AnimationWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "animation";
    static constexpr int kLayoutVersion = 2;

    AnimationWorkspace(const Contributions& known, const GameTargets& targets, const ProjectSession& session, SaveFlow& saving)
        : known_(known), session_(session), saving_(saving), held_(known, targets) {}

    // A new clip for a model or a character. False with the reason.
    bool create(const fs::path& model, std::string* error);
    // A clip that somebody else keeps, an asset's, and what it is called there. model: what it is for when it does not say itself.
    // For #211: whoever gave it takes active()->clip() back.
    bool open_clip(std::string bytes, const std::string& name, const fs::path& model, std::string* error);

    OpenAnimation* active() const { return static_cast<OpenAnimation*>(documents_.active()); }
    void frame();  // looks at the whole model
    void toggle_play();
    void step(int frames);
    void key_joint();     // where it is now, on the chosen layer
    void remove_chosen();  // keys
    HeldView& held() { return held_; }

    // Somebody wants to pick a file: a character or a model, a character, a clip.
    using Chosen = std::function<void(const fs::path&)>;
    std::function<void(Chosen)> pick_model;
    std::function<void(Chosen)> pick_character, pick_clip;
    enum class For { model, character };
    std::function<void(For)> on_new;  // somebody asks for a new clip: for which one?
    std::function<void(const std::string&)> say;

    // Where a point of the model is on screen, after a frame.
    ImVec2 on_screen(const Vec3& p) const;
    // Where a time is in a row of the timeline, after a frame; the rows are those of key_rows.
    ImVec2 place_of(std::size_t row, float time) const;

    HeaderActions header_actions;  // of the row above its panels

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override;
    void draw_panels(float seconds, bool shown) override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &documents_; }

private:
    using State = std::shared_ptr<const AnimationState>;
    // Does it; what the engine refuses becomes the animation's message.
    static bool attempt(OpenAnimation& a, const std::function<void()>& what);
    static bool edit(OpenAnimation& a, const std::string& label, const std::string& merge_key, Array operations);
    fs::path project() const { return session_.is_open() ? session_.root() : fs::path(); }
    // For a dialog that answers when the animation may be closed.
    Chosen later(const OpenAnimation& a, std::function<void(OpenAnimation&, const fs::path&)> what) const;

    // animation_workspace.cpp
    void draw_view(OpenAnimation& a);
    void draw_messages(OpenAnimation* a);
    void draw_picture(OpenAnimation& a, const Lens& camera);
    void draw_view_toggles(OpenAnimation& a);
    void draw_held_choice();
    void use_mouse(OpenAnimation& a, const Eye& eye, bool activated, bool deactivated, bool active, bool hovered);
    void move_handle(OpenAnimation& a, const Vec3& to);
    void draw_retarget(OpenAnimation& a);
    void draw_source(OpenAnimation& a);
    // animation_timeline.cpp
    void draw_timeline(OpenAnimation& a);
    void draw_transport(OpenAnimation& a, const AnimationState& s);
    void draw_rows(OpenAnimation& a, const AnimationState& s);
    void draw_row(const OpenAnimation& a, const KeyRow& row, float y) const;
    void press_row(OpenAnimation& a, const KeyRow& row, float x);
    void move_chosen(OpenAnimation& a, float offset);
    void draw_key_menu(OpenAnimation& a);
    // animation_panels.cpp
    void draw_joints(OpenAnimation& a);
    void draw_inspector(OpenAnimation& a);
    void draw_joint(OpenAnimation& a, const AnimationState& s);
    void draw_shapes(OpenAnimation& a, const AnimationState& s);
    void draw_layers(OpenAnimation& a);
    void draw_layer(OpenAnimation& a, const AnimationState& s);
    // animation_clip_panels.cpp
    void draw_rig(OpenAnimation& a);
    void draw_effector(OpenAnimation& a, const AnimationState::Effector& e);
    void draw_clip(OpenAnimation& a);
    void draw_clip_layer(OpenAnimation& a, const AnimationState& s);
    void draw_events(OpenAnimation& a);
    void draw_curve(OpenAnimation& a, const AnimationState& s, const AnimationState::Curve& c);
    void draw_curve_key(OpenAnimation& a, const AnimationState::Curve& c);

    const Contributions& known_;
    const ProjectSession& session_;
    SaveFlow& saving_;
    DocumentSet documents_;
    std::unique_ptr<Viewport> viewport_, source_viewport_;  // made when they first show
    struct Shown {
        ImVec2 at{}, size{};  // on screen
    } view_;
    struct Rows {
        ImVec2 at{};  // the corner of the first one, where times begin
        float width = 1, height = 1, duration = 1;
    } rows_;
    PointDrag points_;   // the target or pole that is dragged,
    Vec3 dragged_{};     // and where it is now
    Vec3 grip_{};        // from the mouse to it
    bool pulls_ = false;  // it was moved since it was pressed
    ImVec2 pressed_{};   // where the mouse went down in the view
    HeldView held_;
    bool mesh_ = true, skeleton_ = true, through_ = true;
    bool was_shown_ = false;
    int stepped_ = 0, repeated_ = 0;  // frames, by a key: in this frame, and while it is held
    std::string error_, note_;        // of opening one
    std::string new_layer_, new_event_, payload_;
    float curve_value_ = 0;
    // The weight somebody set to key, for as long as the layer and the playhead stay.
    struct KeyWeight {
        std::string layer;
        double time = -1;
        float value = 1;
    } key_weight_;
};

}  // namespace mason::editor
