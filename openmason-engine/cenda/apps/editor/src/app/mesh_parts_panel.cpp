#include "app/mesh_workspace.hpp"

#include "app/ui.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

constexpr const char* kPartPayload = "OPENMASON_PART_REPARENT";
constexpr const char* kNewPartPopup = "New Part###new-part";
constexpr const char* kShapeNames[] = {"Cube", "Pyramid", "Pane", "Sprite", "Cylinder", "Cone",
                                       "Sphere", "Hemisphere", "Wedge", "Torus", "Cross"};
static_assert(IM_ARRAYSIZE(kShapeNames) == MED_SHAPE_COUNT);

template <typename Edit>
void attach_part(OpenMesh& m, const Edit& edit_part, const std::string& id, const std::string& parent, const char* label) {
    const int place = m.state()->part(id);
    if (place < 0) return;
    edit_part(label, [&, place](MeshDocument::Edit& e) {
        const char* to = parent.empty() ? nullptr : parent.c_str();
        const std::int32_t result =
            e.check(med_part_attach(e.model(), static_cast<std::int32_t>(place), to, e.change()));
        if (result == MED_NONE) m.note = "Already attached, or that would make it its own ancestor";
    });
}

template <typename Edit>
void part_drop_target(OpenMesh& m, const std::string& parent, const Edit& edit_part) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kPartPayload)) {
        if (payload->Data != nullptr && payload->DataSize > 0) {
            const std::string id(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
            attach_part(m, edit_part, id, parent, "Attach Part");
        }
    }
    ImGui::EndDragDropTarget();
}

void part_drag_source(const MeshState::Part& part) {
    if (!ImGui::BeginDragDropSource()) return;
    ImGui::SetDragDropPayload(kPartPayload, part.id.data(), part.id.size());
    ImGui::TextUnformatted(part.name.c_str());
    ImGui::EndDragDropSource();
}

template <typename Edit>
void duplicate_parts(OpenMesh& m, const Edit& edit_part) {
    const std::vector<std::int32_t> places = m.part_places();
    if (places.empty()) return;
    std::vector<std::string> copies;
    const bool done = edit_part(places.size() == 1 ? "Duplicate Part" : "Duplicate Parts", [&](MeshDocument::Edit& e) {
        for (const std::int32_t place : places) {
            std::string id = e.new_id();
            const std::int32_t result = e.check(med_part_duplicate(e.model(), place, id.c_str(), e.change()));
            if (result >= 0) copies.push_back(std::move(id));
        }
    });
    if (!done) return;
    const auto state = m.state();
    std::vector<std::string> chosen;
    for (std::string& id : copies) {
        if (state->part(id) >= 0) chosen.push_back(std::move(id));
    }
    if (chosen.empty()) return;
    m.parts.clear();
    for (const std::string& id : chosen) m.choose_part(id, true);
}

template <typename Edit>
void merge_parts(OpenMesh& m, const Edit& edit_part) {
    const std::vector<std::int32_t> places = m.part_places();
    if (places.size() < 2) return;
    std::string id;
    std::int32_t result = MED_NONE;
    const bool done = edit_part("Merge Parts", [&](MeshDocument::Edit& e) {
        id = e.new_id();
        result = e.check(med_parts_merge(e.model(), places.data(), static_cast<std::int32_t>(places.size()), id.c_str(), "Merged",
                                        e.change()));
    });
    if (!done || result < 0 || id.empty() || m.state()->part(id) < 0) return;
    m.choose_part(id, false);
}

template <typename Edit>
void show_parts(OpenMesh& m, const Edit& edit_part, const std::string& only) {
    const auto s = m.state();
    const int only_place = only.empty() ? -1 : s->part(only);
    if (!only.empty() && only_place < 0) return;
    const auto visible_at = [&](std::size_t i) { return only.empty() || static_cast<int>(i) == only_place; };
    bool changed = false;
    for (std::size_t i = 0; i < s->parts.size(); ++i) {
        if (s->parts[i].visible != visible_at(i)) {
            changed = true;
            break;
        }
    }
    if (!changed) return;
    edit_part(only.empty() ? "Show All" : "Show Only This", [&](MeshDocument::Edit& e) {
        for (std::size_t i = 0; i < s->parts.size(); ++i) {
            const bool visible = visible_at(i);
            if (s->parts[i].visible == visible) continue;
            e.check(med_part_show(e.model(), static_cast<std::int32_t>(i), visible ? 1 : 0, e.change()));
        }
    });
}

