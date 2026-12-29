// "Skin" in the Rigging panel: the weights of the chosen parts (or of all): binding to bones, cleaning up, and the brush. The Java editor's (SkinSection).
#include "app/mesh_workspace.hpp"

#include "app/panel_rows.hpp"
#include "app/preference_rows.hpp"
#include "app/ui.hpp"

#include <algorithm>
#include <format>

namespace mason::editor {

namespace {

constexpr const char *kAxes[] = {"X", "Y", "Z"}, *kDirections[] = {"+ to -", "- to +"}, *kModes[] = {"Add", "Subtract", "Replace", "Smooth"};

float half_width() { return (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f; }
void next_share(float of_width) { ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * of_width); }

}  // namespace

// Does it, and says below the section what came of it.
void MeshWorkspace::act(OpenMesh::Said& said, const char* what, const std::function<std::string()>& how) {
    if (working()) return;
    try {
        said = {how(), false};
    } catch (const std::exception& e) {
        said = {std::string(what) + " failed: " + e.what(), true};
    }
}

void MeshWorkspace::draw_said(const OpenMesh::Said& said) {
    if (said.text.empty()) return;
    if (said.error) ImGui::TextColored(tone(Tone::error), "  %s", said.text.c_str());
    else ImGui::TextDisabled("%s", said.text.c_str());
}

// There is one history. The Java editor had one for each section, and these buttons for them.
void MeshWorkspace::draw_history(OpenMesh& m) {
    const History& h = m.history();
    const float half = half_width();
    const auto button = [&](const char* label, bool can, const std::string& what, bool (History::*go)()) {
        ImGui::BeginDisabled(!can || working());
        if (ImGui::Button(label, {half, 0})) (m.history().*go)();
        if (can && ImGui::IsItemHovered()) ImGui::SetTooltip("%s %s", label, what.c_str());
        ImGui::EndDisabled();
    };
    const std::string undo = h.undo_label(), redo = h.redo_label();
    button("Undo", h.can_undo(), undo, &History::undo);
    ImGui::SameLine();
    button("Redo", h.can_redo(), redo, &History::redo);
}

void MeshWorkspace::draw_skin(OpenMesh& m) {
    ImGui::PushID("skin");
    panel_heading("Skin");
    ImGui::Spacing();
    const auto s = m.state();
    Places parts;
    for (std::size_t i = 0; i < s->parts.size(); ++i) {
        if (s->parts[i].vertices > 0 && (skin_.all_parts || m.chosen(s->parts[i].id))) parts.push_back(static_cast<std::int32_t>(i));
    }
    ImGui::Checkbox("All parts", &skin_.all_parts);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Apply operations to every part instead of the selection");
    if (parts.empty()) {
        ImGui::TextDisabled("%s", skin_.all_parts ? "The model has no parts" : "Select a part (or tick All parts)");
    } else {
        int vertices = 0, weighted = 0;
        for (const std::int32_t p : parts) {
            vertices += s->parts[static_cast<std::size_t>(p)].vertices;
            weighted += s->parts[static_cast<std::size_t>(p)].weighted;
        }
        const std::string what = parts.size() == 1 ? s->parts[static_cast<std::size_t>(parts[0])].name : std::to_string(parts.size()) + " parts";
        ImGui::TextDisabled("%s: %d / %d vertices weighted", what.c_str(), weighted, vertices);
    }
    ImGui::Spacing();
    rows::section("Bind");
    draw_bind(m, *s, parts);
    ImGui::Spacing();
    rows::section("Clean Up");
    draw_clean_up(m, parts);
    ImGui::Spacing();
    rows::section("Weight Paint");
    draw_brush(m, *s);
    ImGui::Spacing();
    draw_history(m);
    draw_said(m.skin_said);
    ImGui::PopID();
}

void MeshWorkspace::draw_bind(OpenMesh& m, const MeshState& s, const Places& parts) {
    if (s.bones.empty()) {
        ImGui::TextDisabled("Add bones to bind weights to them");
        return;
    }
    // Which ones not: a new bone is one of those that are used.
    std::set<std::string>& left_out = m.left_out;
    const float height = static_cast<float>(std::min<std::size_t>(6, s.bones.size())) * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().FramePadding.y * 2;
    if (ImGui::BeginChild("##skin_bones", {0, height}, ImGuiChildFlags_Borders)) {
        for (const MeshState::Bone& b : s.bones) {
            bool on = !left_out.contains(b.id);
            ImGui::PushID(b.id.c_str());
            if (ImGui::Checkbox(b.name.c_str(), &on)) on ? static_cast<void>(left_out.erase(b.id)) : static_cast<void>(left_out.insert(b.id));
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    if (ImGui::SmallButton("All")) left_out.clear();
    ImGui::SameLine();
    if (ImGui::SmallButton("None")) {
        for (const MeshState::Bone& b : s.bones) left_out.insert(b.id);
    }
    ImGui::Checkbox("Rigid (nearest bone)", &skin_.rigid);
    if (!skin_.rigid) {
        next_share(0.5f);
        ImGui::DragFloat("Falloff", &skin_.falloff, 0.05f, 0.1f, 8, "%.2f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Higher = weights fall off faster with distance from a bone");
        next_share(0.5f);
        ImGui::DragFloat("Min weight", &skin_.min_weight, 0.005f, 0, 0.5f, "%.3f");
        next_share(0.5f);
        if (ImGui::InputInt("Max influences", &skin_.max_joints)) skin_.max_joints = std::max(0, skin_.max_joints);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bones per vertex, nearest first; 0 = unlimited (every bone)");
    }
    Places bones;
    for (std::size_t i = 0; i < s.bones.size(); ++i) {
        if (!left_out.contains(s.bones[i].id)) bones.push_back(static_cast<std::int32_t>(i));
    }
    ImGui::BeginDisabled(parts.empty() || bones.empty());
    if (primary_button("Auto Weights")) {
        act(m.skin_said, "Auto Weights", [&] {
            const int n = bind_weights(m, parts, bones, skin_.rigid ? 0 : skin_.falloff, skin_.min_weight, skin_.rigid ? 0 : skin_.max_joints);
            return std::format("Auto Weights: {} vertices weighted", n);
        });
    }
    ImGui::EndDisabled();
}

void MeshWorkspace::draw_clean_up(OpenMesh& m, const Places& parts) {
    ImGui::BeginDisabled(parts.empty());
    const float half = half_width();
    if (ImGui::Button("Normalize", {half, 0})) {
        act(m.skin_said, "Normalize Weights", [&] { return std::format("Normalize Weights: {} weighted vertices normalized", normalize_weights(m, parts)); });
    }
    ImGui::SameLine();
    if (soft_danger_button("Clear Weights", {half, 0})) {
        act(m.skin_said, "Clear Weights", [&] { return std::format("Clear Weights: {} vertices now follow their part", clear_weights(m, parts)); });
    }
    next_share(0.5f);
    ImGui::DragFloat("##prune", &skin_.prune_below, 0.005f, 0, 0.5f, "< %.3f");
    ImGui::SameLine();
    if (ImGui::Button("Prune", {-1, 0})) {
        act(m.skin_said, "Prune Weights", [&] { return std::format("Prune Weights: {} small influences removed", prune_weights(m, parts, skin_.prune_below)); });
    }
    next_share(0.25f);
    ImGui::Combo("##mirror_axis", &skin_.mirror_axis, kAxes, IM_ARRAYSIZE(kAxes));
    ImGui::SameLine();
    next_share(0.45f);
    ImGui::Combo("##mirror_direction", &skin_.mirror_direction, kDirections, IM_ARRAYSIZE(kDirections));
    ImGui::SameLine();
    if (ImGui::Button("Mirror", {-1, 0})) {
        act(m.skin_said, "Mirror Weights", [&] {
            return std::format("Mirror Weights: {} vertices mirrored",
                               mirror_weights(m, parts, skin_.mirror_axis, skin_.mirror_direction == 0 ? 1 : -1, skin_.mirror_tolerance));
        });
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Copies weights across the model-space plane; joints swap by name\n(_l/_r, .L/.R, left/right). Tick All parts to mirror between parts.");
    }
    next_share(0.5f);
    ImGui::DragFloat("Tolerance", &skin_.mirror_tolerance, 0.001f, 0, 1, "%.3f");
    ImGui::EndDisabled();
}

void MeshWorkspace::toggle_brush() {
    OpenMesh* const m = active();
    if (m && (!m->busy() || m->brush.painting()) && !m->tool) m->attempt([&] { m->brush.toggle(*m); });
}

void MeshWorkspace::draw_brush(OpenMesh& m, const MeshState& s) {
    WeightBrush& brush = m.brush;
    const bool on = brush.on();
    if (toggle_button(on ? "Painting###paint" : "Weight Paint###paint", on, {-1, 0})) toggle_brush();
    if (ImGui::IsItemHovered()) {
        const std::string text = tip("Paint the chosen joint's weights in the viewport", "model.paint");
        ImGui::SetTooltip("%s.\nLeft-drag on the mesh paints; left-drag off it or Alt+drag orbits.", text.c_str());
    }
    // Bones first, then parts.
    if (s.bone(brush.joint) < 0 && s.part(brush.joint) < 0) brush.joint = !s.bones.empty() ? s.bones[0].id : !s.parts.empty() ? s.parts[0].id : "";
    const int bone = s.bone(brush.joint), part = s.part(brush.joint);
    const std::string joint = bone >= 0 ? s.bones[static_cast<std::size_t>(bone)].name : part >= 0 ? s.parts[static_cast<std::size_t>(part)].name : "(none)";
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##joint", ("Joint: " + joint).c_str())) {
        const auto entry = [&](const char* kind, const std::string& id, const std::string& name) {
            const bool chosen = id == brush.joint;
            ImGui::PushID(id.c_str());
            if (ImGui::Selectable((kind + name).c_str(), chosen)) brush.joint = id;
            if (chosen) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        };
        for (const MeshState::Bone& b : s.bones) entry("bone  ", b.id, b.name);
        for (const MeshState::Part& p : s.parts) entry("part  ", p.id, p.name);
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::Combo("##mode", &brush.mode, kModes, IM_ARRAYSIZE(kModes));
    next_share(0.5f);
    if (ImGui::DragFloat("Radius", &brush.radius, 0.005f, 0.005f, 10, "%.3f")) brush.radius = std::max(0.001f, brush.radius);
    next_share(0.5f);
    ImGui::SliderFloat("Strength", &brush.strength, 0, 1, "%.2f");
    if (on) ImGui::TextDisabled("Heat map: blue 0 .. red 1 for the chosen joint");
}

}  // namespace mason::editor
