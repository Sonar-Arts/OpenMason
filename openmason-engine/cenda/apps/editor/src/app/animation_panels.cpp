// The joints, key inspector and layers of the Animation workspace.
#include "app/animation_workspace.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <format>
#include <set>

namespace mason::editor {

namespace {

// As the Java editor's: on the last item, at once.
void tip(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

// The last key at or before the playhead, or the first key before all of them.
float shape_value(const AnimationState::Curve& shape, float time) {
    float value = 0.f;
    bool any = false;
    for (const AnimationState::Key& key : shape.keys) {
        if (!any || key.time <= time) value = key.value;
        any = true;
    }
    return value;
}

Object mask_entry(const AnimationState::Masked& entry) {
    Object out;
    if (entry.role.empty()) out.emplace_back("joint", entry.joint);
    else out.emplace_back("role", entry.role);
    out.emplace_back("weight", entry.weight);
    out.emplace_back("branch", entry.branch);
    return out;
}

std::string where(const std::string& layer, float time) { return std::format("layer {}  -  t {:.3f}", layer, time); }

Array three(const float* v) { return {v[0], v[1], v[2]}; }

}  // namespace

void AnimationWorkspace::draw_joints(OpenAnimation& a) {
    const State s = a.state();
    a.layer_name(*s);
    std::set<int> animated;
    for (const AnimationState::Track& track : s->layers.at(static_cast<std::size_t>(a.layer)).tracks) animated.insert(track.joint);

    const auto& joints = a.model().joints();
    std::vector<int> depth(joints.size());
    for (std::size_t j = 0; j < joints.size(); ++j) {
        const auto& joint = joints[j];
        const int index = static_cast<int>(j), parent = joint.parent;
        depth[j] = parent >= 0 && parent < index ? depth[static_cast<std::size_t>(parent)] + 1 : 0;
        const std::string label = std::string(static_cast<std::size_t>(std::min(depth[j], 12)) * 2, ' ') + (joint.bone ? "[b] " : "[p] ") + joint.label() +
                                  (animated.contains(index) ? "  *" : "") + "##j" + std::to_string(j);
        if (ImGui::Selectable(label.c_str(), a.joint == index)) a.choose_joint(index);
    }
}

void AnimationWorkspace::draw_inspector(OpenAnimation& a) {
    const State s = a.state();
    draw_joint(a, *s);
    draw_shapes(a, *a.state());
}

void AnimationWorkspace::draw_joint(OpenAnimation& a, const AnimationState& s) {
    const auto& joints = a.model().joints();
    if (a.joint < 0 || a.joint >= static_cast<int>(joints.size())) {
        ImGui::TextWrapped("Pick a joint in the viewport or the Joints list.");
        return;
    }
    const auto& joint = joints[static_cast<std::size_t>(a.joint)];
    const std::string layer = a.layer_name(s);
    const float time = a.player.time();
    ImGui::Text("%s %s", joint.bone ? "Bone" : "Part", joint.label().c_str());
    ImGui::TextDisabled("%s", where(layer, time).c_str());

    auto v = a.layer_value(a.layer, a.joint, time);
    float *const pos = v.data(), *const rot = pos + 3, *const scale = pos + 6;
    const std::string label = "key " + joint.label(), drag = std::format("key:{}:{}:{}", a.layer, a.joint, time);
    const auto key = [&](const std::string& what, const std::string& merge_key, Object members) {
        Object all{{"layer", layer}, {"joint", joint.id}, {"time", time}};
        for (Field& m : members) all.push_back(std::move(m));
        edit(a, what, merge_key, {operation("key", std::move(all))});
    };
    if (ImGui::DragFloat3("Position##ak", pos, 0.002f, -1000.f, 1000.f, "%.4f")) key(label, drag, {{"pos", three(pos)}});
    if (ImGui::DragFloat3("Rotation##ak", rot, 0.25f, -720.f, 720.f, "%.2f")) key(label, drag, {{"rot", three(rot)}});
    if (ImGui::DragFloat3("Scale##ak", scale, 0.002f, 0.f, 100.f, "%.4f")) key(label, drag, {{"scale", three(scale)}});
    tip("Dragging keys the joint at the playhead on the selected layer (one undo step per drag)");

    ImGui::SetNextItemWidth(points(140));
    ImGui::Combo("##easing", &a.easing, kEasings, IM_ARRAYSIZE(kEasings));
    ImGui::SameLine();
    if (ImGui::Button("Key")) key(label, {}, {{"easing", kEasings[a.easing]}, {"pos", three(pos)}, {"rot", three(rot)}, {"scale", three(scale)}});
    ImGui::SameLine();
    if (ImGui::Button("Delete key")) edit(a, "delete key", {}, {operation("remove_keys", {{"layer", layer}, {"joint", joint.id}, {"times", Array{time}}})});
    ImGui::SameLine();
    if (ImGui::Button("Reset to rest")) {
        std::vector<float> all(joints.size() * 9);
        if (cr_rig_local_pose(a.model().rig(), nullptr, 0.f, nullptr, 0, all.data()) == CR_OK) {
            const float* const rest = all.data() + static_cast<std::size_t>(a.joint) * 9;
            key("rest key", {}, {{"pos", three(rest)}, {"rot", three(rest + 3)}, {"scale", three(rest + 6)}});
        } else {
            a.error = cr_last_error();
        }
    }
}

void AnimationWorkspace::draw_shapes(OpenAnimation& a, const AnimationState& s) {
    const std::string layer_name = a.layer_name(s);
    const auto& layer = s.layers.at(static_cast<std::size_t>(a.layer));
    const auto& model_shapes = a.player.shapes();
    if (model_shapes.empty() && layer.shapes.empty()) return;
    const float time = a.player.time();
    const auto weights = a.player.weights();
    ImGui::Separator();
    ImGui::Text("Shape keys");
    ImGui::TextDisabled("%s", where(layer_name, time).c_str());

    const auto row = [&](const std::string& name, float value, float low, float high, bool keyed) {
        ImGui::SetNextItemWidth(std::max(points(80), ImGui::GetContentRegionAvail().x - points(110)));
        if (ImGui::SliderFloat((name + (keyed ? " *" : "") + "##morph_" + name).c_str(), &value, low, high, "%.3f")) {
            edit(a, "key shape " + name, std::format("morph:{}:{}:{}", a.layer, name, time),
                 {operation("morph_key", {{"layer", layer_name}, {"morph", name}, {"time", time}, {"value", value}})});
        }
        tip("The baked weight at the playhead; dragging keys it on the selected layer (* = this layer keys it)");
        ImGui::SameLine();
        if (ImGui::SmallButton(("x##morph_del_" + name).c_str())) {
            edit(a, "delete shape key key", {}, {operation("morph_key", {{"layer", layer_name}, {"morph", name}, {"time", time}, {"remove", true}})});
        }
        tip("Delete this shape key's key at the playhead (selected layer)");
    };
    const auto keyed = [&](const std::string& name) { return std::ranges::contains(layer.shapes, name, &AnimationState::Curve::name); };
    for (std::size_t i = 0; i < model_shapes.size(); ++i) row(model_shapes[i].name, weights[i], model_shapes[i].low, model_shapes[i].high, keyed(model_shapes[i].name));
    for (const AnimationState::Curve& shape : layer.shapes) {
        if (!std::ranges::contains(model_shapes, shape.name, &AnimationPlayer::Shape::name)) row(shape.name, shape_value(shape, time), 0.f, 1.f, true);
    }
    if (model_shapes.empty()) ImGui::TextDisabled("The model has no shape keys: tracks are kept by name");
}

void AnimationWorkspace::draw_layers(OpenAnimation& a) {
    const State s = a.state();
    a.layer_name(*s);
    if (ImGui::BeginTable("##animLayers", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Layer");
        ImGui::TableSetupColumn("M", ImGuiTableColumnFlags_WidthFixed, points(22));
        ImGui::TableSetupColumn("S", ImGuiTableColumnFlags_WidthFixed, points(22));
        ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthFixed, points(90));
        ImGui::TableHeadersRow();
        for (int i = static_cast<int>(s->layers.size()) - 1; i >= 0; --i) {
            const auto& layer = s->layers[static_cast<std::size_t>(i)];
            const std::string& name = layer.name;
            const std::string id = std::to_string(i);
            const auto change = [&](const char* what, const std::string& merge_key, const char* member, Value value) {
                edit(a, std::string(what) + " " + name, merge_key, {operation("layer", {{"name", name}, {member, std::move(value)}})});
            };
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable((name + (i == 0 ? "  (base)" : layer.additive ? "  (additive)" : "  (override)") + "##L" + id).c_str(), a.layer == i)) {
                a.layer = i;
                a.keys.clear();
            }
            ImGui::TableNextColumn();
            bool on = layer.mute;
            if (ImGui::Checkbox(("##mute" + id).c_str(), &on)) change("mute", {}, "mute", on);
            tip("Mute");
            ImGui::TableNextColumn();
            on = layer.solo;
            if (i > 0 && ImGui::Checkbox(("##solo" + id).c_str(), &on)) change("solo", {}, "solo", on);
            if (i > 0) tip("Solo");
            ImGui::TableNextColumn();
            if (i == 0) continue;
            float weight = layer.weight;
            ImGui::SetNextItemWidth(points(86));
            if (ImGui::SliderFloat(("##w" + id).c_str(), &weight, 0.f, 1.f, "%.2f")) change("weight", "weight:" + name, "weight", weight);
        }
        ImGui::EndTable();
    }

