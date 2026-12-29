// "Rigging": what the model is put together from and what moves it. The Java editor's pane (RiggingPaneImGui): the tree of parts, bones and sockets,
// the list of sockets, and the numbers of the bone or socket that is chosen. Weights are in rigging_skin.cpp, shape keys and vertex groups in
// rigging_shapes.cpp. What a part's menu has below the line, renaming one in the tree, and working on several parts were no part of that pane.
#include "app/mesh_workspace.hpp"

#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "app/ui.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace mason::editor {

namespace {

constexpr const char *kPartPayload = "OPENMASON_PART_REPARENT", *kBonePayload = "OPENMASON_BONE_REPARENT";

std::string trimmed(const std::string& s) {
    const auto from = s.find_first_not_of(" \t"), to = s.find_last_not_of(" \t");
    return from == std::string::npos ? std::string() : s.substr(from, to - from + 1);
}

void drag(const char* payload, const std::string& id, const std::string& name) {
    if (!ImGui::BeginDragDropSource()) return;
    ImGui::SetDragDropPayload(payload, id.data(), id.size(), ImGuiCond_Once);
    ImGui::Text("Reparent: %s", name.c_str());
    ImGui::EndDragDropSource();
}

// The id of what was dropped, "" when nothing was. Inside a drop target.
std::string dropped(const char* payload) {
    const ImGuiPayload* const p = ImGui::AcceptDragDropPayload(payload);
    return p ? std::string(static_cast<const char*>(p->Data), static_cast<std::size_t>(p->DataSize)) : std::string();
}

// Behind the row that begins here.
void draw_choice(bool chosen) {
    if (!chosen) return;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float right = at.x + ImGui::GetContentRegionAvail().x, bottom = at.y + ImGui::GetFrameHeight();
    ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    ImDrawList* const list = ImGui::GetWindowDrawList();
    accent.w = 0.15f;
    list->AddRectFilled(at, {right, bottom}, ImGui::GetColorU32(accent), points(3));
    accent.w = 0.6f;
    list->AddRectFilled({at.x, at.y + points(3)}, {at.x + points(3), bottom - points(3)}, ImGui::GetColorU32(accent), 1);
}

constexpr ImVec4 kHidden{0.5f, 0.5f, 0.5f, 0.35f}, kBone{1, 0.85f, 0.30f, 1};

}  // namespace

// Nodes by their id: parts first, then bones, then sockets, each in the model's order.
struct MeshWorkspace::Tree {
    OpenMesh& m;
    std::shared_ptr<const MeshState> s;
    std::int64_t revision;
    std::set<std::string> drawn;

    bool has(const std::string& id) const { return s->part(id) >= 0 || s->bone(id) >= 0; }
    bool gone() const { return m.revision() != revision; }  // an edit was made: the rest is drawn in the next frame
};

void MeshWorkspace::draw_rigging(OpenMesh& m) {
    ImGui::BeginChild("##rigging_content");
    const auto rule = [] {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    };
    draw_hierarchy(m);
    ImGui::Spacing();
    draw_socket_list(m);
    rule();
    if (!m.socket.empty()) draw_socket_inspector(m);
    else draw_bone_inspector(m);
    rule();
    draw_skin(m);
    rule();
    draw_shape_keys(m);
    rule();
    draw_vertex_groups(m);
    ImGui::EndChild();
}

