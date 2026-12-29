#include "app/animation_workspace.hpp"

#include "app/document_tabs.hpp"
#include "app/ui.hpp"

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace mason::editor {

namespace {

constexpr const char *kView = "Animation###animation.view", *kTimeline = "Timeline###animation.timeline", *kJoints = "Joints###animation.joints",
                     *kLayers = "Layers###animation.layers", *kInspector = "Inspector###animation.inspector", *kRig = "Control Rig###animation.rig",
                     *kClip = "Clip###animation.clip", *kEvents = "Events###animation.events", *kRetarget = "Retarget###animation.retarget";
constexpr float kFov = 45;
constexpr std::string_view kPole = "|pole";  // behind an effector's name: its pole, not its target

void look_at_all(Camera& camera, const CharacterDocument& model) {
    camera.set(4, 10, 200, kFov);  // from the front, a little to its side
    camera.frame(model.model().low, model.model().high);
}

}  // namespace

OpenAnimation::OpenAnimation(const Source& from, const fs::path& model_file, const fs::path& project, const Contributions& known)
    : AnimationDocument(from, model_file, project, known), player(*this) {
    look_at_all(camera, model());
    camera.update(1);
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
    try {
        documents_.add(std::make_shared<OpenAnimation>(OpenAnimation::Source{}, model, project(), known_));
        return true;
    } catch (const std::exception& e) {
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
    const auto open = [this, file](const fs::path& model) { documents_.add(std::make_shared<OpenAnimation>(OpenAnimation::Source{file, {}, {}}, model, project(), known_)); };
    try {
        open({});
        return true;
    } catch (const ModelWanted& e) {
        if (error) *error = std::string(e.what()) + ". Choose the one it moves";
        if (pick_model) {
            pick_model(e.what(), [this, open, name = to_utf8(file.filename())](const fs::path& model) {
                try {
                    open(model);
                } catch (const std::exception& why) {
                    if (say) say(name + ": " + why.what());
                }
            });
        }
    } catch (const std::exception& e) {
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
    a.note.clear();
    a.error.clear();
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
    if (OpenAnimation* a = active()) a->camera.frame(a->model().model().low, a->model().model().high);
}

void AnimationWorkspace::toggle_play() {
    if (OpenAnimation* a = active()) a->player.playing = !a->player.playing;
}

void AnimationWorkspace::step(int frames) {
    if (OpenAnimation* a = active()) a->player.step(frames);
}

void AnimationWorkspace::key_joint() {
    OpenAnimation* const a = active();
    if (!a) return;
    if (a->joint < 0) {
        a->error = "Choose the joint to key";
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
    if (ImGui::Button("New...") && on_new) on_new();
    help("A clip for a model, or for a character: that has roles, for clips that others can play too");
    ImGui::SameLine();
    ImGui::BeginDisabled(!active());
    if (ImGui::Button("Frame")) frame();
    help("Look at the whole model");
    ImGui::EndDisabled();
    const auto toggle = [](const char* label, bool& on, const char* what) {
        ImGui::SameLine();
        ImGui::Checkbox(label, &on);
        help(what);
    };
    toggle("Model", mesh_, "The model itself");
    toggle("Skeleton", skeleton_, "Its joints. A click chooses one");
    toggle("X-Ray", through_, "Shows joints and targets through the model");
    toggle("Grid", grid_, "The ground under its feet, one line a block");
}

void AnimationWorkspace::draw_panels(float seconds, bool shown) {
    OpenAnimation* const a = active();
    if (!shown) return;
    if (a) {
        for (Camera* c : {&a->camera, &a->source_camera}) {
            c->mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
            c->pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
            c->update(seconds);
        }
        a->player.advance(seconds);
        try {
            a->player.pose();
        } catch (const std::exception& e) {
            a->error = e.what();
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
    constexpr ImGuiWindowFlags still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    panel(kRetarget, &AnimationWorkspace::draw_retarget);
    panel(kEvents, &AnimationWorkspace::draw_events);
    panel(kClip, &AnimationWorkspace::draw_clip);
    panel(kRig, &AnimationWorkspace::draw_rig);
    panel(kInspector, &AnimationWorkspace::draw_inspector);
    panel(kLayers, &AnimationWorkspace::draw_layers);
    panel(kJoints, &AnimationWorkspace::draw_joints);
    panel(kTimeline, &AnimationWorkspace::draw_timeline, still);
    if (ImGui::Begin(kView, nullptr, still)) {
        if (a) {
            ImGui::PushID(a);
            draw_view(*a);
            ImGui::PopID();
        } else {
            hint("No animation is open. Make one for a model, or open an animation file.");
        }
    }
    ImGui::End();
    if (a && !ImGui::IsAnyItemActive()) a->seal();  // whatever was dragged was let go
}

// --- The view ---

ImVec2 AnimationWorkspace::on_screen(const Vec3& p) const {
    const OpenAnimation* const a = active();
    if (!a || view_.size.x < 1 || view_.size.y < 1) return {};
    const auto at = on_picture({a->camera.view(), a->camera.projection(view_.size.x / view_.size.y), view_.size.x, view_.size.y}, shown_at(a->player, p));
    return at ? ImVec2{view_.at.x + (*at)[0], view_.at.y + (*at)[1]} : ImVec2{};
}

void AnimationWorkspace::draw_view_bar(OpenAnimation& a) {
    if (!a.error.empty()) {
        toned_text(Tone::error, a.error);
        if (ImGui::SmallButton("Dismiss")) a.error.clear();
    }
    if (!a.note.empty()) hint(a.note);
    ImGui::Checkbox("Eyes", &a.first_person);
    help("As the character sees itself: its arms alone. A drag looks around, the wheel zooms");
    held_.draw_choice();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", to_utf8(a.model_path().filename()).c_str());
    help(to_utf8(a.model_path()));
    if (a.first_person && !a.eyes.problem().empty()) toned_text(Tone::warning, a.eyes.problem());
    held_.draw_problem();
}

void AnimationWorkspace::move_handle(OpenAnimation& a, const DragPoint& p) {
    const bool pole = p.id.ends_with(kPole);
    const std::string name = pole ? p.id.substr(0, p.id.size() - kPole.size()) : p.id;
    const auto at = model_point(a.player, p.at);
    const float time = a.player.time();
    Object members{{"effector", name}, {"time", time}};
    if (!pole) members.emplace_back("weight", 1);
    members.emplace_back(pole ? "pole" : "pos", Array{at[0], at[1], at[2]});
    if (!edit(a, "Move " + name, std::format("drag:{}:{}", p.id, time), {operation("effector_key", std::move(members))})) points_.release();
}

void AnimationWorkspace::draw_view(OpenAnimation& a) {
    draw_view_bar(a);
    ViewportPanel::Points points{points_, {}, [&](const DragPoint& p) {
                                     a.player.playing = false;
                                     a.effector = p.id.ends_with(kPole) ? p.id.substr(0, p.id.size() - kPole.size()) : p.id;
                                 },
                                 [&](const DragPoint& p) { move_handle(a, p); }, [&] { a.seal(); }};
    for (const AnimationHandle& h : a.player.handles()) {
        points.all.push_back({h.effector, shown_at(a.player, h.target)});
        if (h.pole) points.all.push_back({h.effector + std::string(kPole), shown_at(a.player, *h.pole)});
    }
    view_ = panel_.draw(a.camera, [&](int width, int height) {
        // A target that was just moved moves the model in the same picture.
        try {
            a.player.pose();
        } catch (const std::exception& e) {
            a.error = e.what();
        }
        Viewport& view = panel_.viewport();
        if (!a.gpu) a.gpu = std::make_unique<GpuModel>(a.model().model());
        ViewOptions options;
        options.grid = grid_;
        options.ground = a.model().model().low[1];
        Scene scenes[2];
        std::size_t shown = 0;
        const float* skin = a.player.skin();
        const auto pose = [&](const float* base, auto& s, auto& w) { return a.player.pose_again(base, s, w); };
        const bool eyes = a.first_person && a.eyes.look(a.model(), skin, a.player.world(), pose, static_cast<float>(width) / static_cast<float>(height));
        if (eyes) {
            options.lens = &a.eyes.lens();
            skin = a.eyes.skin();
        } else {
            draw_animation(a.player, a.model(), {skeleton_, through_, a.joint, a.effector}, view.shapes());
        }
        if (mesh_ && skin) {
            Scene& body = scenes[shown++];
            body.asset = &a.model().model();
            body.model = a.gpu.get();
            body.skin = skin;
            body.shapes = a.player.weights();
        }
        if (held_.place(a.model(), skin, scenes[shown])) ++shown;
        view.render(width, height, a.camera, {scenes, shown}, options);
    }, nullptr, a.first_person ? &a.eyes : nullptr, &points);
    if (!view_.clicked || a.first_person || !skeleton_ || !a.player.overlay()) return;

    constexpr float reach = 8;  // pixels
    const float width = view_.size.x, height = view_.size.y;
    const Ray ray = ray_at({a.camera.view(), a.camera.projection(width / height), width, height}, view_.mouse->x / view_.scale, view_.mouse->y / view_.scale);
    const Vec3 from = model_point(a.player, ray.origin);
    Vec3 to = model_point(a.player, {ray.origin[0] + ray.direction[0], ray.origin[1] + ray.direction[1], ray.origin[2] + ray.direction[2]});
    for (std::size_t i = 0; i < 3; ++i) to[i] -= from[i];
    const float spread = std::tan(a.camera.fov() * std::numbers::pi_v<float> / 360) * 2 / height * reach;
    std::int32_t index = -1;
    if (cc_overlay_pick(a.player.overlay(), from.data(), to.data(), 0.004f, spread, 0, &index, nullptr) == CC_PICK_JOINT) a.choose_joint(index);
}

// --- Another character's clip ---

void AnimationWorkspace::draw_retarget(OpenAnimation& a) {
    hint("Carries a clip of another character over to this one, by their roles.");
    if (ImGui::Button("Source Character...") && pick_character) {
        pick_character(later(a, [](OpenAnimation& o, const fs::path& p) {
            o.source_character = p;
            o.source.reset();
            o.source_gpu.reset();
        }));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", a.source_character.empty() ? "None" : to_utf8(a.source_character.filename()).c_str());
    ImGui::BeginDisabled(a.source_character.empty());
    if (ImGui::Button("Source Clip...") && pick_clip) {
        pick_clip(later(a, [root = project(), this](OpenAnimation& o, const fs::path& p) {
            o.source_gpu.reset();
            o.source = std::make_unique<RetargetSource>(o.source_character, p, root, known_);
            look_at_all(o.source_camera, o.source->character());
        }));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", a.source ? to_utf8(a.source->clip_file().filename()).c_str() : "None");
    if (!a.source) return;

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::InputText("Layer", &a.source_layer);
    help("Where it goes. A layer of this name is made, or its keys are replaced");
    ImGui::BeginDisabled(a.source_layer.empty());
    if (ImGui::Button("Bake")) {
        attempt(a, [&] {
            a.source->bake_onto(a, a.source_layer);
            a.note = std::format("{} is on layer {}", to_utf8(a.source->clip_file().filename()), a.source_layer);
        });
    }
    help("Keys this character as the other one moves: one step to undo");
    ImGui::EndDisabled();
    ImGui::Checkbox("Side by Side", &a.source_shown);
    help("The other one at the same time");
    if (!a.source_shown) return;
    const float room = ImGui::GetContentRegionAvail().x;
    if (ImGui::BeginChild("##source", {room, std::min(room, ImGui::GetFontSize() * 20)}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        source_panel_.draw(a.source_camera, [&](int width, int height) {
            const CharacterDocument& other = a.source->character();
            if (!a.source_gpu) a.source_gpu = std::make_unique<GpuModel>(other.model());
            ViewOptions options;
            options.grid = grid_;
            options.ground = other.model().low[1];
            Scene scene;
            try {
                scene.skin = a.source->pose(a.player.time());
            } catch (const std::exception& e) {
                a.error = e.what();
            }
            scene.asset = &other.model();
            scene.model = a.source_gpu.get();
            source_panel_.viewport().render(width, height, a.source_camera, {&scene, 1}, options);
        });
    }
    ImGui::EndChild();
}

}  // namespace mason::editor
