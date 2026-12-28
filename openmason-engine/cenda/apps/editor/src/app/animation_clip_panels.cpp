// The clip, control-rig and event panels of the Animation workspace.
#include "app/animation_workspace.hpp"
#include "app/ui.hpp"
#include "core/files.hpp"
#include "core/value.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace mason::editor {

namespace {

// A text that counts once somebody is done with it.
bool text(const char* label, std::string& now, const char* empty = "") {
    ImGui::InputTextWithHint(label, empty, &now);
    return ImGui::IsItemDeactivatedAfterEdit();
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

}  // namespace

void AnimationWorkspace::draw_rig(OpenAnimation& a) {
    const State s = a.state();
    hint("Effectors drive limbs by IK. What they do is baked into the joints.");
    if (const CharacterDocument::Joint* joint = chosen_joint(a)) {
        const std::string label = joint->label();
        ImGui::BeginDisabled(!a.has_limb(a.joint));
        if (ImGui::Button("Add IK###add-ik")) attempt(a, [&] { a.effector = a.add_limb(a.joint); });
        ImGui::EndDisabled();
        help(std::format("For the limb of three joints that ends at {}", label));
        ImGui::SameLine();
        if (ImGui::Button("Add Look-At###add-look-at")) attempt(a, [&] { a.effector = a.add_look_at(a.joint); });
        help(std::format("Turns {} toward a target", label));
    } else {
        hint("Choose the end of a limb, a hand or a foot, to add IK; or a head for a look-at.");
    }

    for (const AnimationState::Effector& e : s->effectors) {
        const std::string label = std::format("{}  ({}, {} key{})###effector-{}", e.name, e.kind == "twoBone" ? "IK" : "look-at", e.keys.size(),
                                              e.keys.size() == 1 ? "" : "s", e.name);
        if (ImGui::Selectable(label.c_str(), a.effector == e.name)) a.effector = e.name;
    }
    if (const AnimationState::Effector* e = s->effector(a.effector)) draw_effector(a, *e);
}

void AnimationWorkspace::draw_effector(OpenAnimation& a, const AnimationState::Effector& e) {
    section(e.name.c_str());
    const State s = a.state();
    const float t = a.player.time();
    const AnimationHandle* h = a.player.handle(e.name);
    const std::string layer = a.layer_name(*s);
    if (h) {
        const AnimationHandle handle = *h;
        if (ImGui::Button("Match to IK")) {
            edit(a, "Match to IK", {}, {operation("match", {{"effector", e.name}, {"time", t}, {"to", "ik"}})});
        }
        help("Keys the target where the joints put the limb now. The pose stays");
        ImGui::SameLine();
        if (ImGui::Button("Match to FK")) {
            edit(a, "Match to FK", {},
                 {operation("match", {{"effector", e.name}, {"time", t}, {"to", "fk"}, {"layer", layer}})});
        }
        help("Keys the limb's joints on the chosen layer as they are now, and hands back to them");

        AnimationState::Vector target = handle.target;
        if (ImGui::DragFloat3("Target", target.data(), 0.002f, 0.f, 0.f, "%.4f")) {
            edit(a, "Move " + e.name, std::format("target:{}:{}", e.name, t),
                 {operation("effector_key",
                            {{"effector", e.name}, {"time", t}, {"weight", 1.0}, {"pos", xyz(target)}})});
        }
        float weight = handle.weight;
        if (ImGui::SliderFloat("Weight", &weight, 0.f, 1.f, "%.2f")) {
            edit(a, "Weight " + e.name, std::format("reach:{}:{}", e.name, t),
                 {operation("effector_key",
                            {{"effector", e.name}, {"time", t}, {"weight", weight}, {"pos", xyz(target)}})});
        }
        help("0: the joints alone. 1: the limb reaches the target");
        if (handle.pole) {
            AnimationState::Vector pole = *handle.pole;
            if (ImGui::DragFloat3("Pole", pole.data(), 0.002f, 0.f, 0.f, "%.4f")) {
                edit(a, "Pole " + e.name, std::format("pole:{}:{}", e.name, t),
                     {operation("effector_key", {{"effector", e.name}, {"time", t}, {"pole", xyz(pole)}})});
            }
            help("Where its middle bends to");
        }
    }

    if (ImGui::Button("Delete Key")) {
        edit(a, "Delete Key", {}, {operation("effector_key", {{"effector", e.name}, {"time", t}, {"remove", true}})});
    }
    help("Its key at the playhead");
    ImGui::SameLine();
    if (ImGui::Button("Delete Effector")) {
        if (edit(a, "Delete " + e.name, {}, {operation("effector", {{"name", e.name}, {"remove", true}})})) a.effector.clear();
    }
}

void AnimationWorkspace::draw_clip(OpenAnimation& a) {
    const State s = a.state();
    std::string name = s->name;
    if (text("Name", name)) edit(a, "Rename", {}, {operation("header", {{"name", name}})});

    float fps = s->fps;
    if (ImGui::DragFloat("FPS", &fps, 0.5f, 1.f, 240.f, "%.0f", ImGuiSliderFlags_AlwaysClamp)) {
        edit(a, "FPS", "fps", {operation("header", {{"fps", fps}})});
    }
    float duration = s->duration;
    if (ImGui::DragFloat("Duration", &duration, 0.01f, 0.01f, 600.f, "%.3f s", ImGuiSliderFlags_AlwaysClamp)) {
        edit(a, "Duration", "duration", {operation("header", {{"duration", duration}})});
    }
    bool loop = s->loop;
    if (ImGui::Checkbox("Loop", &loop)) edit(a, "Loop", {}, {operation("header", {{"loop", loop}})});

    const std::string file = to_utf8(a.model_path().filename());
    ImGui::TextDisabled("On %s", file.c_str());
    help(to_utf8(a.model_path()));

    section("In a Game");
    const bool overlay = s->overlay;
    if (ImGui::RadioButton("Base Clip", !overlay) && overlay) {
        edit(a, "Clip Layer", {}, {operation("clip_layer", {{"type", "BASE"}})});
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Overlay", overlay) && !overlay) {
        edit(a, "Clip Layer", {}, {operation("clip_layer", {{"type", "OVERLAY"}})});
    }
    help("An overlay plays over a base clip on the joints of its mask, as an attack over a walk");
    if (overlay) {
        float fade_in = s->fade_in;
        if (ImGui::DragFloat("Fade In", &fade_in, 0.005f, 0.f, 10.f, "%.3f s")) {
            edit(a, "Fade In", "fadeIn", {operation("clip_layer", {{"fadeIn", fade_in}})});
        }
        float fade_out = s->fade_out;
        if (ImGui::DragFloat("Fade Out", &fade_out, 0.005f, 0.f, 10.f, "%.3f s")) {
            edit(a, "Fade Out", "fadeOut", {operation("clip_layer", {{"fadeOut", fade_out}})});
        }
        int priority = s->priority;
        if (ImGui::DragInt("Priority", &priority, 0.1f, -100, 100)) {
            edit(a, "Priority", "priority", {operation("clip_layer", {{"priority", priority}})});
        }
        std::string mask = "Mask: ";
        if (s->mask.empty()) {
            mask += "all joints";
        } else {
            std::vector<std::string> labels;
            labels.reserve(s->mask.size());
            for (const std::string& id : s->mask) labels.push_back(a.model().label(id));
            mask += join(labels);
        }
        hint(mask);

        ImGui::BeginDisabled(!chosen_joint(a));
        if (ImGui::Button("Add Chosen Joint")) {
            if (const CharacterDocument::Joint* joint = chosen_joint(a)) {
                Array ids;
                ids.reserve(s->mask.size() + 1);
                for (const std::string& id : s->mask) ids.push_back(id);
                ids.push_back(joint->id);
                edit(a, "Mask", {}, {operation("clip_layer", {{"mask", std::move(ids)}})});
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(s->mask.empty());
        if (ImGui::Button("Clear Mask")) edit(a, "Mask", {}, {operation("clip_layer", {{"mask", Value()}})});
        ImGui::EndDisabled();
    }

    section("Root Motion");
    if (s->root_joint.empty()) {
        hint("Off");
    } else {
        hint(std::format("{} on {}", a.model().label(s->root_joint), join(s->root_axes)));
    }
    ImGui::BeginDisabled(!chosen_joint(a));
    if (ImGui::Button("Take from Chosen Joint")) {
        if (const CharacterDocument::Joint* joint = chosen_joint(a)) {
            edit(a, "Root Motion", {},
                 {operation("root_motion", {{"joint", joint->id}, {"axes", Array{"x", "z", "yaw"}}})});
        }
    }
    ImGui::EndDisabled();
    help("Its way over the ground and its turn move the character");
    if (!s->root_joint.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Off###no-root-motion")) edit(a, "No Root Motion", {}, {operation("root_motion", Object{})});
    }

    section("Additive");
    constexpr const char* references[] = {"none", "frame", "character"};
    constexpr const char* labels[] = {"None", "Frame", "Character"};
    for (std::size_t i = 0; i < 3; ++i) {
        if (i != 0) ImGui::SameLine();
        const bool selected = s->reference == references[i];
        if (ImGui::RadioButton(labels[i], selected) && !selected) {
            Object members{{"reference", references[i]}};
            if (i == 1) members.push_back({"time", a.player.time()});
            edit(a, "Additive", {}, {operation("additive", std::move(members))});
        }
    }
    help("What its keys are a difference from: nothing, a frame of its own, or the character's reference pose");
    if (s->reference == "clip") hint("Against another clip");
    if (s->reference == "frame") {
        hint(std::format("The frame at {:.3f} s", s->reference_time));
        const float t = a.player.time();
        if (ImGui::Button("Use Playhead")) {
            edit(a, "Additive", {}, {operation("additive", {{"reference", "frame"}, {"time", t}})});
        }
    }
}

void AnimationWorkspace::draw_events(OpenAnimation& a) {
    const State s = a.state();
    const float t = a.player.time();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::InputTextWithHint("##event", "Name", &new_event_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##payload", "Payload, as JSON", &payload_);

    section("Notifies");
    for (std::size_t i = 0; i < s->notifies.size(); ++i) {
        const AnimationState::Notify& n = s->notifies[i];
        ImGui::PushID("notify");
        ImGui::PushID(static_cast<int>(i));
        std::string label = std::format("{} {:.3f}", n.name, n.time);
        if (n.duration > 0) label += std::format(" for {:.3f}", n.duration);
        label += "###go";
        const float width = std::max(0.f, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2);
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None, {width, 0.f})) a.player.seek(n.time);
        if (!n.payload.empty()) help(n.payload);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            edit(a, "Remove " + n.name, {},
                 {operation("notify", {{"index", static_cast<int>(i)}, {"remove", true}})});
        }
        ImGui::PopID();
        ImGui::PopID();
    }

    const auto add_notify = [&](bool range) {
        const std::string name = new_event_.empty() ? (range ? "range" : "event") : new_event_;
        Object members{{"name", name}, {"time", t}};
        if (range) members.push_back({"duration", std::max(1.f / s->fps, s->duration - t)});
        if (!payload_.empty()) {
            std::string reason;
            std::optional<Value> payload = parse_json(payload_, &reason);
            if (!payload) {
                a.error = "The payload is no JSON: " + reason;
                return;
            }
            members.push_back({"payload", std::move(*payload)});
        }
        edit(a, "Add " + name, {}, {operation("notify", std::move(members))});
    };
    if (ImGui::Button("Add Notify")) add_notify(false);
    help("At the playhead");
    ImGui::SameLine();
    if (ImGui::Button("Add Range")) add_notify(true);
    help("From the playhead to the end");

    section("Sync Markers");
    for (std::size_t i = 0; i < s->markers.size(); ++i) {
        const AnimationState::Marker& m = s->markers[i];
        ImGui::PushID("marker");
        ImGui::PushID(static_cast<int>(i));
        const std::string label = std::format("{} {:.3f}###go", m.name, m.time);
        const float width = std::max(0.f, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2);
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None, {width, 0.f})) a.player.seek(m.time);
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            edit(a, "Remove " + m.name, {},
                 {operation("marker", {{"index", static_cast<int>(i)}, {"remove", true}})});
        }
        ImGui::PopID();
        ImGui::PopID();
    }
    if (ImGui::Button("Add Marker")) {
        const std::string name = new_event_.empty() ? "foot" : new_event_;
        edit(a, "Add " + name, {}, {operation("marker", {{"name", name}, {"time", t}})});
    }
    help("Marks as when a foot is down keep clips of other lengths in step in a graph");

    section("Curves");
    for (const AnimationState::Curve& c : s->curves) draw_curve(a, *s, c);
    if (ImGui::Button("Add Curve")) {
        const std::string name = new_event_.empty() ? "curve" : new_event_;
        const bool exists = std::any_of(s->curves.begin(), s->curves.end(),
                                        [&](const AnimationState::Curve& c) { return c.name == name; });
        if (exists) {
            a.error = "There is a curve " + name;
        } else {
            Array keys{Object{{"time", 0.0}, {"value", 0.0}}};
            edit(a, "Add " + name, {}, {operation("curve", {{"name", name}, {"keys", std::move(keys)}})});
        }
    }
    help("A number over time that a game reads by its name while the clip plays");
}

