#include "app/animation_workspace.hpp"

#include "app/cards.hpp"
#include "app/document_tabs.hpp"
#include "app/ui.hpp"

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace mason::editor {

namespace {

constexpr const char *kView = "Animation Viewport###animation.view", *kTimeline = "Animation Timeline###animation.timeline",
                     *kJoints = "Animation Joints###animation.joints", *kLayers = "Animation Layers###animation.layers",
                     *kInspector = "Key Inspector###animation.inspector", *kRig = "Control Rig###animation.rig", *kClip = "Animation Clip###animation.clip",
                     *kEvents = "Animation Events###animation.events", *kRetarget = "Retarget###animation.retarget";
constexpr std::string_view kPole = "|pole";  // behind an effector's name: its pole, not its target

void look_at_all(PreviewCamera& camera, const CharacterDocument& model) { camera.frame(model.model().low, model.model().high); }

std::string name_of(const fs::path& file) { return to_utf8(file.filename()); }

// What a clip and a model are called where the Java editor names them.
std::string clip_name(const OpenAnimation& a) {
    const std::string& name = a.state()->name;
    if (!name.empty()) return name;
    return a.path().empty() ? "clip" : to_utf8(a.path().stem());
}
std::string model_name(const CharacterDocument& model, const fs::path& file) {
    const std::string& name = model.state()->name;
    return name.empty() ? to_utf8(file.stem()) : name;
}

// A picture of the size there is room for, under the last thing that was drawn.
void show_picture(const Viewport& view, ImVec2 at, ImVec2 size) {
    // GL's rows go upwards.
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(view.texture()), at, {at.x + size.x, at.y + size.y}, {0, 1}, {1, 0});
}

// Why it cannot see, in the words of the Java editor, which names its own call too.
std::string eyes_problem(const std::string& why) {
    if (why.starts_with("cc_char_eyes_point")) return "first person: eyesPoint: " + why;
    if (why.starts_with("cc_char_view_mask")) return "first person: viewMask: " + why;
    return why;
}

// How many pixels a unit of this window is.
float pixel_scale() {
    const float own = ImGui::GetWindowViewport()->FramebufferScale.x;  // known when panels may leave the main window
    return own > 0 ? own : ImGui::GetIO().DisplayFramebufferScale.x;
}
int pixels(float length) { return std::max(1, static_cast<int>(length * pixel_scale())); }


}  // namespace

OpenAnimation::OpenAnimation(const Source& from, const fs::path& model_file, const fs::path& project, const Contributions& known)
    : AnimationDocument(from, model_file, project, known), player(*this) {
    look_at_all(camera, model());
}

void OpenAnimation::choose_joint(int to) {
    joint = to;
    keys.clear();
}

const std::string& OpenAnimation::layer_name(const AnimationState& s) {
    if (layer < 0 || layer >= static_cast<int>(s.layers.size())) {
        layer = 0;
        keys.clear();
    }
    return s.layers[static_cast<std::size_t>(layer)].name;
}

// --- Files ---

bool AnimationWorkspace::create(const fs::path& model, std::string* error) {
    error_.clear();
    note_.clear();
    try {
        documents_.add(std::make_shared<OpenAnimation>(OpenAnimation::Source{}, model, project(), known_));
        if (say) say("New animation for " + name_of(model));
        return true;
    } catch (const std::exception& e) {
        error_ = "Could not load " + name_of(model) + ": " + e.what();
        if (error) *error = e.what();
        return false;
    }
}