    ImGui::SetNextItemWidth(points(150));
    ImGui::InputTextWithHint("##newLayer", "new layer name", &new_layer_);
    const auto add = [&](bool additive) {
        attempt(a, [&] {
            const auto first = new_layer_.find_first_not_of(" \t");
            a.add_layer(first == std::string::npos ? "" : new_layer_.substr(first, new_layer_.find_last_not_of(" \t") - first + 1), additive);
            a.layer = static_cast<int>(a.state()->layers.size()) - 1;
            new_layer_.clear();
        });
    };
    ImGui::SameLine();
    if (ImGui::Button("Add Override")) add(false);
    ImGui::SameLine();
    if (ImGui::Button("Add Additive")) add(true);
    draw_layer(a, *a.state());
}

void AnimationWorkspace::draw_layer(OpenAnimation& a, const AnimationState& s) {
    const std::string name = a.layer_name(s);
    if (a.layer <= 0) {
        ImGui::TextDisabled("The base layer holds the clip's own keys.");
        return;
    }
    const auto& layer = s.layers.at(static_cast<std::size_t>(a.layer));
    const auto change = [&](const std::string& label, const char* member, Value value) {
        return edit(a, label, {}, {operation("layer", {{"name", name}, {member, std::move(value)}})});
    };
    ImGui::Separator();
    ImGui::Text("Layer %s", name.c_str());
    if (ImGui::RadioButton("Override", !layer.additive)) change("mode", "mode", "override");
    ImGui::SameLine();
    if (ImGui::RadioButton("Additive", layer.additive)) change("mode", "mode", "additive");
    if (!layer.additive) {
        bool on = layer.passthrough;
        if (ImGui::Checkbox("Passthrough", &on)) change("passthrough", "passthrough", on);
        tip("Joints this layer does not key show the layers below (off: the rest pose)");
    } else {
        bool on = layer.mesh_space;
        if (ImGui::Checkbox("Mesh space", &on)) change("mesh space", "meshSpace", on);
        tip("Add the rotation delta in model space (an aim offset) instead of each joint's local space");
    }
    // In the Java editor it springs back to the layer's weight, and nothing else can be keyed.
    if (const double now = a.player.time(); key_weight_.layer != name || key_weight_.time != now) key_weight_ = {name, now, layer.weight};
    ImGui::SetNextItemWidth(points(120));
    ImGui::SliderFloat("##wkv", &key_weight_.value, 0.f, 1.f, "%.2f");
    ImGui::SameLine();
    if (ImGui::Button("Key weight")) {
        edit(a, "weight key", {}, {operation("layer_weight", {{"layer", name}, {"time", a.player.time()}, {"value", key_weight_.value}})});
    }
    tip("Keys this weight at the playhead (it multiplies the layer weight)");

    ImGui::Text("Mask");
    if (layer.mask.empty()) ImGui::TextDisabled("  whole body");
    Array mask;
    for (const auto& entry : layer.mask) mask.emplace_back(mask_entry(entry));
    for (std::size_t i = 0; i < layer.mask.size(); ++i) {
        const auto& entry = layer.mask[i];
        ImGui::BulletText("%s", std::format("{}  {:.2f}{}", entry.target(), entry.weight, entry.branch ? " (branch)" : "").c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(("x##mask" + std::to_string(i)).c_str())) {
            Array rest = mask;
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
            change("mask", "mask", std::move(rest));
        }
    }
    const auto& joints = a.model().joints();
    if (a.joint >= 0 && a.joint < static_cast<int>(joints.size()) && ImGui::Button("Add selected joint (branch)")) {
        mask.emplace_back(Object{{"joint", joints[static_cast<std::size_t>(a.joint)].id}, {"weight", 1.f}, {"branch", true}});
        change("mask", "mask", std::move(mask));
    }
    ImGui::Separator();
    if (ImGui::Button("Move up") && a.layer < static_cast<int>(s.layers.size()) - 1 && change("reorder", "index", a.layer + 1)) a.layer++;
    ImGui::SameLine();
    if (ImGui::Button("Move down") && a.layer > 1 && change("reorder", "index", a.layer - 1)) a.layer--;
    ImGui::SameLine();
    if (ImGui::Button("Delete layer") && change("delete layer " + name, "remove", true)) a.layer = 0;
}

}  // namespace mason::editor