void AnimationWorkspace::draw_curve(OpenAnimation& a, const AnimationState& s, const AnimationState::Curve& c) {
    ImGui::PushID(c.name.c_str());
    const float t = a.player.time();
    const std::string title = std::format("{}  ({} key{})", c.name, c.keys.size(), c.keys.size() == 1 ? "" : "s");
    ImGui::TextUnformatted(title.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Key")) {
        curve_value_ = value_at(c.keys, t);
        ImGui::OpenPopup("##key");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("x")) {
        edit(a, "Remove " + c.name, {}, {operation("curve", {{"name", c.name}, {"keys", Value()}})});
    }

    if (ImGui::BeginPopup("##key")) {
        ImGui::DragFloat("Value", &curve_value_, 0.01f);
        if (ImGui::Button("Set")) {
            std::vector<AnimationState::Key> keys;
            keys.reserve(c.keys.size() + 1);
            bool replaced = false;
            for (const AnimationState::Key& key : c.keys) {
                if (!replaced && std::abs(key.time - t) < 1e-4f) {
                    keys.push_back({t, curve_value_});
                    replaced = true;
                } else {
                    keys.push_back(key);
                }
            }
            if (!replaced) {
                const auto at = std::lower_bound(keys.begin(), keys.end(), t, [](const AnimationState::Key& key, float time) {
                    return key.time < time;
                });
                keys.insert(at, {t, curve_value_});
            }
            Array values;
            values.reserve(keys.size());
            for (const AnimationState::Key& key : keys) values.push_back(Object{{"time", key.time}, {"value", key.value}});
            edit(a, "Key " + c.name, {}, {operation("curve", {{"name", c.name}, {"keys", std::move(values)}})});
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    const ImVec2 size{std::max(1.f, ImGui::GetContentRegionAvail().x), ImGui::GetFontSize() * 2.2f};
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(corner, {corner.x + size.x, corner.y + size.y}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    const float duration = std::max(1e-3f, s.duration);
    if (!c.keys.empty()) {
        float low = c.keys.front().value, high = low;
        for (const AnimationState::Key& key : c.keys) {
            low = std::min(low, key.value);
            high = std::max(high, key.value);
        }
        if (high - low < 1e-6f) {
            low -= 0.5f;
            high += 0.5f;
        }
        ImVec2 previous{};
        bool have_previous = false;
        for (const AnimationState::Key& key : c.keys) {
            const ImVec2 point{corner.x + key.time / duration * size.x,
                               corner.y + size.y - (key.value - low) / (high - low) * size.y};
            if (have_previous) draw->AddLine(previous, point, ImGui::GetColorU32(ImGuiCol_PlotLines), 1.5f);
            draw->AddCircleFilled(point, 3.f, ImGui::GetColorU32(ImGuiCol_Text));
            previous = point;
            have_previous = true;
        }
    }
    const float playhead = corner.x + t / duration * size.x;
    draw->AddLine({playhead, corner.y}, {playhead, corner.y + size.y}, ImGui::GetColorU32(tone(Tone::error)), 2.f);
    ImGui::Dummy(size);
    ImGui::PopID();
}

}  // namespace mason::editor
