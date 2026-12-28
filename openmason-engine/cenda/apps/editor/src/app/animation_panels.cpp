// The joints, key inspector and layers of the Animation workspace.
#include "app/animation_workspace.hpp"

#include "app/ui.hpp"
#include "core/files.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <format>
#include <functional>
#include <set>

namespace mason::editor {

namespace {

constexpr const char* kEasingLabels[] = {"Linear", "Ease In", "Ease Out", "Ease In Out", "Step"};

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

}  // namespace

void AnimationWorkspace::draw_joints(OpenAnimation& a) {
    const State s = a.state();
    a.layer_name(*s);
    const auto& joints = a.model().joints();
    const auto& layer = s->layers.at(static_cast<std::size_t>(a.layer));
    std::set<int> animated;
    for (const AnimationState::Track& track : layer.tracks) animated.insert(track.joint);

    std::vector<std::vector<int>> below(joints.size());
    std::vector<int> tops;
    for (std::size_t j = 0; j < joints.size(); ++j) {
        const int parent = joints[j].parent;
        if (parent < 0 || parent >= static_cast<int>(joints.size())) tops.push_back(static_cast<int>(j));
        else below[static_cast<std::size_t>(parent)].push_back(static_cast<int>(j));
    }

    const auto row = [&](int j, ImGuiTreeNodeFlags flags) {
        const auto& joint = joints[static_cast<std::size_t>(j)];
        if (j == a.joint) flags |= ImGuiTreeNodeFlags_Selected;
        std::string label = joint.label();
        if (!joint.bone) label += "  (part)";
        if (animated.contains(j)) label += "  *";
        const bool open = ImGui::TreeNodeEx(joint.id.c_str(), flags | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", label.c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) a.choose_joint(j);
        return open;
    };
    const std::function<void(const std::vector<int>&)> tree = [&](const std::vector<int>& from) {
        for (const int j : from) {
            const auto& children = below[static_cast<std::size_t>(j)];
            const ImGuiTreeNodeFlags leaf = children.empty() ? ImGuiTreeNodeFlags_Leaf : 0;
            if (!row(j, leaf | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen)) continue;
            tree(children);
            ImGui::TreePop();
        }
    };
    tree(tops);
}

void AnimationWorkspace::draw_inspector(OpenAnimation& a) {
    const State s = a.state();
    draw_joint(a, *s);
    draw_shapes(a, *s);
}

void AnimationWorkspace::draw_joint(OpenAnimation& a, const AnimationState& s) {
    const auto& joints = a.model().joints();
    if (a.joint < 0 || a.joint >= static_cast<int>(joints.size())) {
        hint("Choose a joint in the view or in Joints.");
        return;
    }
    const auto& joint = joints[static_cast<std::size_t>(a.joint)];
    const std::string layer = a.layer_name(s);
    const float time = a.player.time();
    ImGui::Text("%s %s", joint.bone ? "Bone" : "Part", joint.label().c_str());
    ImGui::TextDisabled("Layer %s, %.3f s", layer.c_str(), static_cast<double>(time));

    const auto v = a.layer_value(a.layer, a.joint, time);
    AnimationState::Vector pos{v[0], v[1], v[2]}, rot{v[3], v[4], v[5]}, scale{v[6], v[7], v[8]};
    const auto key_member = [&](const char* member, const AnimationState::Vector& value) {
        Object fields{{"layer", layer}, {"joint", joint.id}, {"time", time}};
        fields.emplace_back(member, Array{value[0], value[1], value[2]});
        edit(a, "Key " + joint.label(), std::format("key:{}:{}:{}", a.layer, a.joint, time), {operation("key", std::move(fields))});
    };
    if (ImGui::DragFloat3("Position", pos.data(), 0.002f, -1000.f, 1000.f, "%.4f")) key_member("pos", pos);
    help("Keys the joint on the chosen layer");
    if (ImGui::DragFloat3("Rotation", rot.data(), 0.25f, -720.f, 720.f, "%.2f")) key_member("rot", rot);
    help("Keys the joint on the chosen layer");
    if (ImGui::DragFloat3("Scale", scale.data(), 0.002f, 0.f, 100.f, "%.4f")) key_member("scale", scale);
    help("Keys the joint on the chosen layer");

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.f);
    ImGui::Combo("Easing", &a.easing, kEasingLabels, IM_ARRAYSIZE(kEasingLabels));
    ImGui::SameLine();
    if (ImGui::Button("Key")) {
        edit(a, "Key " + joint.label(), {},
             {operation("key", {{"layer", layer}, {"joint", joint.id}, {"time", time}, {"easing", kEasings[a.easing]},
                                {"pos", Array{pos[0], pos[1], pos[2]}}, {"rot", Array{rot[0], rot[1], rot[2]}},
                                {"scale", Array{scale[0], scale[1], scale[2]}}})});
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete Key")) {
        edit(a, "Delete Key", {},
             {operation("remove_keys", {{"layer", layer}, {"joint", joint.id}, {"times", Array{time}}})});
    }
    ImGui::SameLine();
    if (ImGui::Button("Rest")) {
        std::vector<float> all(joints.size() * 9);
        if (cr_rig_local_pose(a.model().rig(), nullptr, 0.f, nullptr, 0, all.data()) == CR_OK) {
            const float* rest = all.data() + static_cast<std::size_t>(a.joint) * 9;
            edit(a, "Rest " + joint.label(), {},
                 {operation("key", {{"layer", layer}, {"joint", joint.id}, {"time", time},
                                    {"pos", Array{rest[0], rest[1], rest[2]}}, {"rot", Array{rest[3], rest[4], rest[5]}},
                                    {"scale", Array{rest[6], rest[7], rest[8]}}})});
        } else {
            a.error = cr_last_error();
        }
    }
    help("Keys it as it is at rest");
}

void AnimationWorkspace::draw_shapes(OpenAnimation& a, const AnimationState& s) {
    a.layer_name(s);
    const auto& layer = s.layers.at(static_cast<std::size_t>(a.layer));
    const auto& model_shapes = a.player.shapes();
    if (model_shapes.empty() && layer.shapes.empty()) return;

    std::set<std::string> model_names, layer_names;
    for (const auto& shape : model_shapes) model_names.insert(lower(shape.name));
    for (const auto& shape : layer.shapes) layer_names.insert(lower(shape.name));
    const float time = a.player.time();
    const auto weights = a.player.weights();
    section("Shape Keys");

    const auto row = [&](const std::string& name, float value, float low, float high, bool keyed) {
        ImGui::PushID(name.c_str());
        const float em = ImGui::GetFontSize();
        ImGui::SetNextItemWidth(std::max(em * 5.f, ImGui::GetContentRegionAvail().x - em * 9.f));
        const std::string label = name + (keyed ? " *" : "") + "###value";
        if (ImGui::SliderFloat(label.c_str(), &value, low, high, "%.3f")) {
            edit(a, "Key " + name, std::format("shape:{}:{}:{}", a.layer, name, time),
                 {operation("morph_key", {{"layer", layer.name}, {"morph", name}, {"time", time}, {"value", value}})});
        }
        help("Its weight as it is baked. A drag keys it on the chosen layer");
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            edit(a, "Delete Key", {},
                 {operation("morph_key", {{"layer", layer.name}, {"morph", name}, {"time", time}, {"remove", true}})});
        }
        help("Deletes its key at the playhead");
        ImGui::PopID();
    };