// ---- The tree ----------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::draw_hierarchy(OpenMesh& m) {
    Tree tree{m, m.state(), m.revision(), {}};
    const MeshState& s = *tree.s;
    std::string title = "Hierarchy (" + std::to_string(s.parts.size()) + " parts, " + std::to_string(s.bones.size()) + " bones";
    if (!s.sockets.empty()) title += ", " + std::to_string(s.sockets.size()) + " sockets";
    panel_heading(title + ")");
    ImGui::Spacing();
    if (!renaming_.empty() && s.part(renaming_) < 0) renaming_.clear();

    ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    dim.w = 0.5f;
    ImGui::PushStyleColor(ImGuiCol_Text, dim);
    ImGui::TextUnformatted("(Root)");
    ImGui::PopStyleColor();
    if (ImGui::BeginDragDropTarget()) {
        if (const std::string part = dropped(kPartPayload); !part.empty()) attach_part(m, part, "");
        if (const std::string bone = dropped(kBonePayload); !bone.empty()) m.attempt([&] { attach_bone(m, bone, ""); });
        ImGui::EndDragDropTarget();
    }

    for (std::size_t i = 0; i < s.parts.size(); ++i) {
        if (!tree.has(s.parts[i].parent)) draw_part_node(tree, i, 0);
    }
    for (std::size_t i = 0; i < s.bones.size(); ++i) {
        if (!tree.has(s.bones[i].parent)) draw_bone_node(tree, i, 0);
    }
    // Those that hang from each other in a circle have no beginning: they start at the first.
    for (std::size_t i = 0; i < s.parts.size(); ++i) draw_part_node(tree, i, 0);
    for (std::size_t i = 0; i < s.bones.size(); ++i) draw_bone_node(tree, i, 0);
    for (std::size_t i = 0; i < s.sockets.size(); ++i) {
        if (!tree.has(s.sockets[i].part)) draw_socket_node(tree, i, 0);
    }

    ImGui::Spacing();
    const ImVec2 size{(ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3, 0};
    const SoftAccent colors;
    if (ImGui::Button("+ Part", size)) toggle_pane(Pane::add_part);
    ImGui::SameLine();
    if (ImGui::Button("+ Bone", size)) toggle_pane(Pane::add_bone);
    ImGui::SameLine();
    if (ImGui::Button("+ Socket", size) && !working()) {
        m.attempt([&] { m.choose_socket(add_socket(m, m.parts.empty() ? "" : m.parts.back())); });
    }
}

void MeshWorkspace::attach_part(OpenMesh& m, const std::string& part, const std::string& parent) {
    const int place = m.state()->part(part);
    if (place < 0 || part == parent) return;
    edit(m, parent.empty() ? "Detach Part" : "Reparent Part", [&](MeshDocument::Edit& e) {
        e.check(med_part_attach(e.model(), place, parent.empty() ? nullptr : parent.c_str(), e.change()));
    });
}

// Parts, then bones, then sockets that hang from it.
void MeshWorkspace::draw_below(Tree& tree, const std::string& id, int depth) {
    for (std::size_t i = 0; i < tree.s->parts.size(); ++i) {
        if (tree.s->parts[i].parent == id) draw_part_node(tree, i, depth);
    }
    for (std::size_t i = 0; i < tree.s->bones.size(); ++i) {
        if (tree.s->bones[i].parent == id) draw_bone_node(tree, i, depth);
    }
}

void MeshWorkspace::draw_part_node(Tree& tree, std::size_t place, int depth) {
    OpenMesh& m = tree.m;
    const MeshState::Part& p = tree.s->parts[place];
    if (tree.gone() || !tree.drawn.insert(p.id).second) return;
    const float indent = points(12) * static_cast<float>(depth);
    const auto part = static_cast<std::int32_t>(place);
    ImGui::PushID(p.id.c_str());
    if (depth > 0) ImGui::Indent(indent);
    draw_choice(m.chosen(p.id));

    if (!p.visible) ImGui::PushStyleColor(ImGuiCol_Text, kHidden);
    if (ImGui::SmallButton(p.visible ? " o " : " - ")) {
        edit(m, p.visible ? "Hide Part" : "Show Part", [&](MeshDocument::Edit& e) { e.check(med_part_show(e.model(), part, p.visible ? 0 : 1, e.change())); });
    }
    if (!p.visible) ImGui::PopStyleColor();
    ImGui::SameLine();
    ImVec4 lock = p.locked ? tone(Tone::warning) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    if (!p.locked) lock.w = 0.4f;
    ImGui::PushStyleColor(ImGuiCol_Text, lock);
    if (ImGui::SmallButton(p.locked ? " L " : " U ")) {
        edit(m, p.locked ? "Unlock Part" : "Lock Part", [&](MeshDocument::Edit& e) { e.check(med_part_lock(e.model(), part, p.locked ? 0 : 1)); });
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();

    if (renaming_ == p.id) {
        draw_rename(m, part);
    } else {
        if (!p.visible) ImGui::PushStyleColor(ImGuiCol_Text, kHidden);
        const bool pressed = ImGui::Selectable(p.name.c_str(), m.chosen(p.id));
        if (!p.visible) ImGui::PopStyleColor();
        if (pressed && !ImGui::GetDragDropPayload()) {
            m.choose_part(p.id, ImGui::GetIO().KeyCtrl);
            toggle_pane(Pane::part_transform);
        }
        const bool f2 = !m.parts.empty() && m.parts.back() == p.id && ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_F2, false);
        if (f2 || (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))) start_rename(p.id, p.name);
        drag(kPartPayload, p.id, p.name);
        if (ImGui::BeginDragDropTarget()) {
            if (const std::string id = dropped(kPartPayload); !id.empty()) attach_part(m, id, p.id);
            if (const std::string id = dropped(kBonePayload); !id.empty()) m.attempt([&] { attach_bone(m, id, p.id); });
            ImGui::EndDragDropTarget();
        }
        draw_part_menu(m, *tree.s, place);
    }
    if (depth > 0) ImGui::Unindent(indent);

    draw_below(tree, p.id, depth + 1);
    for (std::size_t i = 0; i < tree.s->sockets.size(); ++i) {
        if (tree.s->sockets[i].part == p.id) draw_socket_node(tree, i, depth + 1);
    }
    ImGui::PopID();
}