template <std::size_t N>
bool finite(const std::array<float, N>& values) {
    for (const float value : values) {
        if (!std::isfinite(value)) return false;
    }
    return true;
}

enum class PartMenu { none, rename, duplicate, merge, detach, show_only, show_all, remove };

}  // namespace

void MeshWorkspace::draw_parts(OpenMesh& m) {
    const auto edit_part = [this, &m](const std::string& label, const MeshDocument::What& what) { return edit(m, label, what); };
    if (primary_button("New Part")) ImGui::OpenPopup(kNewPartPopup);
    if (ImGui::BeginPopup(kNewPartPopup)) {
        draw_new_part(m);
        ImGui::EndPopup();
    }

    const auto s = m.state();
    if (!renaming_.empty() && s->part(renaming_) < 0) {
        renaming_.clear();
        name_.clear();
    }
    const std::size_t part_count = s->parts.size();
    const std::size_t node_count = part_count + s->bones.size();
    const auto id_of = [&](std::size_t n) -> const std::string& {
        return n < part_count ? s->parts[n].id : s->bones[n - part_count].id;
    };
    const auto parent_of = [&](std::size_t n) -> const std::string& {
        return n < part_count ? s->parts[n].parent : s->bones[n - part_count].parent;
    };
    const auto find = [&](std::string_view id) -> int {
        if (const int place = s->part(id); place >= 0) return place;
        for (std::size_t b = 0; b < s->bones.size(); ++b) {
            if (std::string_view(s->bones[b].id) == id) return static_cast<int>(part_count + b);
        }
        return -1;
    };

    std::vector<std::vector<int>> below(node_count);
    std::vector<int> tops;
    for (std::size_t n = 0; n < node_count; ++n) {
        const std::string& parent = parent_of(n);
        const int parent_place = parent.empty() ? -1 : find(parent);
        if (parent_place < 0) tops.push_back(static_cast<int>(n));
        else below[static_cast<std::size_t>(parent_place)].push_back(static_cast<int>(n));
    }

    // A malformed file can contain a circle. Render each node once, then start any unvisited circle at its first node.
    const std::int64_t revision = m.revision();
    std::set<int> done;
    const auto draw_node = [&](auto&& self, int node) -> void {
        if (done.contains(node) || m.revision() != revision) return;
        done.insert(node);
        const std::size_t n = static_cast<std::size_t>(node);
        const bool bone = n >= part_count;
        bool has_children = false;
        for (const int child : below[n]) {
            if (!done.contains(child)) {
                has_children = true;
                break;
            }
        }
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen;
        if (!has_children) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

        ImGui::PushID(bone ? "bone" : "part");
        const bool open = ImGui::TreeNodeEx(id_of(n).c_str(), flags, "%s", "");
        ImGui::SameLine();
        if (bone) {
            const auto& b = s->bones[n - part_count];
            ImGui::PushID(b.id.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
            (void)ImGui::Selectable(b.name.c_str(), false, ImGuiSelectableFlags_None, {width, 0});
            ImGui::PopStyleColor();
            part_drop_target(m, b.id, edit_part);  // bones are drop targets, not editable rows here
            ImGui::PopID();
        } else {
            draw_part(m, *s, n);
        }
        if (has_children) {
            if (open && m.revision() == revision) {
                for (const int child : below[n]) self(self, child);
            }
            if (open) ImGui::TreePop();
        }
        ImGui::PopID();
    };

    for (const int root : tops) {
        if (m.revision() != revision) break;
        draw_node(draw_node, root);
    }
    for (std::size_t n = 0; n < node_count && m.revision() == revision; ++n) {
        const int node = static_cast<int>(n);
        if (!done.contains(node)) draw_node(draw_node, node);
    }

    if (!m.parts.empty()) draw_transform(m, *m.state());
    // The remaining blank space is a drop target for a part with no parent.
    const ImVec2 room = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##parts-root-drop", {std::max(1.f, room.x), std::max(ImGui::GetFontSize(), room.y)});
    part_drop_target(m, "", edit_part);
}

void MeshWorkspace::draw_part(OpenMesh& m, const MeshState& s, std::size_t part) {
    if (part >= s.parts.size()) return;
    const auto& p = s.parts[part];
    const std::string& id = p.id;
    const std::string& name = p.name;
    const std::string& parent = p.parent;
    const auto edit_part = [this, &m](const std::string& label, const MeshDocument::What& what) { return edit(m, label, what); };

    ImGui::PushID(id.c_str());
    if (renaming_ == id) {
        if (std::exchange(rename_starts_, false)) ImGui::SetKeyboardFocusHere();
        const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        const bool enter = ImGui::InputText("##rename", &name_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool left = !enter && ImGui::IsItemDeactivated();  // somebody clicked elsewhere
        if (escape || left || (enter && name_.empty())) {
            renaming_.clear();
            name_.clear();
        } else if (enter && edit(m, "Rename Part", [&](MeshDocument::Edit& e) {
                              e.check(med_part_rename(e.model(), static_cast<std::int32_t>(part), name_.c_str()));
                          })) {
            renaming_.clear();
            name_.clear();
        }
        ImGui::PopID();
        return;
    }

    const char* const show_icon = p.visible ? "o" : "-";
    const char* const lock_icon = p.locked ? "L" : "U";
    const ImGuiStyle& style = ImGui::GetStyle();
    const auto button_width = [&](const char* text) { return ImGui::CalcTextSize(text).x + style.FramePadding.x * 2; };
    const float buttons_width = button_width(show_icon) + button_width(lock_icon) + style.ItemSpacing.x;
    const float name_width = std::max(1.f, ImGui::GetContentRegionAvail().x - buttons_width - style.ItemSpacing.x);
    if (!p.visible) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool pressed =
        ImGui::Selectable(name.c_str(), m.chosen(id), ImGuiSelectableFlags_AllowDoubleClick, {name_width, 0});
    if (!p.visible) ImGui::PopStyleColor();

    const bool context_click = ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    const bool double_click = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    part_drag_source(p);
    if (context_click) {
        if (!m.chosen(id)) m.choose_part(id, false);
    } else if (pressed && !ImGui::GetDragDropPayload()) {
        m.choose_part(id, ImGui::GetIO().KeyCtrl);
    }
    const bool active = !m.parts.empty() && m.parts.back() == id;
    const bool f2 = active && ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_F2, false);
    if ((double_click || f2) && !ImGui::GetDragDropPayload()) {
        start_rename(id, name);
    }
    part_drop_target(m, id, edit_part);

    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - buttons_width));
    if (ImGui::SmallButton(show_icon)) {
        edit(m, p.visible ? "Hide Part" : "Show Part", [&](MeshDocument::Edit& e) {
            e.check(med_part_show(e.model(), static_cast<std::int32_t>(part), p.visible ? 0 : 1, e.change()));
        });
    }
    help(p.visible ? "Hide Part" : "Show Part");
    ImGui::SameLine();
    if (ImGui::SmallButton(lock_icon)) {
        edit(m, p.locked ? "Unlock Part" : "Lock Part", [&](MeshDocument::Edit& e) {
            e.check(med_part_lock(e.model(), static_cast<std::int32_t>(part), p.locked ? 0 : 1));
        });
    }
    help(p.locked ? "Unlock Part" : "Lock Part");

    if (context_click) ImGui::OpenPopup("##part-menu");
    PartMenu action = PartMenu::none;
    if (ImGui::BeginPopup("##part-menu")) {
        if (ImGui::MenuItem("Rename")) action = PartMenu::rename;
        if (ImGui::MenuItem("Duplicate")) action = PartMenu::duplicate;
        if (ImGui::MenuItem("Merge", nullptr, false, m.part_places().size() >= 2)) action = PartMenu::merge;
        if (ImGui::MenuItem("Detach", nullptr, false, !parent.empty())) action = PartMenu::detach;
        ImGui::Separator();
        if (ImGui::MenuItem("Show Only This")) action = PartMenu::show_only;
        if (ImGui::MenuItem("Show All")) action = PartMenu::show_all;
        ImGui::Separator();
        if (ImGui::MenuItem("Delete")) action = PartMenu::remove;
        ImGui::EndPopup();
    }

    switch (action) {
        case PartMenu::none: break;
        case PartMenu::rename:
            start_rename(id, name);
            break;
        case PartMenu::duplicate: duplicate_parts(m, edit_part); break;
        case PartMenu::merge: merge_parts(m, edit_part); break;
        case PartMenu::detach: attach_part(m, edit_part, id, "", "Detach Part"); break;
        case PartMenu::show_only: show_parts(m, edit_part, id); break;
        case PartMenu::show_all: show_parts(m, edit_part, ""); break;
        case PartMenu::remove:
            delete_parts();
            break;
    }
    ImGui::PopID();
}

