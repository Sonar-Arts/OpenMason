// The clip, control-rig and event panels of the Animation workspace.
#include "app/animation_workspace.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "core/value.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace mason::editor {

namespace {

// As the Java editor's: on the last item, at once.
void tip(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

Array xyz(const AnimationState::Vector& v) { return {v[0], v[1], v[2]}; }

std::string join(const std::vector<std::string>& values) {
    std::string out;
    for (const std::string& value : values) {
        if (!out.empty()) out += ", ";
        out += value;
    }
    return out;
}

const CharacterDocument::Joint* chosen_joint(const OpenAnimation& a) {
    if (a.joint < 0) return nullptr;
    const auto index = static_cast<std::size_t>(a.joint);
    return index < a.model().joints().size() ? &a.model().joints()[index] : nullptr;
}

constexpr ImU32 kCurveLine = 0xFF80D0FF, kCurvePoint = 0xFFFFFFFF, kPlayhead = 0xFF4060FF;

}  // namespace

// --- The control rig ---

void AnimationWorkspace::draw_rig(OpenAnimation& a) {
    ImGui::TextWrapped("Effectors drive limbs by IK; their keys always bake into the joint tracks. Match switches a limb between FK and IK at the playhead without "
                       "moving it.");
    if (const CharacterDocument::Joint* joint = chosen_joint(a)) {
        if (a.has_limb(a.joint) && ImGui::Button(("Add limb IK ending at " + joint->label()).c_str())) attempt(a, [&] { a.effector = a.add_limb(a.joint); });
        if (ImGui::Button(("Add look-at on " + joint->label()).c_str())) attempt(a, [&] { a.effector = a.add_look_at(a.joint); });
    } else {
        ImGui::TextDisabled("Select a limb's end joint (hand, foot) to add IK, or a head for a look-at.");
    }
    ImGui::Separator();
    const State s = a.state();
    for (const AnimationState::Effector& e : s->effectors) {
        if (ImGui::Selectable(std::format("{}  ({}, {} keys)##eff{}", e.name, e.kind, e.keys.size(), e.name).c_str(), a.effector == e.name)) a.effector = e.name;
    }
    if (const AnimationState::Effector* e = s->effector(a.effector)) draw_effector(a, *e);
}

void AnimationWorkspace::draw_effector(OpenAnimation& a, const AnimationState::Effector& e) {
    ImGui::Separator();
    const std::string& name = e.name;
    const float t = a.player.time();
    const AnimationHandle* const found = a.player.handle(name);
    const std::optional<AnimationHandle> handle = found ? std::optional(*found) : std::nullopt;  // an edit poses it anew
    float weight = handle ? handle->weight : 0;
    ImGui::TextUnformatted(std::format("{}  -  IK weight {:.2f} at t {:.3f}", name, weight, t).c_str());
    if (ImGui::Button("Match to IK")) edit(a, "match " + name + " to IK", {}, {operation("match", {{"effector", name}, {"time", t}, {"to", "ik"}})});
    tip("Key the effector where FK puts the limb now (weight 1): the pose does not move");
    ImGui::SameLine();
    if (ImGui::Button("Match to FK")) {
        edit(a, "match " + name + " to FK", {}, {operation("match", {{"effector", name}, {"time", t}, {"to", "fk"}, {"layer", a.layer_name(*a.state())}})});
    }
    tip("Key the limb's joints on the selected layer to the solved pose, then hand back to FK (weight 0)");
    const auto key = [&](const std::string& what, const char* merge_key, Object members) {
        Object all{{"effector", name}, {"time", t}};
        for (Field& m : members) all.push_back(std::move(m));
        edit(a, what + " " + name, std::format("{}:{}:{}", merge_key, name, t), {operation("effector_key", std::move(all))});
    };
    if (handle) {
        AnimationState::Vector target = handle->target;
        if (ImGui::DragFloat3("Target##eff", target.data(), 0.002f, -1000.f, 1000.f, "%.4f")) key("move", "eff", {{"weight", 1}, {"pos", xyz(target)}});
        if (ImGui::SliderFloat("Weight##eff", &weight, 0.f, 1.f, "%.2f")) key("IK weight", "effw", {{"weight", weight}, {"pos", xyz(target)}});
        tip("Reach: 0 = FK, 1 = the limb reaches the target");
        if (handle->pole) {
            AnimationState::Vector pole = *handle->pole;
            if (ImGui::DragFloat3("Pole##eff", pole.data(), 0.002f, -1000.f, 1000.f, "%.4f")) key("pole", "pole", {{"pole", xyz(pole)}});
        }
    }
    if (ImGui::Button("Delete key at playhead")) {
        edit(a, "delete IK key", {}, {operation("effector_key", {{"effector", name}, {"time", t}, {"remove", true}})});
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete effector") && edit(a, "delete effector " + name, {}, {operation("effector", {{"name", name}, {"remove", true}})})) a.effector.clear();
}

// --- The clip ---

void AnimationWorkspace::draw_clip(OpenAnimation& a) {
    const State s = a.state();
    const auto header = [&](const char* label, const char* merge_key, const char* member, Value value) {
        edit(a, label, merge_key, {operation("header", {{member, std::move(value)}})});
    };
    std::string name = s->name;
    if (ImGui::InputText("Name##clip", &name, ImGuiInputTextFlags_EnterReturnsTrue)) header("rename clip", "", "name", name);
    float fps = s->fps;
    if (ImGui::DragFloat("FPS##clip", &fps, 0.5f, 1.f, 240.f, "%.0f")) header("fps", "fps", "fps", fps);
    float duration = s->duration;
    if (ImGui::DragFloat("Duration##clip", &duration, 0.01f, 0.01f, 600.f, "%.3f s")) header("duration", "duration", "duration", duration);
    bool loop = s->loop;
    if (ImGui::Checkbox("Loop##clip", &loop)) header("loop", "", "loop", loop);
    ImGui::TextDisabled("Model: %s", s->model.empty() ? "(set on save)" : s->model.c_str());

    ImGui::Separator();
    ImGui::Text("How a game plays it");
    draw_clip_layer(a, *s);

    ImGui::Separator();
    ImGui::Text("Root motion");
    if (s->root_joint.empty()) ImGui::TextDisabled("  off");
    else ImGui::TextDisabled("  %s on %s", s->root_joint.c_str(), join(s->root_axes).c_str());
    const CharacterDocument::Joint* const joint = chosen_joint(a);
    if (joint && ImGui::Button("Extract from selected joint (x, z, yaw)")) {
        edit(a, "root motion", {}, {operation("root_motion", {{"joint", joint->id}, {"axes", Array{"x", "z", "yaw"}}})});
    }
    if (!s->root_joint.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Off##rm")) edit(a, "root motion off", {}, {operation("root_motion", Object{})});
    }

    ImGui::Separator();
    ImGui::Text("Additive clip");
    const float t = a.player.time();
    for (const std::string reference : {"none", "frame", "character"}) {
        if (ImGui::RadioButton((reference + "##addref").c_str(), s->reference == reference)) {
            Object members{{"reference", reference}};
            if (reference == "frame") members.emplace_back("time", t);
            edit(a, "additive " + reference, {}, {operation("additive", std::move(members))});
        }
        ImGui::SameLine();
    }
    ImGui::NewLine();
    tip("The pose this clip's keys are a difference from: none (absolute), a frame of this clip, or the character's reference pose");
    if (s->reference == "frame") {
        ImGui::TextDisabled("  reference frame at %.3f s", static_cast<double>(s->reference_time));
        if (ImGui::Button("Use playhead as reference")) edit(a, "additive frame", {}, {operation("additive", {{"reference", "frame"}, {"time", t}})});
    }
}

void AnimationWorkspace::draw_clip_layer(OpenAnimation& a, const AnimationState& s) {
    const auto change = [&](const char* label, const char* merge_key, const char* member, Value value) {
        edit(a, label, merge_key, {operation("clip_layer", {{member, std::move(value)}})});
    };
    if (ImGui::RadioButton("Base clip", !s.overlay)) change("clip layer", "", "type", "BASE");
    ImGui::SameLine();
    if (ImGui::RadioButton("Overlay", s.overlay)) change("clip layer", "", "type", "OVERLAY");
    tip("An overlay plays over a base clip on the masked joints (an attack over a walk)");
    if (!s.overlay) return;
    float fade_in = s.fade_in, fade_out = s.fade_out;
    if (ImGui::DragFloat("Fade in##cl", &fade_in, 0.005f, 0.f, 10.f, "%.3f s")) change("fade in", "fadeIn", "fadeIn", fade_in);
    if (ImGui::DragFloat("Fade out##cl", &fade_out, 0.005f, 0.f, 10.f, "%.3f s")) change("fade out", "fadeOut", "fadeOut", fade_out);
    int priority = s.priority;
    if (ImGui::DragInt("Priority##cl", &priority, 0.1f, -100, 100)) change("priority", "priority", "priority", priority);
    ImGui::TextWrapped("Mask: %s", s.mask.empty() ? "(all)" : join(s.mask).c_str());
    const CharacterDocument::Joint* const joint = chosen_joint(a);
    if (joint && ImGui::Button("Add selected joint to mask")) {
        Array ids(s.mask.begin(), s.mask.end());
        ids.emplace_back(joint->id);
        change("overlay mask", "", "mask", std::move(ids));
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear mask")) change("overlay mask", "", "mask", Value());
}

// --- What a game hears and reads ---

void AnimationWorkspace::draw_events(OpenAnimation& a) {
    const State s = a.state();
    const float t = a.player.time();
    const auto named = [&](const char* otherwise) { return new_event_.find_first_not_of(" \t") == std::string::npos ? otherwise : new_event_; };
    ImGui::Text("Notifies");
    for (std::size_t i = 0; i < s->notifies.size(); ++i) {
        const AnimationState::Notify& n = s->notifies[i];
        const std::string id = std::to_string(i);
        ImGui::BulletText("%s", std::format("{} @ {:.3f}{}{}", n.name, n.time, n.duration > 0 ? std::format(" (+{:.3f})", n.duration) : "",
                                            n.payload.empty() ? "" : "  " + n.payload).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(("go##n" + id).c_str())) a.player.seek(n.time);
        ImGui::SameLine();
        if (ImGui::SmallButton(("x##n" + id).c_str())) edit(a, "remove notify", {}, {operation("notify", {{"index", static_cast<int>(i)}, {"remove", true}})});
    }
    ImGui::SetNextItemWidth(points(120));
    ImGui::InputTextWithHint("##evName", "name", &new_event_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(160));
    ImGui::InputTextWithHint("##evPayload", "payload {json}", &payload_);
    const auto add_notify = [&](Object members) {
        std::string reason;
        std::optional<Value> payload;
        const bool plain = payload_.find_first_not_of(" \t") == std::string::npos;
        if (!plain && !(payload = parse_json(payload_, &reason))) {
            a.error = "payload is not JSON: " + reason;
            return;
        }
        if (payload) members.emplace_back("payload", std::move(*payload));
        edit(a, "add notify", {}, {operation("notify", std::move(members))});
    };
    if (ImGui::Button("Add notify at playhead")) add_notify({{"name", named("event")}, {"time", t}});
    ImGui::SameLine();
    // The Java editor leaves its payload out.
    if (ImGui::Button("Add range (to end)")) {
        add_notify({{"name", named("range")}, {"time", t}, {"duration", std::max(1.f / std::max(1.f, s->fps), s->duration - t)}});
    }

    ImGui::Separator();
    ImGui::Text("Sync markers");
    for (std::size_t i = 0; i < s->markers.size(); ++i) {
        const AnimationState::Marker& m = s->markers[i];
        ImGui::BulletText("%s @ %.3f", m.name.c_str(), static_cast<double>(m.time));
        ImGui::SameLine();
        if (ImGui::SmallButton(("x##m" + std::to_string(i)).c_str())) {
            edit(a, "remove marker", {}, {operation("marker", {{"index", static_cast<int>(i)}, {"remove", true}})});
        }
    }
    if (ImGui::Button("Add marker at playhead")) edit(a, "add marker", {}, {operation("marker", {{"name", named("foot")}, {"time", t}})});
    tip("Sync markers (left foot down...) let a graph keep clips of different lengths in step");

    ImGui::Separator();
    ImGui::Text("Curves");
    for (const AnimationState::Curve& c : s->curves) draw_curve(a, *s, c);
    if (ImGui::Button("New curve")) {
        // The Java editor puts the new one in place of the old.
        if (const std::string name = named("curve"); std::ranges::contains(s->curves, name, &AnimationState::Curve::name)) a.error = "There is already a curve named " + name;
        else edit(a, "new curve", {}, {operation("curve", {{"name", name}, {"keys", Array{Object{{"time", 0}, {"value", 0}}}}})});
    }
    tip("Float curves (a weapon trail, a blink) the game reads by name while the clip plays");
}

void AnimationWorkspace::draw_curve(OpenAnimation& a, const AnimationState& s, const AnimationState::Curve& c) {
    ImGui::BulletText("%s", std::format("{}  ({} keys)", c.name, c.keys.size()).c_str());
    ImGui::SameLine();
    draw_curve_key(a, c);
    ImGui::SameLine();
    if (ImGui::SmallButton(("x##c" + c.name).c_str())) edit(a, "remove curve", {}, {operation("curve", {{"name", c.name}, {"keys", Value()}})});
    if (c.keys.empty()) return;

    const ImVec2 corner = ImGui::GetCursorScreenPos(), size{std::max(points(60), ImGui::GetContentRegionAvail().x), points(36)};
    auto [low, high] = std::ranges::minmax(c.keys, {}, &AnimationState::Key::value);
    if (high.value - low.value < 1e-6f) {
        low.value -= 0.5f;
        high.value += 0.5f;
    }
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(corner, {corner.x + size.x, corner.y + size.y}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    const float duration = std::max(1e-3f, s.duration);
    ImVec2 last{};
    for (std::size_t i = 0; i < c.keys.size(); ++i) {
        const ImVec2 at{corner.x + c.keys[i].time / duration * size.x, corner.y + size.y - (c.keys[i].value - low.value) / (high.value - low.value) * size.y};
        if (i > 0) draw->AddLine(last, at, kCurveLine, 1.5f);
        draw->AddCircleFilled(at, 3, kCurvePoint);
        last = at;
    }
    const float x = corner.x + a.player.time() / duration * size.x;
    draw->AddLine({x, corner.y}, {x, corner.y + size.y}, kPlayhead);
    ImGui::Dummy({size.x, size.y + points(2)});
}

void AnimationWorkspace::draw_curve_key(OpenAnimation& a, const AnimationState::Curve& c) {
    const std::string popup = "##curveKey" + c.name;
    if (ImGui::SmallButton(("key##c" + c.name).c_str())) ImGui::OpenPopup(popup.c_str());
    if (!ImGui::BeginPopup(popup.c_str())) return;
    ImGui::SetNextItemWidth(points(100));
    ImGui::DragFloat("value", &curve_value_, 0.01f);
    if (ImGui::Button("Key at playhead")) {
        const float t = a.player.time();
        Array keys;
        bool replaced = false;
        for (const AnimationState::Key& key : c.keys) {
            const bool here = std::abs(key.time - t) < 1e-4f;
            keys.push_back(Object{{"time", here ? t : key.time}, {"value", here ? curve_value_ : key.value}});
            replaced |= here;
        }
        if (!replaced) keys.push_back(Object{{"time", t}, {"value", curve_value_}});
        edit(a, "curve key", {}, {operation("curve", {{"name", c.name}, {"keys", std::move(keys)}})});
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}  // namespace mason::editor
