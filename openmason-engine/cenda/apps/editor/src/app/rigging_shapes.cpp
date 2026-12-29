// "Shape Keys" and "Vertex Groups" in the Rigging panel. The Java editor's (ShapeKeysSection, VertexGroupsSection). The sliders and "Hide" change what
// the picture shows, and nothing of the model.
#include "app/mesh_workspace.hpp"

#include "app/panel_rows.hpp"
#include "app/preference_rows.hpp"
#include "app/ui.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <format>

namespace mason::editor {

namespace {

float half_width() { return (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f; }
void next_share(float of_width) { ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * of_width); }

// As high as its rows, up to eight of them.
bool begin_list(const char* id, std::size_t rows) {
    const float height = static_cast<float>(std::min<std::size_t>(8, rows)) * ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().FramePadding.y * 2;
    return ImGui::BeginChild(id, {0, height}, ImGuiChildFlags_Borders);
}

std::string trimmed(const std::string& s, const char* instead) {
    const auto from = s.find_first_not_of(" \t"), to = s.find_last_not_of(" \t");
    return from == std::string::npos ? instead : s.substr(from, to - from + 1);
}

}  // namespace

// ---- Shape keys ---------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::draw_shape_keys(OpenMesh& m) {
    ImGui::PushID("keys");
    panel_heading("Shape Keys");
    ImGui::Spacing();
    draw_capture(m);
    ImGui::Spacing();
    const auto s = m.state();
    if (s->keys.empty()) {
        ImGui::TextDisabled("No shape keys");
    } else {
        if (begin_list("##list", s->keys.size())) {
            const float names = ImGui::GetContentRegionAvail().x * 0.45f;
            for (const MeshState::Key& k : s->keys) {
                ImGui::PushID(k.name.c_str());
                if (ImGui::Selectable(k.name.c_str(), k.name == m.key, 0, {names, 0})) m.key = k.name;
                ImGui::SameLine();
                float value = m.preview.value(k);
                ImGui::SetNextItemWidth(-1);
                if (ImGui::SliderFloat("##value", &value, k.low, k.high, "%.2f")) m.preview.set(k.name, value);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Preview value (not saved); default %s", std::format("{:.6g}{}", k.value, k.value == static_cast<float>(static_cast<int>(k.value)) ? ".0" : "").c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (ImGui::SmallButton("Reset preview")) m.preview.reset();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Every slider back to its key's default");
    }
    if (const int chosen = s->key(m.key); !m.key.empty() && chosen >= 0) {
        ImGui::Spacing();
        draw_key(m, s->keys[static_cast<std::size_t>(chosen)], chosen, static_cast<int>(s->keys.size()));
    }
    ImGui::Spacing();
    draw_history(m);
    draw_said(m.key_said);
    ImGui::PopID();
}

void MeshWorkspace::draw_capture(OpenMesh& m) {
    if (!med_key_begun(m.model())) {
        if (primary_button("New Shape Key") && !working()) {
            med_key_begin(m.model());
            m.key_said = {"Capturing: move vertices, then Capture", false};
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Remembers the mesh as the basis. Move vertices with the normal tools,\n"
                              "then Capture: the moves become a shape key and the mesh returns to the basis.");
        }
        return;
    }
    ImGui::TextDisabled("Capturing: move vertices, then Capture");
    next_share(0.5f);
    ImGui::InputText("Name##new", &new_key_);
    const float half = half_width();
    if (primary_button("Capture", {half, 0})) {
        act(m.key_said, "Capture", [&] {
            m.key = capture_key(m, trimmed(new_key_, "Key"));
            m.preview.set(m.key, 1);
            const auto s = m.state();
            return std::format("Shape key '{}': {} vertices", m.key, s->keys[static_cast<std::size_t>(s->key(m.key))].rows);
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {half, 0}) && !working()) {
        med_key_cancel(m.model());
        m.key_said = {"Capture cancelled (the moves stay on the mesh; undo them with Ctrl+Z)", false};
    }
}

void MeshWorkspace::draw_key(OpenMesh& m, const MeshState::Key& k, int place, int count) {
    rows::section("Key: " + k.name);
    ImGui::PushID(k.name.c_str());
    KeyFields& f = key_fields_;
    if (f.of != k.name || (!f.typing && (f.value != k.value || f.range[0] != k.low || f.range[1] != k.high))) f = {k.name, k.name, k.value, {k.low, k.high}, false};
    const auto edit_key = [&](const char* what, const std::function<void()>& how) {
        act(m.key_said, what, [&] { return how(), std::string(); });
        f.of.clear();  // whatever it is now
    };
    next_share(0.6f);
    if (ImGui::InputText("Name", &f.name, ImGuiInputTextFlags_EnterReturnsTrue) && trimmed(f.name, "") != k.name) {
        edit_key("Rename", [&] {
            const std::string to = trimmed(f.name, "");
            rename_key(m, k.name, to);
            m.key = m.state()->keys[static_cast<std::size_t>(place)].name;
            m.preview.renamed(k.name, m.key);
        });
    }
    f.typing = false;
    next_share(0.6f);
    ImGui::DragFloat("Default", &f.value, 0.01f, k.low, k.high, "%.3f");
    f.typing |= ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) edit_key("Default", [&] { set_key_value(m, k.name, f.value); });
    next_share(0.6f);
    ImGui::DragFloat2("Range", f.range.data(), 0.01f, -MED_KEY_LIMIT, MED_KEY_LIMIT, "%.2f");
    f.typing |= ImGui::IsItemActive();
    const bool changed = ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Min / max: the value's hard range (Blender's Range Min / Max)");
    if (changed) edit_key("Range", [&] { set_key_range(m, k.name, f.range[0], f.range[1]); });
    ImGui::TextDisabled("%d vertices over %d part(s)", k.rows, k.parts);

    const float third = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    ImGui::BeginDisabled(place <= 0);
    if (ImGui::Button("Up", {third, 0})) edit_key("Move", [&] { move_key(m, k.name, -1); });
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(place >= count - 1);
    if (ImGui::Button("Down", {third, 0})) edit_key("Move", [&] { move_key(m, k.name, 1); });
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (soft_danger_button("Remove", {third, 0})) {
        edit_key("Remove", [&] { remove_key(m, k.name); });
        m.key.clear();
    }
    ImGui::PopID();
}