bool AnimationWorkspace::open_clip(std::string bytes, const std::string& name, const fs::path& model, std::string* error) {
    const OpenAnimation::Source source{{}, std::move(bytes), name};
    try {
        try {
            documents_.add(std::make_shared<OpenAnimation>(source, fs::path(), project(), known_));
        } catch (const ModelWanted&) {
            if (model.empty()) throw;
            documents_.add(std::make_shared<OpenAnimation>(source, model, project(), known_));
        }
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

bool AnimationWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    error_.clear();
    note_.clear();
    const auto open = [this, file](const fs::path& model) {
        documents_.add(std::make_shared<OpenAnimation>(OpenAnimation::Source{file, {}, {}}, model, project(), known_));
        if (say) say("Opened animation " + name_of(file));
    };
    try {
        open({});
        return true;
    } catch (const ModelWanted& e) {
        note_ = std::string(e.what()) + " - choose the model or character it animates.";
        if (error) *error = e.what();
        if (pick_model) {
            pick_model([this, open, name = name_of(file)](const fs::path& model) {
                note_.clear();
                try {
                    open(model);
                } catch (const std::exception& why) {
                    error_ = "Could not open " + name + ": " + why.what();
                }
            });
        }
    } catch (const std::exception& e) {
        error_ = "Could not open " + name_of(file) + ": " + e.what();
        if (error) *error = e.what();
    }
    return false;
}

AnimationWorkspace::Chosen AnimationWorkspace::later(const OpenAnimation& a, std::function<void(OpenAnimation&, const fs::path&)> what) const {
    const auto& all = documents_.all();
    const auto it = std::ranges::find(all, &a, &std::shared_ptr<Document>::get);
    return [open = std::weak_ptr<Document>(it == all.end() ? nullptr : *it), what = std::move(what)](const fs::path& p) {
        if (const auto still = open.lock()) attempt(static_cast<OpenAnimation&>(*still), [&] { what(static_cast<OpenAnimation&>(*still), p); });
    };
}

// --- Edits ---

bool AnimationWorkspace::attempt(OpenAnimation& a, const std::function<void()>& what) {
    try {
        what();
        return true;
    } catch (const std::exception& e) {
        a.error = e.what();
        return false;
    }
}

bool AnimationWorkspace::edit(OpenAnimation& a, const std::string& label, const std::string& merge_key, Array operations) {
    return attempt(a, [&] { a.edit(label, merge_key, std::move(operations)); });
}

void AnimationWorkspace::frame() {
    if (OpenAnimation* a = active()) look_at_all(a->camera, a->model());
}

void AnimationWorkspace::toggle_play() {
    if (OpenAnimation* a = active()) a->player.playing = !a->player.playing;
}

void AnimationWorkspace::step(int frames) {
    if (OpenAnimation* a = active()) a->player.step(frames);
    stepped_ = frames;
}

void AnimationWorkspace::key_joint() {
    OpenAnimation* const a = active();
    if (!a) return;
    if (a->joint < 0) {
        a->error = "select a joint to key";
        return;
    }
    a->layer_name(*a->state());
    attempt(*a, [&] { a->key(a->layer, a->joint, a->player.time()); });
}

// --- Layout ---

void AnimationWorkspace::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock, left_below = 0;
    ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.2f, nullptr, &middle);
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.3f, nullptr, &middle);
    left = ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.55f, nullptr, &left_below);
    const ImGuiID below = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, 0.34f, nullptr, &middle);
    ImGui::DockBuilderDockWindow(kJoints, left);
    ImGui::DockBuilderDockWindow(kLayers, left_below);
    ImGui::DockBuilderDockWindow(kView, middle);
    ImGui::DockBuilderDockWindow(kTimeline, below);
    Workspaces::dock_tabs(right, {kInspector, kRig, kClip, kEvents, kRetarget});
    Workspaces::show_first(right, kInspector);
}

std::vector<std::string> AnimationWorkspace::panels() const { return {kView, kTimeline, kJoints, kLayers, kInspector, kRig, kClip, kEvents, kRetarget}; }

std::vector<JavaPanel> AnimationWorkspace::java_panels() const {
    return {{"Animation Viewport", kView}, {"Animation Timeline", kTimeline}, {"Animation Joints", kJoints}, {"Animation Layers", kLayers},
            {"Key Inspector", kInspector}, {"Control Rig", kRig}, {"Animation Clip", kClip}, {"Animation Events", kEvents}, {"Retarget", kRetarget}};
}

void AnimationWorkspace::draw_toolbar() {
    draw_document_tabs(documents_, saving_);
    const OpenAnimation* const a = active();
    DocumentHeader header(a, header_actions);
    if (header.button("New for Model...", "A new clip for a model (.omo, or any model container a plugin reads)") && on_new) on_new(For::model);
    if (header.button("New for Character...", "A new clip for a characterized model (.omchar): IK by role, retargeting") && on_new) on_new(For::character);
    header.files();
    header.history();
    header.divide();
    header.reset_layout();
    header.about(a ? header_text(*a, clip_name(*a)) + "  on " + model_name(a->model(), a->model_path()) : "No animation open");
}