void MeshWorkspace::draw_new_part(OpenMesh& m) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::Combo("Shape", &shape_, kShapeNames, IM_ARRAYSIZE(kShapeNames));
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    ImGui::DragFloat3("Size", size_.data(), 0.0625f, 0.0625f, 16.f, "%.4f");
    const char* const shape_name = kShapeNames[shape_];
    const std::string label = std::string("Add ") + shape_name;
    if (!primary_button(label.c_str())) return;

    std::string id;
    std::int32_t added = MED_NONE;
    const float offset = static_cast<float>(m.state()->parts.size()) * 1.5f;
    const bool done = edit(m, label, [&](MeshDocument::Edit& e) {
        id = e.new_id();
        med_geometry geometry{};
        const std::int32_t made = e.check(med_shape(shape_, size_.data(), &geometry));
        if (made != MED_OK) return;
        med_part part{};
        part.id = id.c_str();
        part.name = shape_name;
        part.visible = 1;
        part.scale[0] = part.scale[1] = part.scale[2] = 1.f;
        part.position[0] = offset;
        added = e.check(med_part_add(e.model(), &part, &geometry, e.change()));
    });
    if (!done || added < 0 || id.empty()) return;
    m.choose_part(id, false);
    ImGui::CloseCurrentPopup();
}