// ---- Vertex groups --------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::draw_vertex_groups(OpenMesh& m) {
    ImGui::PushID("groups");
    panel_heading("Vertex Groups");
    ImGui::Spacing();
    const auto s = m.state();
    const std::vector<std::int32_t> chosen = m.selection.mode() == MeshMode::vertices ? m.selection.chosen() : std::vector<std::int32_t>();
    if (chosen.empty()) ImGui::TextDisabled("Select vertices (vertex mode) to assign them");
    else ImGui::TextDisabled("%zu vertices selected", chosen.size());
    next_share(0.5f);
    ImGui::InputText("##new_name", &new_group_);
    ImGui::SameLine();
    if (ImGui::Button("New Group", {-1, 0})) {
        act(m.group_said, "New group", [&] {
            const std::string name = trimmed(new_group_, "Group");
            new_group(m, name, chosen, group_weight_);
            m.group = name;
            return std::format("Group '{}'{}", name, chosen.empty() ? " (empty)" : "");
        });
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Creates a group holding the selected vertices at the weight below");

    if (s->groups.empty()) {
        ImGui::TextDisabled("No vertex groups");
    } else {
        if (begin_list("##list", s->groups.size())) {
            const float names = ImGui::GetContentRegionAvail().x * 0.65f;
            for (const MeshState::Group& g : s->groups) {
                ImGui::PushID(g.name.c_str());
                if (ImGui::Selectable(std::format("{}  ({})###row", g.name, g.rows).c_str(), g.name == m.group, 0, {names, 0})) m.group = g.name;
                ImGui::SameLine();
                bool hidden = m.preview.hides(g.name);
                if (ImGui::Checkbox("Hide", &hidden)) m.preview.hide(g.name, hidden);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Hide the group's faces in the preview (a face hides when all its vertices are in the group); not saved");
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
    next_share(0.6f);
    ImGui::SliderFloat("Weight", &group_weight_, 0, 1, "%.2f");
    if (const int place = s->group(m.group); !m.group.empty() && place >= 0) draw_group(m, s->groups[static_cast<std::size_t>(place)], place, static_cast<int>(s->groups.size()), chosen);
    ImGui::Spacing();
    draw_history(m);
    draw_said(m.group_said);
    ImGui::PopID();
}

void MeshWorkspace::draw_group(OpenMesh& m, const MeshState::Group& g, int place, int count, const std::vector<std::int32_t>& chosen) {
    rows::section("Group: " + g.name);
    ImGui::PushID(g.name.c_str());
    if (group_name_of_ != g.name) group_name_ = group_name_of_ = g.name;
    next_share(0.6f);
    if (ImGui::InputText("Name", &group_name_, ImGuiInputTextFlags_EnterReturnsTrue) && trimmed(group_name_, "") != g.name) {
        act(m.group_said, "Rename", [&] {
            rename_group(m, g.name, trimmed(group_name_, ""));
            m.group = m.state()->groups[static_cast<std::size_t>(place)].name;
            m.preview.renamed(g.name, m.group);
            return std::string();
        });
        group_name_of_.clear();
    }
    const float third = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    ImGui::BeginDisabled(chosen.empty());
    if (ImGui::Button("Assign", {third, 0})) {
        act(m.group_said, "Assign", [&] { return std::format("{} vertices assigned", assign_group(m, g.name, chosen, group_weight_)); });
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Adds the selected vertices at the weight (replaces their weight)");
    ImGui::SameLine();
    if (ImGui::Button("Remove", {third, 0})) {
        act(m.group_said, "Remove", [&] { return std::format("{} vertices removed", unassign_group(m, g.name, chosen)); });
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Select", {third, 0})) {
        act(m.group_said, "Select", [&] {
            // Only in vertex mode, as in the Java editor.
            std::vector<std::int32_t> vertices = m.selection.mode() == MeshMode::vertices ? group_vertices(m, g.name) : std::vector<std::int32_t>();
            const std::size_t n = vertices.size();
            if (m.selection.mode() == MeshMode::vertices) m.selection.choose(m, std::move(vertices));
            return std::format("{} vertices selected", n);
        });
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Selects the group's vertices (weight above 0) in vertex mode");
    ImGui::BeginDisabled(place <= 0);
    if (ImGui::Button("Up", {third, 0})) act(m.group_said, "Move", [&] { return move_group(m, g.name, -1), std::string(); });
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(place >= count - 1);
    if (ImGui::Button("Down", {third, 0})) act(m.group_said, "Move", [&] { return move_group(m, g.name, 1), std::string(); });
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (soft_danger_button("Delete", {third, 0})) {
        act(m.group_said, "Delete", [&] { return remove_group(m, g.name), std::string(); });
        m.group.clear();
    }
    ImGui::PopID();
}

}  // namespace mason::editor