void MeshWorkspace::draw_rename(OpenMesh& m, std::int32_t part) {
    if (std::exchange(rename_starts_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    const bool enter = ImGui::InputText("##rename", &name_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool left = !enter && ImGui::IsItemDeactivated();  // somebody clicked elsewhere, or Escape
    if (enter && !name_.empty()) {
        edit(m, "Rename Part", [&](MeshDocument::Edit& e) { e.check(med_part_rename(e.model(), part, name_.c_str())); });
    }
    if (enter || left) renaming_.clear();
}

void MeshWorkspace::draw_part_menu(OpenMesh& m, const MeshState& s, std::size_t place) {
    if (!ImGui::BeginPopupContextItem()) return;
    const MeshState::Part& p = s.parts[place];
    // On several when it is one of those that are chosen.
    const std::vector<std::int32_t> places = m.chosen(p.id) ? m.part_places() : std::vector{static_cast<std::int32_t>(place)};
    const bool several = places.size() > 1;
    if (ImGui::MenuItem("Duplicate")) {
        std::vector<std::string> copies;
        const bool done = edit(m, several ? "Duplicate Parts" : "Duplicate Part", [&](MeshDocument::Edit& e) {
            for (const std::int32_t from : places) {
                copies.push_back(e.new_id());
                e.check(med_part_duplicate(e.model(), from, copies.back().c_str(), e.change()));
            }
        });
        if (done && m.chosen(p.id)) m.parts = copies;
    }
    if (!p.parent.empty() && ImGui::MenuItem("Detach to root")) attach_part(m, p.id, "");
    if (s.parts.size() > places.size()) {
        if (ImGui::MenuItem("Delete")) remove_parts(m, places);
    } else {
        ImGui::TextDisabled("Cannot delete last part");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Rename")) start_rename(p.id, p.name);
    if (ImGui::MenuItem("Merge", nullptr, false, several)) {
        std::string id;
        const bool done = edit(m, "Merge Parts", [&](MeshDocument::Edit& e) {
            id = e.new_id();
            e.check(med_parts_merge(e.model(), places.data(), static_cast<std::int32_t>(places.size()), id.c_str(), "Merged", e.change()));
        });
        if (done) m.choose_part(id, false);
    }
    const auto show = [&](const char* label, const auto& visible) {
        edit(m, label, [&](MeshDocument::Edit& e) {
            for (std::size_t i = 0; i < s.parts.size(); ++i) {
                if (s.parts[i].visible != visible(i)) e.check(med_part_show(e.model(), static_cast<std::int32_t>(i), visible(i) ? 1 : 0, e.change()));
            }
        });
    };
    if (ImGui::MenuItem("Show Only This")) show("Show Only This", [&](std::size_t i) { return i == place; });
    if (ImGui::MenuItem("Show All")) show("Show All", [](std::size_t) { return true; });
    ImGui::EndPopup();
}

void MeshWorkspace::draw_bone_node(Tree& tree, std::size_t place, int depth) {
    OpenMesh& m = tree.m;
    const MeshState::Bone& b = tree.s->bones[place];
    if (tree.gone() || !tree.drawn.insert(b.id).second) return;
    const float indent = points(12) * static_cast<float>(depth);
    ImGui::PushID(b.id.c_str());
    if (depth > 0) ImGui::Indent(indent);
    draw_choice(m.bone == b.id);
    ImGui::PushStyleColor(ImGuiCol_Text, kBone);
    ImGui::SmallButton(" * ");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Selectable(b.name.c_str(), m.bone == b.id) && !ImGui::GetDragDropPayload()) m.choose_bone(b.id);
    drag(kBonePayload, b.id, b.name);
    if (ImGui::BeginDragDropTarget()) {
        if (const std::string id = dropped(kBonePayload); !id.empty() && id != b.id) m.attempt([&] { attach_bone(m, id, b.id); });
        if (const std::string id = dropped(kPartPayload); !id.empty()) m.attempt([&] { bind_part(m, b.id, id); });
        ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem()) {
        if (!b.parent.empty() && ImGui::MenuItem("Detach to root")) m.attempt([&] { attach_bone(m, b.id, ""); });
        if (ImGui::MenuItem("Delete")) m.attempt([&] { remove_bone(m, b.id); });
        ImGui::EndPopup();
    }
    if (depth > 0) ImGui::Unindent(indent);
    draw_below(tree, b.id, depth + 1);
    ImGui::PopID();
}

// ---- Sockets -------------------------------------------------------------------------------------------------------------------------------

namespace {

void draw_socket_sign() {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
    ImGui::SmallButton(" <> ");
    ImGui::PopStyleColor();
    ImGui::SameLine();
}

const std::string& host_of(const MeshState::Socket& s, const std::string& none) {
    return s.part.empty() ? none : s.part_name.empty() ? s.part : s.part_name;
}

}  // namespace

// A model put at the socket, to look at while it is moved. Nothing of it is saved.
void MeshWorkspace::draw_test_items(OpenMesh& m, const std::string& socket) {
    if (pick_model && ImGui::MenuItem("Test Model...")) {
        std::weak_ptr<Savable> open;
        for (const auto& d : documents_.all()) {
            if (d.get() == &m) open = d;
        }
        pick_model([open, socket](const fs::path& file, ModelAsset asset) {
            if (const auto still = std::static_pointer_cast<OpenMesh>(open.lock())) {
                still->tests[socket] = std::make_shared<OpenMesh::Test>(to_utf8(file.filename()), std::move(asset));
            }
        });
    }
    if (const auto test = m.tests.find(socket); test != m.tests.end() && ImGui::MenuItem(("Clear Test (" + test->second->label + ")").c_str())) m.tests.erase(test);
}

void MeshWorkspace::draw_socket_node(Tree& tree, std::size_t place, int depth) {
    OpenMesh& m = tree.m;
    const MeshState::Socket& k = tree.s->sockets[place];
    if (tree.gone() || !tree.drawn.insert(k.id).second) return;
    const float indent = points(12) * static_cast<float>(depth);
    ImGui::PushID(k.id.c_str());
    if (depth > 0) ImGui::Indent(indent);
    draw_choice(m.socket == k.id);
    draw_socket_sign();
    if (ImGui::Selectable(k.name.c_str(), m.socket == k.id)) m.choose_socket(k.id);
    if (ImGui::BeginPopupContextItem()) {
        draw_test_items(m, k.id);
        if (ImGui::MenuItem("Copy ID")) ImGui::SetClipboardText(k.id.c_str());
        if (ImGui::MenuItem("Delete")) m.attempt([&] { remove_socket(m, k.id); });
        ImGui::EndPopup();
    }
    if (depth > 0) ImGui::Unindent(indent);
    ImGui::PopID();
}

void MeshWorkspace::draw_socket_list(OpenMesh& m) {
    const auto s = m.state();
    const std::string title = "Sockets (" + std::to_string(s->sockets.size()) + ")###sockets";  // open or shut whatever their number
    if (!ImGui::CollapsingHeader(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (s->sockets.empty()) {
        ImGui::TextDisabled("No sockets - add one from the hierarchy's");
        ImGui::TextDisabled("\"+ Socket\" button or a selected face.");
        return;
    }
    ImGui::PushID("list");  // the tree has the same ones
    for (const MeshState::Socket& k : s->sockets) {
        ImGui::PushID(k.id.c_str());
        draw_socket_sign();
        if (ImGui::Selectable(k.name.c_str(), m.socket == k.id)) m.choose_socket(k.id);
        const bool hovered = ImGui::IsItemHovered();
        ImGui::OpenPopupOnItemClick("##socket_row_ctx");
        ImGui::SameLine();  // beside the name, though all of the row can be pressed
        ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        dim.w = 0.8f;
        ImGui::TextColored(dim, "%s  #%s", host_of(k, "(root)").c_str(), k.id.substr(0, k.id.find('-')).c_str());
        if (hovered) ImGui::SetTooltip("id: %s\nRight-click for actions", k.id.c_str());
        if (ImGui::BeginPopup("##socket_row_ctx")) {
            ImGui::TextDisabled("%s", k.name.c_str());
            ImGui::Separator();
            draw_test_items(m, k.id);
            ImGui::Separator();
            if (ImGui::MenuItem("Copy ID")) ImGui::SetClipboardText(k.id.c_str());
            if (ImGui::MenuItem("Copy Name")) ImGui::SetClipboardText(k.name.c_str());
            ImGui::Separator();
            if (ImGui::MenuItem("Delete")) m.attempt([&] { remove_socket(m, k.id); });
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}

// ---- What is chosen -------------------------------------------------------------------------------------------------------------------------

// The name of what is inspected: what somebody types until they leave the field, else what it is called. True when it is another name now.
bool MeshWorkspace::draw_name(const std::string& id, const std::string& name) {
    if (inspected_ != id || !typing_name_) typed_name_ = name;
    inspected_ = id;
    const bool changed = ImGui::InputText("Name", &typed_name_);
    typing_name_ = ImGui::IsItemActive();
    return changed && !trimmed(typed_name_).empty() && trimmed(typed_name_) != name;
}

void MeshWorkspace::draw_bone_inspector(OpenMesh& m) {
    panel_heading("Bone Inspector");
    ImGui::Spacing();
    const auto s = m.state();
    const int place = m.bone.empty() ? -1 : s->bone(m.bone);
    if (place < 0) {
        ImGui::TextDisabled("Select a bone in the hierarchy");
        return;
    }
    MeshState::Bone b = s->bones[static_cast<std::size_t>(place)];
    const auto change = [&](const char* label) { m.attempt([&] { change_bone(m, b, label, std::string(label) + b.id); }); };
    if (draw_name(b.id, b.name)) {
        b.name = trimmed(typed_name_);
        change("Rename Bone");
    }
    ImGui::Spacing();
    if (axes_group("Origin", b.placed.data(), 0.05f, "%.3f")) change("Move Bone Origin");
    ImGui::Spacing();
    if (axes_group("Position", b.placed.data() + 3, 0.05f, "%.3f")) change("Move Bone");
    ImGui::Spacing();
    if (axes_group("Rotation", b.placed.data() + 6, 0.5f, "%.1f")) change("Turn Bone");
    ImGui::Spacing();
    if (axes_group("Endpoint", b.placed.data() + 9, 0.05f, "%.3f")) change("Move Bone Endpoint");
    ImGui::Spacing();
    const int parent = s->bone(b.parent);
    ImGui::TextDisabled("Parent: %s", b.parent.empty() ? "(root)" : parent >= 0 ? s->bones[static_cast<std::size_t>(parent)].name.c_str() : "<part>");
}

void MeshWorkspace::draw_socket_inspector(OpenMesh& m) {
    panel_heading("Socket Inspector");
    ImGui::Spacing();
    const auto s = m.state();
    const int place = s->socket(m.socket);
    if (place < 0) {
        ImGui::TextDisabled("Select a socket in the hierarchy");
        return;
    }
    MeshState::Socket k = s->sockets[static_cast<std::size_t>(place)];
    const auto change = [&](const char* label, bool one = false) { m.attempt([&] { change_socket(m, k, label, one ? "" : std::string(label) + k.id); }); };
    if (draw_name(k.id, k.name)) {
        k.name = trimmed(typed_name_);
        change("Rename Socket");
    }
    ImGui::Spacing();
    if (ImGui::BeginCombo("Parent Part", host_of(k, "(model root)").c_str())) {
        if (ImGui::Selectable("(model root)", k.part.empty())) {
            k.part = k.part_name = "";
            change("Attach Socket", true);
        }
        for (const MeshState::Part& p : s->parts) {
            ImGui::PushID(p.id.c_str());
            if (ImGui::Selectable(p.name.c_str(), p.id == k.part)) {
                k.part = p.id;
                k.part_name = p.name;
                change("Attach Socket", true);
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::Spacing();
    if (axes_group("Position", k.placed.data(), 0.05f, "%.3f")) change("Move Socket");
    ImGui::Spacing();
    if (axes_group("Rotation", k.placed.data() + 3, 0.5f, "%.1f")) change("Turn Socket");
    ImGui::Spacing();
    // Of what is put there, not of the mark.
    if (axes_group("Scale", k.placed.data() + 6, 0.02f, "%.3f")) change("Resize Socket");
    ImGui::Spacing();
    ImGui::TextDisabled("ID: %s", k.id.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(k.id.c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy the socket's UUID to the clipboard");
}

// ---- Over the view ---------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::toggle_pane(Pane pane) {
    pane_ = pane_ == pane ? Pane::none : pane;
    if (pane_ == Pane::add_part) shape_ = 0, part_name_.clear();
    if (pane_ == Pane::add_bone) bone_name_.clear();
}

void MeshWorkspace::draw_part_transform_pane(OpenMesh& m) {
    const auto s = m.state();
    const int place = m.parts.empty() ? -1 : s->part(m.parts.back());
    if (place < 0) {
        ImGui::TextDisabled("No part selected");
        return;
    }
    const MeshState::Part& p = s->parts[static_cast<std::size_t>(place)];
    if (p.locked) {
        ImGui::TextColored(tone(Tone::warning), "Locked");
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    }
    auto placed = p.placed;
    const auto change = [&](const char* label, bool one = false) {
        if (p.locked || !std::ranges::all_of(placed, [](float f) { return std::isfinite(f); })) return;
        edit(m, label, [&](MeshDocument::Edit& e) { e.check(med_parts_transform(e.model(), &place, placed.data(), 1, e.change())); },
             one ? "" : std::string(label) + p.id);
    };
    const auto gap = [](int times) {
        for (int i = 0; i < times; ++i) ImGui::Spacing();
    };
    if (axes_group("Position", placed.data() + 3, 0.01f, "%.3f")) change("Move Part");
    gap(2);
    if (axes_group("Rotation", placed.data() + 6, 0.5f, "%.1f")) change("Turn Part");
    gap(2);
    if (axes_group("Scale", placed.data() + 9, 0.01f, "%.3f")) change("Resize Part");
    gap(3);
    ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    for (const auto& [slot, alpha] : {std::pair{ImGuiCol_Button, 0.15f}, {ImGuiCol_ButtonHovered, 0.30f}, {ImGuiCol_ButtonActive, 0.45f}}) {
        dim.w = alpha;
        ImGui::PushStyleColor(slot, dim);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(3));
    if (ImGui::Button("Reset", {-1, 0})) {
        std::fill(placed.begin() + 3, placed.begin() + 9, 0.f);
        std::fill(placed.begin() + 9, placed.end(), 1.f);
        change("Reset Part", true);
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    gap(3);
    if (axes_group("Pivot", placed.data(), 0.01f, "%.3f")) change("Move Pivot");
}

void MeshWorkspace::draw_add_bone_pane(OpenMesh& m) {
    hint("Creates a root bone. Drag the new bone onto a part or bone in the hierarchy to reparent it.");
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::TextDisabled("Name");
    ImGui::Spacing();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##add_bone_name", &bone_name_);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Leave blank to auto-name");
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(4));
    const bool add = primary_button("Add Bone", {-1, points(30)});
    ImGui::PopStyleVar();
    if (!add || working()) return;
    m.attempt([&] { m.choose_bone(add_bone(m, trimmed(bone_name_))); });
    pane_ = Pane::none;
}

}  // namespace mason::editor