void AnimationWorkspace::draw_panels(float seconds, bool shown) {
    const int stepped = std::exchange(stepped_, 0);
    if (!shown) {
        was_shown_ = false;
        return;
    }
    OpenAnimation* const a = active();
    // An arrow that stays down steps on; the first step is a command's.
    for (const auto& [key, frames] : {std::pair{ImGuiKey_LeftArrow, -1}, std::pair{ImGuiKey_RightArrow, 1}}) {
        if (ImGui::IsKeyPressed(key, false)) repeated_ = stepped == frames ? frames : 0;
        else if (a && repeated_ == frames && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(key, true)) a->player.step(frames);
    }
    if (a) {
        a->player.advance(seconds);
        try {
            a->player.pose();
        } catch (const std::exception& e) {
            a->error = std::string("Pose: ") + e.what();
            a->player.playing = false;
        }
    }
    // The first time, ImGui shows the last one drawn of those in one place.
    const auto panel = [&](const char* name, void (AnimationWorkspace::*draw)(OpenAnimation&), ImGuiWindowFlags flags = 0) {
        if (ImGui::Begin(name, nullptr, flags) && a) {
            ImGui::PushID(a);  // so that what somebody types into belongs to this animation
            (this->*draw)(*a);
            ImGui::PopID();
        }
        ImGui::End();
    };
    panel(kRetarget, &AnimationWorkspace::draw_retarget);
    panel(kEvents, &AnimationWorkspace::draw_events);
    panel(kClip, &AnimationWorkspace::draw_clip);
    panel(kRig, &AnimationWorkspace::draw_rig);
    panel(kInspector, &AnimationWorkspace::draw_inspector);
    panel(kLayers, &AnimationWorkspace::draw_layers);
    panel(kJoints, &AnimationWorkspace::draw_joints);
    panel(kTimeline, &AnimationWorkspace::draw_timeline, ImGuiWindowFlags_NoScrollbar);
    if (ImGui::Begin(kView, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::PushID(a);
        draw_messages(a);
        if (a) draw_view(*a);
        else ImGui::TextWrapped("No animation is open. Start a clip with New for Model... / New for Character..., or Open... an .omanim.");
        ImGui::PopID();
    }
    ImGui::End();
    if (a && !ImGui::IsAnyItemActive() && !points_.held()) a->seal();  // whatever was dragged was let go
    if (!std::exchange(was_shown_, true)) ImGui::SetWindowFocus(kView);
}

// --- The view ---

ImVec2 AnimationWorkspace::on_screen(const Vec3& p) const {
    const OpenAnimation* const a = active();
    if (!a || view_.size.x < 1 || view_.size.y < 1) return {};
    const Lens camera = a->camera.lens(view_.size.x / view_.size.y);
    const auto at = on_picture({camera.view, camera.projection, view_.size.x, view_.size.y}, shown_at(a->player, p));
    return at ? ImVec2{view_.at.x + (*at)[0], view_.at.y + (*at)[1]} : ImVec2{};
}

// What went wrong, until somebody has read it.
void AnimationWorkspace::draw_messages(OpenAnimation* a) {
    const auto line = [](std::string& text, const ImVec4& color, const char* read) {
        if (text.empty()) return;
        ImGui::TextColored(color, "%s", text.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(read)) text.clear();
    };
    line(a && !a->error.empty() ? a->error : error_, {0.95f, 0.45f, 0.4f, 1}, "ok##animErr");
    line(note_, {0.95f, 0.8f, 0.4f, 1}, "ok##animNote");
}

void AnimationWorkspace::draw_view(OpenAnimation& a) {
    try {
        if (!viewport_) viewport_ = std::make_unique<Viewport>();
    } catch (const std::exception& e) {
        return ImGui::TextWrapped("Viewport unavailable: %s", e.what());
    }
    const ImVec2 room = ImGui::GetContentRegionAvail();
    view_.at = ImGui::GetCursorScreenPos();
    view_.size = {std::max(1.f, room.x), std::max(points(120), room.y - ImGui::GetFrameHeightWithSpacing() - points(4))};
    ImGui::InvisibleButton("##animationViewport", view_.size);
    // The space bar, which plays, presses it too after a click.
    const bool activated = ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left),
               deactivated = ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left), active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    if (a.first_person) {
        // A drag looks around and the arms follow, the wheel sets the lens. Nothing is taken hold of.
        if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1)) a.eyes.turn(io.MouseDelta.x, io.MouseDelta.y);
        if (hovered && io.MouseWheel != 0) a.eyes.zoom(io.MouseWheel);
    } else {
        const Lens camera = a.camera.lens(view_.size.x / view_.size.y);
        use_mouse(a, {camera.view, camera.projection, view_.size.x, view_.size.y}, activated, deactivated, active, hovered);
    }
    try {
        draw_picture(a, a.camera.lens(static_cast<float>(pixels(view_.size.x)) / static_cast<float>(pixels(view_.size.y))));
        show_picture(*viewport_, view_.at, view_.size);
    } catch (const std::exception& e) {
        return ImGui::TextWrapped("Viewport: %s", e.what());
    }
    draw_view_toggles(a);
}