void MeshWorkspace::draw_transform(OpenMesh& m, const MeshState& s) {
    if (m.parts.empty()) return;
    const int place = s.part(m.parts.back());
    if (place < 0) return;
    const auto& p = s.parts[static_cast<std::size_t>(place)];
    if (m.parts.size() > 1) hint("Showing " + p.name + " (active of " + std::to_string(m.parts.size()) + " chosen).");

    const auto apply = [&](const std::string& label, const std::array<float, 12>& transform, const std::string& merge_key) {
        if (!finite(transform)) return;
        const std::array<std::int32_t, 1> parts{static_cast<std::int32_t>(place)};
        edit(m, label, [&](MeshDocument::Edit& e) {
            e.check(med_parts_transform(e.model(), parts.data(), transform.data(), 1, e.change()));
        }, merge_key);
    };
    const auto drag = [&](const char* label, const char* step_label, std::size_t offset, float step, const char* format) {
        std::array<float, 3> values{p.placed[offset], p.placed[offset + 1], p.placed[offset + 2]};
        if (!ImGui::DragFloat3(label, values.data(), step, 0.f, 0.f, format)) return;
        auto transform = p.placed;
        for (std::size_t c = 0; c < 3; ++c) transform[offset + c] = values[c];
        apply(step_label, transform, std::string(step_label) + ":" + p.id);
    };

    ImGui::BeginDisabled(p.locked);
    drag("Position", "Move Part", 3, 0.01f, "%.3f");
    drag("Rotation", "Turn Part", 6, 0.5f, "%.1f");
    drag("Scale", "Resize Part", 9, 0.01f, "%.3f");
    drag("Pivot", "Move Pivot", 0, 0.01f, "%.3f");
    if (ImGui::Button("Reset")) {
        auto transform = p.placed;
        for (std::size_t c = 0; c < 3; ++c) {
            transform[3 + c] = 0.f;
            transform[6 + c] = 0.f;
            transform[9 + c] = 1.f;
        }
        apply("Reset Part", transform, "");
    }
    ImGui::EndDisabled();
}

}  // namespace mason::editor