    for (std::size_t i = 0; i < model_shapes.size(); ++i) {
        const auto& shape = model_shapes[i];
        row(shape.name, weights[i], shape.low, shape.high, layer_names.contains(lower(shape.name)));
    }
    for (const auto& shape : layer.shapes) {
        if (!model_names.contains(lower(shape.name))) row(shape.name, shape_value(shape, time), 0.f, 1.f, true);
    }
    if (model_shapes.empty()) hint("The model has no shape keys. The tracks stay as they are.");
}

void AnimationWorkspace::draw_layers(OpenAnimation& a) {
    const State s = a.state();
    a.layer_name(*s);
    const float em = ImGui::GetFontSize();
    if (ImGui::BeginTable("##layers", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Layer");
        ImGui::TableSetupColumn("M", ImGuiTableColumnFlags_WidthFixed, em * 1.6f);
        ImGui::TableSetupColumn("S", ImGuiTableColumnFlags_WidthFixed, em * 1.6f);
        ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthFixed, em * 6.f);
        ImGui::TableHeadersRow();
        for (int i = static_cast<int>(s->layers.size()) - 1; i >= 0; --i) {
            const auto& layer = s->layers[static_cast<std::size_t>(i)];
            const std::string& name = layer.name;
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable((name + "###layer").c_str(), a.layer == i)) {
                a.layer = i;
                a.keys.clear();
            }
            help(name + (i == 0 ? ": the clip's own keys" : layer.additive ? ": additive" : ": override"));

            ImGui::TableNextColumn();
            const bool mute = layer.mute;
            bool checked = mute;
            if (ImGui::Checkbox("##mute", &checked)) {
                edit(a, mute ? "Unmute " + name : "Mute " + name, {},
                     {operation("layer", {{"name", name}, {"mute", !mute}})});
            }
            help("Mute");

            ImGui::TableNextColumn();
            const bool solo = layer.solo;
            checked = solo;
            if (i > 0 && ImGui::Checkbox("##solo", &checked)) {
                edit(a, "Solo " + name, {}, {operation("layer", {{"name", name}, {"solo", !solo}})});
            }
            if (i > 0) help("Solo");

            ImGui::TableNextColumn();
            if (i > 0) {
                float weight = layer.weight;
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::SliderFloat("##weight", &weight, 0.f, 1.f, "%.2f")) {
                    edit(a, "Weight " + name, "weight:" + name, {operation("layer", {{"name", name}, {"weight", weight}})});
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##new-layer", "New layer", &new_layer_);
    if (ImGui::Button("Add Override")) {
        attempt(a, [&] {
            a.add_layer(new_layer_, false);
            a.layer = static_cast<int>(a.state()->layers.size()) - 1;
            a.keys.clear();
            new_layer_.clear();
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Add Additive")) {
        attempt(a, [&] {
            a.add_layer(new_layer_, true);
            a.layer = static_cast<int>(a.state()->layers.size()) - 1;
            a.keys.clear();
            new_layer_.clear();
        });
    }
    draw_layer(a, *a.state());
}

void AnimationWorkspace::draw_layer(OpenAnimation& a, const AnimationState& s) {
    const std::string name = a.layer_name(s);
    if (a.layer <= 0) {
        hint("The base holds the clip's own keys.");
        return;
    }
    const auto& layer = s.layers.at(static_cast<std::size_t>(a.layer));
    section(name.c_str());

    const bool additive = layer.additive;
    if (ImGui::RadioButton("Override", !additive) && additive) {
        edit(a, "Mode", {}, {operation("layer", {{"name", name}, {"mode", "override"}})});
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Additive", additive) && !additive) {
        edit(a, "Mode", {}, {operation("layer", {{"name", name}, {"mode", "additive"}})});
    }
    if (additive) {
        bool mesh_space = layer.mesh_space;
        if (ImGui::Checkbox("Mesh Space", &mesh_space)) {
            edit(a, "Mesh Space", {}, {operation("layer", {{"name", name}, {"meshSpace", mesh_space}})});
        }
        help("Adds the turn in the space of the model, as for aiming, not in each joint's own");
    } else {
        bool passthrough = layer.passthrough;
        if (ImGui::Checkbox("Passthrough", &passthrough)) {
            edit(a, "Passthrough", {}, {operation("layer", {{"name", name}, {"passthrough", passthrough}})});
        }
        help("Joints it does not key show the layers below. Without it they are at rest");
    }

    const float time = a.player.time();
    float weight = layer.weights.empty() ? 1.f : value_at(layer.weights, time);
    if (ImGui::SliderFloat("Keyed Weight", &weight, 0.f, 1.f, "%.2f")) {
        edit(a, "Key Weight", std::format("weight-key:{}:{}", name, time),
             {operation("layer_weight", {{"layer", name}, {"time", time}, {"value", weight}})});
    }
    help("Keys the weight at the playhead. It multiplies the weight above");

    Array mask;
    for (const auto& entry : layer.mask) mask.emplace_back(mask_entry(entry));
    const auto write_mask = [&](Array next) {
        edit(a, "Mask", {}, {operation("layer", {{"name", name}, {"mask", std::move(next)}})});
    };
    if (layer.mask.empty()) {
        ImGui::TextDisabled("Mask: the whole body");
    } else {
        ImGui::Text("Mask");
        for (std::size_t i = 0; i < layer.mask.size(); ++i) {
            const auto& entry = layer.mask[i];
            ImGui::PushID(static_cast<int>(i));
            const std::string label = entry.role.empty() ? a.model().label(entry.joint) : entry.target();
            const std::string text = std::format("{}  {:.2f}{}", label, entry.weight, entry.branch ? " and below" : "");
            ImGui::BulletText("%s", text.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                mask.erase(mask.begin() + static_cast<std::ptrdiff_t>(i));
                write_mask(mask);
            }
            ImGui::PopID();
        }
    }

    const auto& joints = a.model().joints();
    ImGui::BeginDisabled(a.joint < 0 || a.joint >= static_cast<int>(joints.size()));
    if (ImGui::Button("Add Chosen Joint")) {
        const auto& joint = joints[static_cast<std::size_t>(a.joint)];
        mask.emplace_back(Object{{"joint", joint.id}, {"weight", 1.f}, {"branch", true}});
        write_mask(std::move(mask));
    }
    ImGui::EndDisabled();
    help("The joint and what is below it");

    ImGui::BeginDisabled(a.layer >= static_cast<int>(s.layers.size()) - 1);
    if (ImGui::Button("Up") &&
        edit(a, "Reorder", {}, {operation("layer", {{"name", name}, {"index", a.layer + 1}})})) a.layer++;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(a.layer <= 1);
    if (ImGui::Button("Down") &&
        edit(a, "Reorder", {}, {operation("layer", {{"name", name}, {"index", a.layer - 1}})})) a.layer--;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Delete Layer") &&
        edit(a, "Delete " + name, {}, {operation("layer", {{"name", name}, {"remove", true}})})) {
        a.layer = 0;
        a.keys.clear();
    }
}

}  // namespace mason::editor