void AnimationWorkspace::use_mouse(OpenAnimation& a, const Eye& eye, bool activated, bool deactivated, bool active, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    const float x = io.MousePos.x - view_.at.x, y = io.MousePos.y - view_.at.y;
    if (activated) {
        pressed_ = io.MousePos;
        std::vector<DragPoint> targets, poles;
        for (const AnimationHandle& h : a.player.handles()) {
            targets.push_back({h.effector, shown_at(a.player, h.target)});
            if (h.pole) poles.push_back({h.effector + std::string(kPole), shown_at(a.player, *h.pole)});
        }
        if (points_.press(eye, x, y, targets) || points_.press(eye, x, y, poles)) {
            const DragPoint& taken = *points_.held();
            a.effector = taken.id.ends_with(kPole) ? taken.id.substr(0, taken.id.size() - kPole.size()) : taken.id;
            pulls_ = false;
        }
    }
    if (points_.held()) {
        // Pressing one chooses it, and no more. Only a drag moves it and makes a key: in the Java editor a click does too.
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) {
            // Where the mouse is in the plane through the point that faces the camera.
            const auto on_plane = [&](float at_x, float at_y) -> std::optional<Vec3> {
                const Ray mouse = ray_at(eye, at_x, at_y);
                const Vec3 from = a.camera.position();
                float slope = 0, away = 0;
                for (std::size_t i = 0; i < 3; ++i) {
                    slope += mouse.direction[i] * (from[i] - dragged_[i]);
                    away += (dragged_[i] - mouse.origin[i]) * (from[i] - dragged_[i]);
                }
                if (std::abs(slope) < 1e-6f) return std::nullopt;
                Vec3 to{};
                for (std::size_t i = 0; i < 3; ++i) to[i] = mouse.origin[i] + mouse.direction[i] * (away / slope);
                return to;
            };
            if (!pulls_) {
                pulls_ = true;
                a.player.playing = false;
                const AnimationHandle* const now = a.player.handle(a.effector);
                const bool pole = points_.held()->id.ends_with(kPole);
                if (!now || (pole && !now->pole)) return points_.release();
                dragged_ = shown_at(a.player, pole ? *now->pole : now->target);
                // It keeps its distance to the mouse.
                const auto gripped = on_plane(pressed_.x - view_.at.x, pressed_.y - view_.at.y);
                for (std::size_t i = 0; i < 3; ++i) grip_[i] = gripped ? dragged_[i] - (*gripped)[i] : 0;
            }
            if (auto to = on_plane(x, y)) {
                for (std::size_t i = 0; i < 3; ++i) (*to)[i] += grip_[i];
                move_handle(a, *to);
            }
        } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            points_.release();
            a.seal();
        }
        return;
    }
    if (!hovered && !active) return;
    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) {
        a.camera.orbit(io.MouseDelta.x, io.MouseDelta.y);
    } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
        a.camera.pan(io.MouseDelta.x, io.MouseDelta.y);
    }
    if (io.MouseWheel != 0) a.camera.zoom(io.MouseWheel);
    const float dx = io.MousePos.x - pressed_.x, dy = io.MousePos.y - pressed_.y;
    if (!deactivated || dx * dx + dy * dy >= 9 || !a.player.overlay()) return;

    const Ray ray = ray_at(eye, x, y);
    const Vec3 from = model_point(a.player, ray.origin);
    Vec3 to = model_point(a.player, {ray.origin[0] + ray.direction[0], ray.origin[1] + ray.direction[1], ray.origin[2] + ray.direction[2]});
    for (std::size_t i = 0; i < 3; ++i) to[i] -= from[i];
    constexpr float reach = 8;  // pixels
    const float spread = std::tan(PreviewCamera::kFov / 2) * 2 / eye.height * reach;
    std::int32_t index = -1;
    if (cc_overlay_pick(a.player.overlay(), from.data(), to.data(), 0.004f, spread, 0, &index, nullptr) == CC_PICK_JOINT) a.choose_joint(index);
}

void AnimationWorkspace::move_handle(OpenAnimation& a, const Vec3& to) {
    const std::string id = points_.held()->id;
    const bool pole = id.ends_with(kPole);
    const auto at = model_point(a.player, to);
    const float time = a.player.time();
    Object members{{"effector", a.effector}, {"time", time}};
    if (!pole) members.emplace_back("weight", 1);
    members.emplace_back(pole ? "pole" : "pos", Array{at[0], at[1], at[2]});
    if (edit(a, (pole ? "pole " : "move ") + a.effector, std::format("drag:{}:{}", id, time), {operation("effector_key", std::move(members))})) dragged_ = to;
    else points_.release();
}

void AnimationWorkspace::draw_picture(OpenAnimation& a, const Lens& camera) {
    // A target that was just moved moves the model in the same picture.
    try {
        a.player.pose();
    } catch (const std::exception& e) {
        a.error = std::string("Pose: ") + e.what();
    }
    const int width = pixels(view_.size.x), height = pixels(view_.size.y);
    if (!a.gpu) a.gpu = std::make_unique<GpuModel>(a.model().model());
    ViewOptions options;
    options.preview = true;
    options.ground = a.model().model().low[1];
    options.lens = &camera;
    const float* skin = a.player.skin();
    const auto pose = [&](const float* base, auto& s, auto& w) { return a.player.pose_again(base, s, w); };
    if (a.first_person && a.eyes.look(a.model(), skin, a.player.world(), pose, static_cast<float>(width) / static_cast<float>(height))) {
        options.lens = &a.eyes.lens();
        skin = a.eyes.skin();
    } else {
        draw_animation(a.player, a.model(), {skeleton_, through_, a.joint, a.effector}, viewport_->shapes());
    }
    Scene scenes[2];
    std::size_t shown = 0;
    if (mesh_ && skin) {
        Scene& body = scenes[shown++];
        body.asset = &a.model().model();
        body.model = a.gpu.get();
        body.skin = skin;
        body.shapes = a.player.weights();
        if (held_.place(a.model(), skin, scenes[shown])) ++shown;
    }
    viewport_->render(width, height, Camera(), {scenes, shown}, options);
}

void AnimationWorkspace::draw_held_choice() {
    HeldItems& items = held_.items();
    if (!items.any()) return;
    const auto& all = items.list();
    const auto now = std::ranges::find(all, held_.holding(), &HeldItems::Listed::id);
    const char* const none = "(empty hands)";
    ImGui::SetNextItemWidth(points(170));
    if (ImGui::BeginCombo("Held##animation", held_.holding().empty() ? none : now == all.end() ? held_.holding().c_str() : now->label.c_str())) {
        if (ImGui::Selectable(none, held_.holding().empty())) held_.hold({});
        for (const HeldItems::Listed& i : all) {
            if (ImGui::Selectable((i.label + "###" + i.id).c_str(), i.id == held_.holding())) held_.hold(i.id);
        }
        ImGui::EndCombo();
    }
    if (!held_.holding().empty() && !held_.problem().empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("Held: %s", held_.problem().c_str());
    ImGui::SameLine();
}

void AnimationWorkspace::draw_view_toggles(OpenAnimation& a) {
    draw_held_choice();
    ImGui::Checkbox("Mesh", &mesh_);
    ImGui::SameLine();
    ImGui::Checkbox("Skeleton", &skeleton_);
    ImGui::SameLine();
    ImGui::Checkbox("X-ray", &through_);
    ImGui::SameLine();
    ImGui::Checkbox("Eyes", &a.first_person);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("First person from the character's eyes: its arms through the first-person lens");
    ImGui::SameLine();
    if (!a.first_person) {
        ImGui::TextDisabled("LMB: pick / drag IK targets / orbit  RMB/MMB: pan  wheel: zoom");
    } else if (!a.eyes.problem().empty()) {
        ImGui::TextDisabled("Eyes: %s", eyes_problem(a.eyes.problem()).c_str());
    } else {
        ImGui::TextDisabled("LMB: look (yaw %.0f, pitch %.0f)  wheel: FOV %.0f", static_cast<double>(a.eyes.yaw), static_cast<double>(a.eyes.pitch),
                            static_cast<double>(a.eyes.fov));
    }
}

// --- Another character's clip ---

void AnimationWorkspace::draw_retarget(OpenAnimation& a) {
    ImGui::TextWrapped("Preview a clip of another characterized model next to this one, then bake it onto this character as a layer (#160 retargeting; both need a "
                       "character definition).");
    if (ImGui::Button("Source character...") && pick_character) {
        pick_character(later(a, [](OpenAnimation& o, const fs::path& p) {
            o.source_character = p;
            o.source.reset();
            o.source_gpu.reset();
        }));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", a.source_character.empty() ? "(none)" : name_of(a.source_character).c_str());
    ImGui::BeginDisabled(a.source_character.empty());
    if (ImGui::Button("Source clip...") && pick_clip) {
        pick_clip(later(a, [root = project(), this](OpenAnimation& o, const fs::path& p) {
            o.source_gpu.reset();
            o.source.reset();
            try {
                o.source = std::make_unique<RetargetSource>(o.source_character, p, root, known_);
            } catch (const std::exception& e) {
                throw std::runtime_error(std::string("Retarget source: ") + e.what());
            }
        }));
    }
    ImGui::EndDisabled();
    if (!a.source) return;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", name_of(a.source->clip_file()).c_str());
    ImGui::Checkbox("Preview side by side", &a.source_shown);
    if (a.source_shown) draw_source(a);
    ImGui::SetNextItemWidth(points(160));
    ImGui::InputText("Layer##retarget", &a.source_layer);
    if (ImGui::Button("Bake onto this character")) {
        const bool blank = a.source_layer.find_first_not_of(" \t") == std::string::npos;
        try {
            a.source->bake_onto(a, blank ? "Retarget" : a.source_layer);
            if (say) say("Baked " + name_of(a.source->clip_file()) + " onto " + model_name(a.model(), a.model_path()));
        } catch (const std::exception& e) {
            a.error = std::string("Bake: ") + e.what();
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Creates (or replaces the keys of) that layer: one undo step");
}

void AnimationWorkspace::draw_source(OpenAnimation& a) {
    const float room = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const ImVec2 size{room, std::min(points(320), room)};
    const CharacterDocument& other = a.source->character();
    try {
        if (!source_viewport_) source_viewport_ = std::make_unique<Viewport>();
        if (!a.source_gpu) a.source_gpu = std::make_unique<GpuModel>(other.model());
        const int width = pixels(size.x), height = pixels(size.y);
        PreviewCamera camera;  // nobody turns this one
        look_at_all(camera, other);
        const Lens lens = camera.lens(static_cast<float>(width) / static_cast<float>(height));
        ViewOptions options;
        options.preview = true;
        options.ground = other.model().low[1];
        options.lens = &lens;
        Scene scene;
        scene.asset = &other.model();
        scene.model = a.source_gpu.get();
        scene.skin = a.source->pose(a.player.time());
        source_viewport_->render(width, height, Camera(), {&scene, 1}, options);
    } catch (const std::exception& e) {
        return ImGui::TextWrapped("Preview: %s", e.what());
    }
    show_picture(*source_viewport_, ImGui::GetCursorScreenPos(), size);
    ImGui::Dummy(size);
    ImGui::TextDisabled("source, in step with this clip's playhead (play to compare)");
}

}  // namespace mason::editor
