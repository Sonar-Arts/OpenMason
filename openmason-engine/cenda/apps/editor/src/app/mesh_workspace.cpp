#include "app/mesh_workspace.hpp"

#include "app/cards.hpp"
#include "app/document_tabs.hpp"
#include "app/toolbar.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>

namespace mason::editor {

namespace {

constexpr const char *kView = "Model Editor###model.view", *kRigging = "Rigging###model.rigging", *kProperties = "Model Properties###model.properties",
                     *kFiles = "Project Browser###model.browser", *kAssistant = "Assistant###model.assistant";


Transform transform_of(const std::array<float, 12>& p) { return {{p[3], p[4], p[5]}, {p[6], p[7], p[8]}, {p[9], p[10], p[11]}}; }

// The box around some of the faces' corners, in the space of the model. False when there are none.
bool box_of(const OpenMesh& m, const std::function<bool(int face)>& wanted, Vec3& low, Vec3& high) {
    const auto xyz = m.derived<float>(CO_MESH_A_CORNER_POSITIONS);
    const auto slots = m.derived<std::int32_t>(CO_MESH_A_CORNER_FACES), ids = m.derived<std::int32_t>(CO_MESH_A_FACE_IDS);
    bool any = false;
    for (std::size_t c = 0; c < slots.size(); ++c) {
        if (!wanted(ids[static_cast<std::size_t>(slots[c])])) continue;
        for (std::size_t k = 0; k < 3; ++k) {
            low[k] = any ? std::min(low[k], xyz[c * 3 + k]) : xyz[c * 3 + k];
            high[k] = any ? std::max(high[k], xyz[c * 3 + k]) : xyz[c * 3 + k];
        }
        any = true;
    }
    return any;
}

}  // namespace

// ---- An open model -------------------------------------------------------------------------------------------------------------------

void OpenMesh::choose_part(const std::string& id, bool more) {
    const bool was = chosen(id);
    if (!more) bone.clear();
    socket.clear();
    if (!more) parts.clear();
    else std::erase(parts, id);
    if (!more || !was) parts.push_back(id);
}

void OpenMesh::choose_bone(const std::string& id) {
    choose_nothing();
    bone = id;
}

void OpenMesh::choose_socket(const std::string& id) {
    choose_nothing();
    socket = id;
}

void OpenMesh::forget_gone() {
    const auto s = state();
    std::erase_if(parts, [&](const std::string& id) { return s->part(id) < 0; });
    if (s->bone(bone) < 0) bone.clear();
    if (s->socket(socket) < 0) socket.clear();
    if (s->key(key) < 0) key.clear();
    if (s->group(group) < 0) group.clear();
    preview.keep(*s);
    std::erase_if(tests, [&](const auto& test) { return s->socket(test.first) < 0; });
}

bool OpenMesh::attempt(const std::function<void()>& what) {
    error.clear();
    note.clear();
    try {
        what();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

std::vector<std::int32_t> OpenMesh::part_places() const {
    std::vector<std::int32_t> out;
    const auto s = state();
    for (const std::string& id : parts) {
        if (const int p = s->part(id); p >= 0) out.push_back(p);
    }
    return out;
}

Mat4 OpenMesh::placed() const {
    const auto& p = file().placed;
    return matrix_of({{p[0], p[1], p[2]}, {p[3], p[4], p[5]}, {p[6], p[7], p[8]}});
}

// ---- Files --------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::create() {
    std::string error;
    if (!create("New Model", blank_model("New Model"), false, &error) && say) say(error);
}

void MeshWorkspace::create_default() {
    if (!documents_.all().empty()) return;
    const int asking = asking_;
    create();
    asking_ = asking;  // it is there, and nobody asked for it
    if (!documents_.all().empty()) default_ = documents_.all().back();
}

void MeshWorkspace::drop_default() {
    const auto untouched = std::static_pointer_cast<OpenMesh>(default_.lock());
    default_.reset();
    if (untouched && untouched->path().empty() && !untouched->unsaved() && !untouched->history().can_undo() && !untouched->history().can_redo()) {
        documents_.close(untouched.get());
    }
}

bool MeshWorkspace::create(const std::string& name, std::string_view omo, bool only_copy, std::string* error) {
    try {
        auto made = std::make_shared<OpenMesh>(name, omo);
        if (const OpenMesh* before = active()) made->camera = before->camera;  // one looks on from where one was, as in the Java editor
        drop_default();
        documents_.add(std::move(made));
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    if (only_copy) active()->lose_file();
    bring_forward(Center::model);
    return true;
}

bool MeshWorkspace::open_file(const fs::path& file, std::string* error) {
    if (lower(to_utf8(file.extension())) == SceneDocument::kExtension) {
        if (!scenes_.open_file(file, error)) return false;
        bring_forward(Center::scene);
        const auto recorded = session_.file().scene();
        if (!recorded || session_.resolve(recorded->file) != normalized(file)) session_.mark_dirty();
        return true;
    }
    if (const Document* open = documents_.find(file)) return documents_.activate(open), bring_forward(Center::model), true;
    try {
        auto opened = std::make_shared<OpenMesh>(file);
        if (const OpenMesh* before = active()) opened->camera = before->camera;
        drop_default();
        documents_.add(std::move(opened));
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    OpenMesh& m = *active();
    if (!m.file().lost.empty()) {
        m.error = "These parts of the file cannot be read, and a save leaves them out:";
        for (const std::string& name : m.file().lost) m.error += " " + name;
    }
    bring_forward(Center::model);
    if (session_.resolve(session_.file().model()) != normalized(file)) session_.mark_dirty();  // the project remembers it
    return true;
}

void MeshWorkspace::save_session(ProjectSession& project) {
    ProjectFile& f = project.file();
    // The viewer has a grid and textures of its own: only what was changed here is ours to write.
    ViewportState view = f.viewport();
    if (options_.grid != stored_.grid) view.grid = options_.grid;
    if (options_.unrendered != stored_.unrendered) view.unrendered = options_.unrendered;
    view.axes = options_.axes;
    view.gizmo = shows_gizmo_;
    view.snap = snaps_;
    view.snap_increment = snap_step_;
    f.set_viewport(view);
    f.set_panels(shown_);
    stored_.grid = options_.grid;
    stored_.unrendered = options_.unrendered;
    const OpenScene* const s = scenes_.active();
    f.set_scene({s && !s->path().empty() ? project.relative(s->path()) : "", tab_ == Center::scene ? "SCENE_VIEWER" : "MODEL_EDITOR"});
    const OpenMesh* m = active();
    if (!m || m->path().empty()) return;
    const Camera& c = m->camera;
    f.set_camera({c.mode() == Camera::Mode::walk ? "FIRST_PERSON" : "ARCBALL", c.distance(), c.pitch(), c.yaw(), c.fov()});
    f.set_model(project.relative(m->path()), to_utf8(m->path().stem()));
}

void MeshWorkspace::restore_session(const ProjectSession& project) {
    scenes_.create_default();
    if (!project.is_open()) return create_default();
    const auto scene = project.file().scene();
    if (scene && !scene->file.empty()) {
        std::string error;
        const fs::path file = project.resolve(scene->file);
        if (!scenes_.open_file(file, &error)) log_warning("The project's scene {} is not open: {}", to_utf8(file), error);
    }
    const int asking = asking_;
    restore_model(project);
    // A project from before scenes were recorded says nothing: the tabs stay as they are.
    if (scene) bring_forward(scene->center_tab == "SCENE_VIEWER" ? Center::scene : Center::model);
    else asking_ = asking;
}

void MeshWorkspace::restore_model(const ProjectSession& project) {
    stored_ = project.file().viewport();
    options_.grid = stored_.grid;
    options_.unrendered = stored_.unrendered;
    options_.axes = stored_.axes;
    shown_ = project.file().panels();
    shows_gizmo_ = stored_.gizmo;
    snaps_ = stored_.snap;
    snap_step_ = stored_.snap_increment;
    const fs::path model = project.resolve(project.file().model());
    if (lower(to_utf8(model.extension())) != MeshDocument::kExtension || !open_file(model, nullptr)) return create_default();
    const CameraState c = project.file().camera();
    Camera& camera = active()->camera;
    camera.set_mode(c.mode == "FIRST_PERSON" ? Camera::Mode::walk : Camera::Mode::orbit);
    camera.set(c.distance, c.pitch, c.yaw, c.fov);
}

// ---- Edits -------------------------------------------------------------------------------------------------------------------------

bool MeshWorkspace::edit(OpenMesh& m, const std::string& label, const MeshDocument::What& what, const std::string& merge_key) {
    return attempt(m, [&] { m.edit(label, what, merge_key); });
}

void MeshWorkspace::set_mode(MeshMode mode) {
    OpenMesh* const m = active();
    if (!m || m->busy()) return;
    if (m->tool) m->tool->cancel();
    m->tool.reset();
    m->boxing = false;
    m->box_from.reset();
    m->selection.set_mode(mode);
}

void MeshWorkspace::next_mode() {
    if (const OpenMesh* m = active()) set_mode(static_cast<MeshMode>((static_cast<int>(m->selection.mode()) + 1) % 4));
}

void MeshWorkspace::start(Tool tool) {
    OpenMesh* const m = active();
    if (!m || m->selection.mode() == MeshMode::none) return;
    constexpr const char* names[] = {"Grab", "Scale", "Inset", "Extrude", "Knife"};
    const char* const name = names[static_cast<int>(tool)];
    if (m->tool) {
        const bool same = std::string_view(m->tool->name()) == name;
        if (same && tool != Tool::knife) {
            attempt(*m, [&] {
                if (m->tool->confirm(input(*m))) finish_tool(*m);
            });
            return;
        }
        m->tool->cancel();
        m->tool.reset();
        if (same) return;
    }
    if (m->busy()) return;
    attempt(*m, [&] {
        const MeshTool::Input in = input(*m);
        const bool faces = m->selection.mode() == MeshMode::faces;
        switch (tool) {
            case Tool::grab: m->tool = grab_tool(*m, m->selection.vertices(*m), !faces, in); break;
            case Tool::scale: m->tool = scale_tool(*m, m->selection.vertices(*m), in); break;
            case Tool::inset: m->tool = faces ? inset_tool(*m, m->selection.chosen(), in) : nullptr; break;
            case Tool::extrude: m->tool = faces ? extrude_tool(*m, m->selection.chosen(), in) : nullptr; break;
            case Tool::knife: m->tool = m->selection.mode() == MeshMode::edges ? knife_tool(*m) : nullptr; break;
        }
    });
    if (!m->tool && m->error.empty()) m->note = std::string(name) + (tool == Tool::knife ? " cuts from edge to edge: edge mode" : ": nothing is chosen for it");
}

void MeshWorkspace::finish_tool(OpenMesh& m) {
    const std::vector<std::int32_t> faces = std::move(m.tool->chosen);
    m.tool.reset();
    m.selection.follow(m);
    if (m.selection.mode() == MeshMode::faces && !faces.empty()) m.selection.choose(m, faces);
}

void MeshWorkspace::start_box() {
    OpenMesh* const m = active();
    if (m && m->selection.mode() != MeshMode::none && !working()) m->boxing = true;
}

void MeshWorkspace::split_chosen_edges() {
    OpenMesh* const m = active();
    if (!m || working() || m->selection.mode() != MeshMode::edges) return;
    std::vector<EdgeEnds> edges = m->selection.edge_ends();
    if (edges.empty() && under_.edge) {
        const auto ends = m->derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
        const auto e = static_cast<std::size_t>(under_.edge.id) * 2;
        if (e + 1 < ends.size()) edges.push_back({ends[e], ends[e + 1]});
    }
    if (!edges.empty()) attempt(*m, [&] { split_edges(*m, edges); });
}

void MeshWorkspace::join_chosen() {
    OpenMesh* const m = active();
    if (!m || working() || m->selection.mode() != MeshMode::vertices || m->selection.chosen().size() != 2) return;
    attempt(*m, [&] {
        if (!join_vertices(*m, m->selection.chosen()[0], m->selection.chosen()[1])) m->note = "No face has both of them, or they are joined already";
    });
}

void MeshWorkspace::make_face_of_chosen() {
    OpenMesh* const m = active();
    if (!m || working() || m->selection.mode() != MeshMode::vertices || m->selection.chosen().size() < 3) return;
    attempt(*m, [&] { make_face(*m, m->selection.chosen()); });
}

void MeshWorkspace::delete_chosen() {
    OpenMesh* const m = active();
    if (!m || working()) return;
    if (m->selection.mode() == MeshMode::faces) {
        if (!m->selection.empty()) attempt(*m, [&] { delete_faces(*m, m->selection.chosen()); });
        return;
    }
    if (m->selection.mode() == MeshMode::none) delete_parts();
}

void MeshWorkspace::delete_parts() {
    OpenMesh* const m = active();
    if (!m || working() || m->parts.empty()) return;
    remove_parts(*m, m->part_places());
}

void MeshWorkspace::remove_parts(OpenMesh& m, std::vector<std::int32_t> places) {
    if (places.size() >= m.state()->parts.size()) {
        m.error = "A model keeps at least one part";
        return;
    }
    std::ranges::sort(places, std::greater());
    edit(m, places.size() == 1 ? "Delete Part" : "Delete Parts", [&](MeshDocument::Edit& e) {
        for (const std::int32_t p : places) e.check(med_part_remove(e.model(), p, e.change()));
    });
}

void MeshWorkspace::merge_chosen(MergeAt where) {
    OpenMesh* const m = active();
    if (!m || working() || m->selection.mode() != MeshMode::vertices || m->selection.chosen().size() < 2) return;
    attempt(*m, [&] { merge_vertices(*m, m->selection.chosen(), where); });
}

void MeshWorkspace::choose_all() {
    OpenMesh* const m = active();
    if (!m || working()) return;
    if (m->selection.mode() != MeshMode::none) return m->selection.choose_all(*m);
    m->choose_nothing();
    for (const MeshState::Part& p : m->state()->parts) m->parts.push_back(p.id);
}

void MeshWorkspace::choose_loop(bool ring) {
    OpenMesh* const m = active();
    if (m && !working() && under_.edge) m->selection.choose_loop(*m, under_.edge.id, under_.face.id, ring, true);
}

void MeshWorkspace::toggle_snap() { snaps_ = !snaps_; }

void MeshWorkspace::toggle_walk() {
    if (OpenMesh* m = active()) m->camera.set_mode(m->camera.mode() == Camera::Mode::walk ? Camera::Mode::orbit : Camera::Mode::walk);
}

float MeshWorkspace::snap() const { return snaps_ ? snap_step_ : 0; }

bool MeshWorkspace::keeps(const KeyChord& key) const { return center_ == Center::scene ? scenes_.keeps(key) : panel_.keeps(key); }

// ---- Layout ------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock;
    const ImGuiID files = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, 0.3f, nullptr, &middle);
    const ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.19f, nullptr, &middle);
    ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.22f, nullptr, &middle);
    const ImGuiID below = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.55f, nullptr, &right);
    ImGui::DockBuilderDockWindow(kProperties, left);
    ImGui::DockBuilderDockWindow(kRigging, left);
    Workspaces::dock_tabs(middle, {kView, SceneViewer::kView});
    Workspaces::dock_tabs(right, {SceneViewer::kOutliner, kAssistant});
    ImGui::DockBuilderDockWindow(SceneViewer::kInspector, below);
    ImGui::DockBuilderDockWindow(kFiles, files);
    // What a project says of the tab in front counts for more than a new arrangement.
    if (asking_ == 0) bring_forward(Center::scene);
}

std::vector<std::string> MeshWorkspace::panels() const {
    return {kView, kProperties, kRigging, kFiles, SceneViewer::kView, SceneViewer::kOutliner, SceneViewer::kInspector, kAssistant};
}

void MeshWorkspace::bring_forward(Center which) {
    wanted_ = which;
    asking_ = 3;
    if (which == Center::scene) scenes_.shown().viewer = true;
}

// Which one is in front is what somebody has the focus in; else, when only one of them is to be seen, that; else what it was.
void MeshWorkspace::note_center(bool model_visible, bool model_focused) {
    const Center before = tab_;
    if (scenes_.focused()) tab_ = Center::scene;
    else if (model_focused) tab_ = Center::model;
    else if (scenes_.visible() != model_visible) tab_ = scenes_.visible() ? Center::scene : Center::model;
    if (tab_ != before || scenes_.focused() || model_focused) center_ = tab_;
    // Somebody who presses something in a panel at the side works on what that is for. The focus says less: a panel that appears has it.
    if (const ImGuiWindow* const under = GImGui->HoveredWindow; under && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        const auto is = [&](const char* panel) { return under->RootWindow == ImGui::FindWindowByName(panel); };
        if (is(SceneViewer::kOutliner) || is(SceneViewer::kInspector)) center_ = Center::scene;
        if (is(kProperties) || is(kRigging)) center_ = Center::model;
    }
    if (asking_ == 0) return;
    --asking_;
    const char* const window = wanted_ == Center::scene ? SceneViewer::kView : kView;
    if (!ImGui::FindWindowByName(window)) return;
    ImGui::SetWindowFocus(window);
    center_ = tab_ = wanted_;
}

std::vector<JavaPanel> MeshWorkspace::java_panels() const {
    return {{"Model Editor", kView},
            {"Scene Viewer", SceneViewer::kView},
            {"Model Properties", kProperties},
            {"Project Browser", kFiles},
            {"Rigging", kRigging},
            {"Scene Outliner", SceneViewer::kOutliner},
            {"Scene Inspector", SceneViewer::kInspector},
            {"Assistant", kAssistant}};
}

std::string MeshWorkspace::tip(const std::string& text, const char* command) const {
    const std::string key = key_of ? key_of(command) : "";
    return key.empty() ? text : text + " (" + key + ")";
}

void MeshWorkspace::draw_toolbar() {
    if (center_ == Center::scene) scenes_.draw_tabs();
    else draw_document_tabs(documents_, saving_);
    if (!shown_.toolbar) return;
    OpenMesh* const m = active();
    Toolbar bar(Toolbar::Kind::workspace);
    if (bar.button("Open", tip("Open model file", "file.open")) && on_open) on_open();
    const bool can_save = m && m->unsaved();
    if (bar.button("Save", can_save ? tip("Save current model", "file.save") : "No unsaved changes", !can_save) && !working()) {
        for (const auto& d : documents_.all()) {
            if (d.get() == m) {
                saving_.save({d});
                break;
            }
        }
    }
    bar.divide();
    if (bar.button("Reset", tip("Reset camera to default", "model.reset"))) {
        if (m) m->camera.reset();
        if (say) say("View reset");
    }
    // It has never done more than say so.
    if (bar.button("Fit", tip("Fit model in view", "model.frame")) && say) say("Fitted to view");
    bar.divide();
    if (bar.small_button("+", "Zoom in") && m) m->camera.zoom(1);
    if (bar.small_button("-", "Zoom out") && m) m->camera.zoom(-1);
    if (m && !m->path().empty()) bar.text_at_the_right(to_utf8(m->path()));
}

void MeshWorkspace::toggle_view_alone() {
    const bool show = !shown_.browser && !shown_.properties && !shows_rigging_;
    shown_ = {show, show, show};
    shows_rigging_ = show;
    if (show) shows_assistant_ = true;  // it is not hidden
}

void MeshWorkspace::fit() {
    if (OpenMesh* const m = active()) m->camera.set(m->camera.distance(), -30, 45, m->camera.fov());
}

void MeshWorkspace::reset_view() {
    if (OpenMesh* const m = active()) m->camera.reset();
    look_ = 0;
}

bool MeshWorkspace::gizmo_is_automatic() const { return preferences_.text(pref::kGizmoDisplay, "AUTO_SHOW_ON_SELECT") != "MANUAL_TOGGLE"; }

void MeshWorkspace::toggle_gizmo() { show_gizmo(!shows_gizmo_); }

void MeshWorkspace::show_gizmo(bool on) {
    if (gizmo_is_automatic()) overridden_ = true;
    shows_gizmo_ = on;
}

void MeshWorkspace::follow_choice(const OpenMesh& m) {
    std::vector<std::string> choice = m.parts;
    for (const std::string* one : {&m.bone, &m.socket}) {
        if (!one->empty()) choice.push_back(*one);
    }
    if (seen_ == &m && seen_choice_ == choice) return;
    seen_ = &m;
    if (gizmo_is_automatic() && !overridden_) shows_gizmo_ = !choice.empty();
    seen_choice_ = std::move(choice);
    overridden_ = false;
}

void MeshWorkspace::draw_panels(float seconds, bool shown) {
    const auto kept = documents_.all();  // the project panel may close the untouched model by opening another
    OpenMesh* const m = active();
    if (!shown) return;
    if (m) {
        m->camera.mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
        m->camera.pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
        m->camera.update(seconds);
        m->selection.follow(*m);
        m->forget_gone();
    }
    // The first time, ImGui shows the last one drawn of those in one place.
    bool visible = false, focused = false;
    if (shown_.properties) draw_properties(m);
    if (shows_rigging_) {
        ImGui::SetNextWindowSizeConstraints({points(300), points(200)}, {points(500), points(800)});
        if (ImGui::Begin(kRigging, nullptr, ImGuiWindowFlags_NoScrollbar) && m) {
            ImGui::PushID(m);  // so that what somebody types into belongs to this model
            ImGui::BeginDisabled(m->tool != nullptr);
            draw_rigging(*m);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::End();
    }
    if (shown_.browser) {
        if (ImGui::Begin(kFiles, &shown_.browser, ProjectBrowser::kPanelFlags)) browser_.draw();
        ImGui::End();
    }
    if (draw_assistant) draw_assistant(kAssistant, shows_assistant_);
    if (ImGui::Begin(kView, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        visible = true;
        focused = ImGui::IsWindowFocused();
        if (m) {
            ImGui::PushID(m);
            draw_view(*m);
            ImGui::PopID();
        } else {
            ImGui::BeginChild("##nothing");
            hint("No model is open. Make a new one, open an .omo file, or import a glTF or OBJ model.");
            ImGui::EndChild();
            take_drop();
        }
    }
    ImGui::End();
    if (m && !ImGui::IsAnyItemActive()) m->seal();  // whatever was dragged was let go
    scenes_.draw(seconds);
    note_center(visible, focused);
}

// ---- The view ------------------------------------------------------------------------------------------------------------------------

MeshTool::Input MeshWorkspace::input(const OpenMesh& m) const {
    MeshTool::Input in;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float width = std::max(1.f, view_.size.x), height = std::max(1.f, view_.size.y);
    in.eye = {m.camera.view(), m.camera.projection(width / height), width, height};
    in.placed = m.placed();
    in.x = mouse.x - view_.at.x;
    in.y = mouse.y - view_.at.y;
    in.snap = snap();
    in.edge = under_.edge.id;
    return in;
}

ImVec2 MeshWorkspace::on_screen(const Vec3& p) const {
    const OpenMesh* const m = active();
    if (!m || view_.size.x < 1 || view_.size.y < 1) return {};
    const Eye eye{m->camera.view(), m->camera.projection(view_.size.x / view_.size.y), view_.size.x, view_.size.y};
    const auto on = on_picture(eye, transformed(m->placed(), p));
    return on ? ImVec2{view_.at.x + (*on)[0], view_.at.y + (*on)[1]} : ImVec2{};
}

unsigned MeshWorkspace::kinds(const OpenMesh& m) const {
    switch (m.selection.mode()) {
        case MeshMode::vertices: return kPickFaces | kPickEdges | kPickVertices;
        case MeshMode::edges:
        case MeshMode::faces: return kPickFaces | kPickEdges;
        default: return kPickFaces;
    }
}

namespace {
// The Java editor's directions and names.
struct Look {
    float yaw, pitch;
};
constexpr std::array<const char*, 7> kLookNames{"Perspective", "Orthographic", "Front", "Side", "Top", "Bottom", "Isometric"};
constexpr std::array<std::optional<Look>, 7> kLooks{{{}, {}, Look{0, 0}, Look{90, 0}, Look{0, -90}, Look{0, 90}, Look{45, -30}}};
constexpr std::array<const char*, 3> kPaneNames{"Camera", "Rendering", "Transform"};  // the ones with a button
constexpr std::array<const char*, 2> kRenderModes{"Textured", "Unrendered"};

// Between -180 and 180.
float turned(float degrees) { return std::remainder(degrees, 360.f); }
}  // namespace

void MeshWorkspace::draw_header(OpenMesh& m) {
    Toolbar bar(Toolbar::Kind::view);
    // Parts, vertices, edges or faces: Tab alone goes through them, on purpose. draw_marks says which.
    constexpr std::array<const char*, 3> gizmo_modes{"Move", "Rotate", "Scale"};
    static const std::array<std::string, 3> gizmo_tips{"Move (G)", "Rotate (R)", "Scale (S)"};
    if (const int to = bar.choice(gizmo_modes, static_cast<int>(gizmo_.mode), gizmo_tips); to >= 0 && !working()) gizmo_.mode = static_cast<Gizmo::Mode>(to);
    bar.divide();
    if (bar.combo("##viewmode", kLookNames, look_, "View projection")) {
        if (const auto& to = kLooks[static_cast<std::size_t>(look_)]) m.camera.set(m.camera.distance(), to->pitch, to->yaw, m.camera.fov());
    }
    constexpr std::array<const char*, 2> cameras{"Arcball", "First-Person"};
    int walks = m.camera.mode() == Camera::Mode::walk ? 1 : 0;
    if (bar.combo("##cameramode", cameras, walks, "Camera navigation mode") && (walks == 1) != (m.camera.mode() == Camera::Mode::walk)) toggle_walk();
    int unrendered = options_.unrendered ? 1 : 0;
    if (bar.combo("##rendermode", kRenderModes, unrendered, "Render mode")) options_.unrendered = unrendered == 1;
    bar.divide();
    bar.toggle("Grid", options_.grid, tip("Show Grid", "model.grid"));
    bar.toggle("Axes", options_.axes, tip("Show Axes", "model.axes"));
    bar.toggle("Snap", snaps_, "Snap transforms to the grid");
    bar.toggle("Mesh", shows_edges_, "Show mesh vertices");
    bar.divide();
    if (bar.button("Reset", tip("Reset the view to its default position", "model.reset"))) reset_view();
    if (bar.button("Fit", tip("Fit the model in the viewport", "model.frame"))) fit();

    bar.to_the_right(Toolbar::width_of(kPaneNames));
    for (std::size_t i = 0; i < kPaneNames.size(); ++i) {
        const auto which = static_cast<Pane>(i + 1);
        bool open = pane_ == which;
        if (bar.toggle(kPaneNames[i], open, std::string("Toggle the ") + kPaneNames[i] + " panel")) pane_ = open ? which : Pane::none;
    }
}

void MeshWorkspace::draw_marks(OpenMesh& m) {
    const auto name_of = [](MeshMode mode) {
        switch (mode) {
            case MeshMode::vertices: return "Vertex";
            case MeshMode::edges: return "Edge";
            case MeshMode::faces: return "Face";
            default: return "None";
        }
    };
    ImVec2 at{view_.at.x + points(10), view_.at.y + points(10)};
    const auto mark = [&](const std::string& text, Tone tone) { at.y = pill(at, text, tone) + points(4); };
    mark(std::string("Edit Mode: ") + name_of(m.selection.mode()), Tone::warning);
    if (snaps_) mark("Grid Snap: ON", Tone::success);
    const std::string_view tool = m.tool ? m.tool->name() : "";
    if (tool == "Knife") mark("Knife Tool  |  Esc to cancel", Tone::warning);
    if (tool == "Scale") mark("Scale  |  Click/Enter/S to confirm, Esc to cancel", Tone::warning);
    if (m.boxing) mark("Box Select  |  Drag to select, Esc to cancel", Tone::warning);
    if (tool == "Inset") mark("Inset Faces  |  Move toward face; Click/Enter/I to confirm, Esc to cancel", Tone::warning);
    if (tool == "Extrude") mark("Extrude Faces  |  Drag along normal; Click/Enter/E to confirm, Esc to cancel", Tone::warning);
}

void MeshWorkspace::draw_pane(OpenMesh& m) {
    over_pane_ = false;
    if (pane_ == Pane::none) return;
    const float width = points(pane_ == Pane::add_part ? 280.f : 220.f);
    ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    back.w = 0.96f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, back);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {points(10), points(8)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {points(6), points(5)});
    ImGui::SetCursorScreenPos(view_.at);
    ImGui::BeginChild("##pane", {width, view_.size.y}, ImGuiChildFlags_Borders);
    const Pane shown = pane_;
    std::string title = "Part Transform";
    if (shown == Pane::add_part) title = "Add Part";
    else if (shown == Pane::add_bone) title = "Add Bone";
    else if (shown != Pane::part_transform) title = kPaneNames[static_cast<std::size_t>(shown) - 1];
    else if (!m.parts.empty() && m.state()->part(m.parts.back()) >= 0) title = m.state()->parts[static_cast<std::size_t>(m.state()->part(m.parts.back()))].name;
    ImGui::TextUnformatted(title.c_str());
    draw_pane_close();
    ImGui::Separator();
    ImGui::Spacing();
    if (shown == Pane::camera) draw_camera_pane(m.camera);
    else if (shown == Pane::rendering) draw_rendering_pane();
    else if (shown == Pane::transform) draw_transform_pane();
    else if (shown == Pane::part_transform) draw_part_transform_pane(m);
    else if (shown == Pane::add_bone) draw_add_bone_pane(m);
    else draw_add_part_pane(m);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    over_pane_ = mouse.x >= view_.at.x && mouse.x < view_.at.x + width && mouse.y >= view_.at.y && mouse.y < view_.at.y + view_.size.y;
}

void MeshWorkspace::draw_pane_close() {
    const float side = points(20), half = points(4.5f);
    ImGui::SameLine(ImGui::GetContentRegionMax().x - side + points(4));
    const ImVec2 at = ImGui::GetCursorScreenPos(), middle{at.x + side / 2, at.y + side / 2};
    ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    const auto faint = [&](float alpha) { return ImVec4(text.x, text.y, text.z, alpha); };
    ImGui::PushStyleColor(ImGuiCol_Button, faint(0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, faint(0.12f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, faint(0.2f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
    if (ImGui::Button("##close", {side, side})) pane_ = Pane::none;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    const ImU32 color = ImGui::GetColorU32(ImGui::IsItemHovered() ? ImVec4(1, 0.4f, 0.4f, 1) : faint(0.6f));
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddLine({middle.x - half, middle.y - half}, {middle.x + half, middle.y + half}, color, points(1.4f));
    list->AddLine({middle.x + half, middle.y - half}, {middle.x - half, middle.y + half}, color, points(1.4f));
}

namespace {
void pane_label(const char* text) {
    ImGui::TextDisabled("%s", text);
    ImGui::Spacing();
}
}  // namespace

void MeshWorkspace::draw_camera_pane(Camera& c) {
    float distance = c.distance(), pitch = c.pitch(), yaw = turned(c.yaw()), fov = c.fov();
    bool changed = false;
    const auto slider = [&](const char* name, const char* id, float& v, float low, float high, const char* format, ImGuiSliderFlags flags = 0) {
        ImGui::TextUnformatted(name);
        ImGui::SetNextItemWidth(-1);
        changed |= ImGui::SliderFloat(id, &v, low, high, format, flags);
        ImGui::Spacing();
    };
    pane_label("Position");
    slider("Distance", "##cam_dist", distance, Camera::kMinDistance, Camera::kMaxDistance, "%.2f", ImGuiSliderFlags_Logarithmic);
    slider("Pitch", "##cam_pitch", pitch, -89, 89, "%.1f\xC2\xB0");
    slider("Yaw", "##cam_yaw", yaw, -180, 180, "%.1f\xC2\xB0");
    ImGui::Spacing();
    pane_label("Field of View");
    slider("FOV", "##cam_fov", fov, 30, 120, "%.0f\xC2\xB0");
    if (changed) c.set(distance, pitch, yaw, fov);
    ImGui::Spacing();
    ImGui::Spacing();
    if (ImGui::Button("Reset Camera", {-1, 0})) c.reset();
}

void MeshWorkspace::draw_rendering_pane() {
    pane_label("Render Mode");
    int unrendered = options_.unrendered ? 1 : 0;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##render_mode", &unrendered, kRenderModes.data(), static_cast<int>(kRenderModes.size()))) options_.unrendered = unrendered == 1;
}

void MeshWorkspace::draw_transform_pane() {
    const bool automatic = gizmo_is_automatic();
    ImGui::BeginDisabled(automatic);
    ImGui::Checkbox(automatic ? "Show Gizmo (Auto)" : "Show Gizmo", &shows_gizmo_);
    ImGui::EndDisabled();
    ImGui::Spacing();
    pane_label("Mode");
    constexpr std::array<const char*, 3> names{"Translate", "Rotate", "Scale"}, tips{"Translate (G)", "Rotate (R)", "Scale (S)"};
    const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i > 0) ImGui::SameLine();
        const bool on = static_cast<std::size_t>(gizmo_.mode) == i;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, {accent.x, accent.y, accent.z, 0.6f});
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {accent.x, accent.y, accent.z, 0.78f});
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, {accent.x, accent.y, accent.z, 0.9f});
        }
        if (ImGui::Button(names[i], {width, 0}) && !working()) gizmo_.mode = static_cast<Gizmo::Mode>(i);
        if (on) ImGui::PopStyleColor(3);
        help(tips[i]);
    }
    ImGui::Spacing();
    if (gizmo_.mode == Gizmo::Mode::scale) ImGui::Checkbox("Uniform Scaling", &gizmo_.uniform);
    ImGui::Spacing();
    const char* const text = gizmo_.mode == Gizmo::Mode::move   ? "Drag arrows to move along an axis."
                             : gizmo_.mode == Gizmo::Mode::turn ? "Drag rings to rotate around an axis."
                             : gizmo_.uniform                   ? "Drag any handle to scale uniformly."
                                                                : "Drag handles to scale per axis.";
    ImGui::PushStyleColor(ImGuiCol_Text, {0.5f, 0.5f, 0.5f, 1});
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void MeshWorkspace::take_drop() {
    if (working() || !ImGui::BeginDragDropTarget()) return;
    if (const auto file = accept_asset(takes); file && on_drop) on_drop(file->path);
    ImGui::EndDragDropTarget();
}

void MeshWorkspace::draw_view(OpenMesh& m) {
    follow_choice(m);
    // Chosen in the preferences, for the project that is open too.
    if (const std::string setting = preferences_.text(pref::kSnapStep); setting != snap_setting_) {
        if (std::exchange(snap_setting_, setting) || !session_.is_open()) snap_step_ = static_cast<float>(preferences_.number(pref::kSnapStep, 0.5));
    }
    const auto shown = [this] { return std::tuple(options_.grid, options_.unrendered, options_.axes, shows_gizmo_, snaps_, snap_step_); };
    const auto before = shown();
    draw_header(m);
    ImGui::Separator();
    if (!m.error.empty()) {
        toned_text(Tone::error, m.error);
        if (ImGui::SmallButton("Dismiss")) m.error.clear();
    }
    if (!m.note.empty()) hint(m.note);
    place_gizmo(m);
    const bool gizmo = gizmo_works(m);
    const ViewportPanel::Hold held = hold(m);
    const bool brushing = work_brush(m);
    view_ = panel_.draw(m.camera, [&](int width, int height) { render(m, width, height, ImGui::GetIO().DeltaTime); }, gizmo ? &held : nullptr, nullptr, nullptr,
                        m.tool != nullptr || m.boxing || brushing);
    take_drop();
    finish_gizmo(m);
    draw_marks(m);
    draw_pane(m);
    if (shown() != before) session_.mark_dirty();
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) tools_press_ = m.tool || m.boxing;
    if (m.tool) work_tool(m);
    else if (m.boxing) work_box(m);
    else if (!m.brush.on()) work_mouse(m);
    else marks_.hovered = -1;
}

// Bones and sockets are moved whatever is edited: one is put on a face, and then into place.
bool MeshWorkspace::gizmo_works(const OpenMesh& m) const {
    return shows_gizmo_ && !m.tool && !m.brush.on() && (m.selection.mode() == MeshMode::none || !m.bone.empty() || !m.socket.empty());
}

void MeshWorkspace::render(OpenMesh& m, int width, int height, float seconds) {
    picture_size_ = {width, height};
    const MeshDocument::Changes changes = m.take_changes();
    if (!m.gpu) m.gpu = std::make_unique<EditModel>();
    if (!m.overlay) m.overlay = std::make_unique<MeshOverlay>();
    m.gpu->follow(m, changes);
    m.overlay->follow(m, changes);
    m.gpu->show(m, m.preview);
    if (m.brush.on() && !m.heat) m.heat = std::make_unique<WeightHeat>();
    if (!m.brush.on()) m.heat.reset();
    if (m.heat) m.heat->follow(m, changes, m.brush.joint);
    mark_socketed(m);
    marks_.mode = m.selection.mode();
    marks_.edges = shows_edges_ || marks_.mode != MeshMode::none;
    marks_.chosen = m.selection.chosen();
    marks_.version = m.selection.version();
    marks_.vertex_size = static_cast<float>(preferences_.number(pref::kVertexSize, 5));
    marks_.lines = m.tool ? m.tool->lines : std::vector<std::array<Vec3, 2>>{};
    marks_.points = m.tool ? m.tool->points : std::vector<Vec3>{};
    if (gizmo_works(m)) draw_gizmo(gizmo_, panel_.viewport().shapes());
    std::vector<Scene> scenes(1);
    Scene& scene = scenes[0];
    scene.placed = m.placed();
    scene.edited = m.gpu.get();
    scene.overlay = m.overlay.get();
    scene.marks = &marks_;
    scene.heat = m.heat.get();
    if (m.brush.at) scene.brush = WeightHeat::Brush{*m.brush.at, m.brush.radius};
    std::vector<RigCorner> rig;
    if (shows_bones_) rig = rig_shapes(m, m.socket);
    scene.rig = rig;
    draw_tests(m, scenes);
    ViewOptions options = options_;
    options.seconds = seconds;
    panel_.viewport().render(width, height, m.camera, scenes, options);
}

const Viewport& MeshWorkspace::picture() {
    OpenMesh& m = *active();
    m.selection.follow(m);
    m.forget_gone();
    follow_choice(m);
    place_gizmo(m);
    render(m, picture_size_[0], picture_size_[1], 0);
    return panel_.viewport();
}

// A press on the mesh paints until the button is let go; beside it, or with Alt, the mouse turns the camera as always.
bool MeshWorkspace::work_brush(OpenMesh& m) {
    WeightBrush& brush = m.brush;
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (!down) brush_orbits_ = false;
    if (!brush.on() || m.tool || view_.size.x < 1) return false;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool inside = mouse.x >= view_.at.x && mouse.y >= view_.at.y && mouse.x < view_.at.x + view_.size.x && mouse.y < view_.at.y + view_.size.y && !over_pane_ &&
                        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const bool pressed = inside && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    brush.at.reset();
    if (m.gpu && (inside || brush.painting()) && !brush_orbits_) {
        PickQuery query;
        query.x = (mouse.x - view_.at.x) * view_.scale;
        query.y = (mouse.y - view_.at.y) * view_.scale;
        const std::optional<Picked> seen = pressed ? panel_.viewport().pick(query) : panel_.viewport().hover(query);
        if (const auto back = inverse_affine(m.placed()); back && seen && seen->point) brush.at = transformed(*back, *seen->point);
    }
    attempt(m, [&] {
        if (brush.painting() && !down) brush.release(m);
        else if (brush.painting()) brush.move(m);
        else if (pressed && brush.at && !ImGui::GetIO().KeyAlt && !m.busy()) brush.press(m);
        else if (pressed) brush_orbits_ = true;
    });
    return brush.painting();
}

void MeshWorkspace::draw_tests(OpenMesh& m, std::vector<Scene>& into) {
    const auto s = m.state();
    for (const auto& [id, test] : m.tests) {
        const int place = s->socket(id);
        if (place < 0) continue;
        if (!test->gpu) test->gpu = std::make_unique<GpuModel>(test->asset);
        const auto& p = s->sockets[static_cast<std::size_t>(place)].placed;
        Scene scene;
        scene.asset = &test->asset;
        scene.model = test->gpu.get();
        // As the Java editor shows one whose faces have no material: it does not look for the model's own texture.
        const auto& materials = test->asset.materials;
        if (std::ranges::all_of(materials, [](const auto& of) { return of.first == kOwnTexture; })) scene.flat = {0.85f, 0.85f, 0.85f, 1};
        scene.placed = product(m.placed(), matrix_of({{p[0], p[1], p[2]}, {p[3], p[4], p[5]}, {p[6], p[7], p[8]}}));
        into.push_back(scene);
    }
}

// The faces that have a socket in their middle, where "Add Socket" puts it.
void MeshWorkspace::mark_socketed(const OpenMesh& m) {
    constexpr float near = 0.01f;
    if (m.selection.mode() != MeshMode::faces) return marks_.socketed.clear();
    if (seen_ == &m && socketed_.first == m.revision()) {
        marks_.socketed = socketed_.second;
        return;
    }
    socketed_ = {m.revision(), {}};
    const auto s = m.state();
    const auto middles = m.derived<float>(CO_MESH_A_FACE_CENTROIDS);
    for (const std::int32_t face : s->sockets.empty() ? std::span<const std::int32_t>() : m.derived<std::int32_t>(CO_MESH_A_FACE_IDS)) {
        const float* const c = middles.data() + face * 3;
        const bool has = std::ranges::any_of(s->sockets, [&](const MeshState::Socket& k) {
            return std::hypot(k.placed[0] - c[0], k.placed[1] - c[1], k.placed[2] - c[2]) <= near;
        });
        if (has) socketed_.second.push_back(face);
    }
    marks_.socketed = socketed_.second;
}

void MeshWorkspace::work_tool(OpenMesh& m) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        m.tool->cancel();
        m.tool.reset();
        return;
    }
    // The knife looks for edges.
    PickQuery query = PickQuery{};
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    query.x = (mouse.x - view_.at.x) * view_.scale;
    query.y = (mouse.y - view_.at.y) * view_.scale;
    query.kinds = kPickEdges;
    query.reach *= view_.scale;
    if (const auto seen = panel_.viewport().hover(query)) under_ = *seen;
    marks_.hovered = m.selection.mode() == MeshMode::edges ? under_.edge.id : -1;
    const bool inside = mouse.x >= view_.at.x && mouse.y >= view_.at.y && mouse.x < view_.at.x + view_.size.x && mouse.y < view_.at.y + view_.size.y && !over_pane_;
    attempt(m, [&] {
        const MeshTool::Input in = input(m);
        m.tool->move(in);
        if ((inside && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            if (m.tool->confirm(in)) finish_tool(m);
        }
    });
    if (!m.error.empty() && m.tool) {
        m.tool->cancel();
        m.tool.reset();
    }
}

void MeshWorkspace::work_box(OpenMesh& m) {
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse{io.MousePos.x - view_.at.x, io.MousePos.y - view_.at.y};
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        m.boxing = false;
        m.box_from.reset();
        return;
    }
    if (!m.box_from) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mouse.x >= 0 && mouse.y >= 0 && mouse.x < view_.size.x && mouse.y < view_.size.y && !over_pane_) m.box_from = mouse;
        return;
    }
    const ImVec2 a{view_.at.x + m.box_from->x, view_.at.y + m.box_from->y}, b = io.MousePos;
    const ImVec2 low{std::min(a.x, b.x), std::min(a.y, b.y)}, high{std::max(a.x, b.x), std::max(a.y, b.y)};
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRectFilled(low, high, ImGui::GetColorU32(ImGuiCol_CheckMark, 0.15f));
    list->AddRect(low, high, ImGui::GetColorU32(ImGuiCol_CheckMark, 0.8f));
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    const MeshTool::Input in = input(m);
    m.selection.choose_box(m, in.eye, in.placed, {m.box_from->x, m.box_from->y}, {mouse.x, mouse.y}, io.KeyShift);
    m.boxing = false;
    m.box_from.reset();
}

void MeshWorkspace::work_mouse(OpenMesh& m) {
    marks_.hovered = -1;
    if (!view_.mouse) return;
    PickQuery query = *view_.mouse;
    query.kinds = kinds(m);
    query.vertex_size = marks_.vertex_size * 2 * view_.scale;
    if (const auto seen = panel_.viewport().hover(query)) under_ = *seen;
    const MeshMode mode = m.selection.mode();
    const auto id_of = [&](const Picked& p) { return mode == MeshMode::vertices ? p.vertex.id : mode == MeshMode::edges ? p.edge.id : mode == MeshMode::faces ? p.face.id : -1; };
    marks_.hovered = id_of(under_);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        m.selection.clear();
        m.choose_nothing();
    }
    if (!view_.clicked || tools_press_ || working()) return;
    const ImGuiIO& io = ImGui::GetIO();
    const Picked hit = panel_.viewport().pick(query);
    if (mode == MeshMode::none) {
        const auto s = m.state();
        const int part = hit.face ? s->part_of_face(hit.face.id) : -1;
        if (part >= 0) m.choose_part(s->parts[static_cast<std::size_t>(part)].id, io.KeyCtrl);
        else if (!io.KeyCtrl) m.choose_nothing();
        return;
    }
    if (io.KeyAlt) return m.selection.choose_loop(m, hit.edge.id, hit.face.id, io.KeyCtrl, true);
    if (mode == MeshMode::edges && io.KeyCtrl) {
        MeshTool::Input in = input(m);
        in.edge = hit.edge.id;
        attempt(m, [&] { put_vertex(m, in); });
        return;
    }
    if (const std::int32_t id = id_of(hit); id >= 0) m.selection.toggle(m, id);
}

// ---- The gizmo ------------------------------------------------------------------------------------------------------------------------

// It stands in the middle of the chosen parts, or of the whole model, and changes the active part's own transform, or the model's. At a bone's head
// and at a socket it changes those.
void MeshWorkspace::place_gizmo(OpenMesh& m) {
    gizmo_.snap = {snaps_, snap_step_, 0, 0};
    const auto s = m.state();
    const auto places = m.part_places();
    Vec3 low{}, high{};
    const auto of_chosen = [&](int face) { return places.empty() || std::ranges::contains(places, s->part_of_face(face)); };
    if (!box_of(m, of_chosen, low, high)) return;
    Vec3 middle{};
    for (std::size_t c = 0; c < 3; ++c) middle[c] = (low[c] + high[c]) / 2;
    // While it is dragged the parts are not baked: it goes along with the active one.
    if (gizmo_.dragging() && !places.empty()) {
        const auto& now = s->parts[static_cast<std::size_t>(places.back())].placed;
        for (std::size_t c = 0; c < 3; ++c) middle[c] += now[3 + c] - before_.position[c];
    }
    if (const int k = s->socket(m.socket); k >= 0) {
        std::copy_n(s->sockets[static_cast<std::size_t>(k)].placed.begin(), 3, middle.begin());
    } else if (const int b = s->bone(m.bone); b >= 0) {
        const Mat4 head = bone_frame(m, b, false);
        middle = {head[12], head[13], head[14]};
    }
    const Mat4 placed = m.placed();
    gizmo_.place(transformed(placed, middle), Gizmo::size_for(transformed(placed, low), transformed(placed, high)));
}

ViewportPanel::Hold MeshWorkspace::hold(OpenMesh& m) {
    if (!m.socket.empty() || !m.bone.empty()) return hold_rig(m);
    const auto now = [this, &m]() -> Transform {
        const auto places = m.part_places();
        if (places.empty()) {
            const auto& p = m.file().placed;
            return {{p[0], p[1], p[2]}, {p[3], p[4], p[5]}, {p[6], p[7], p[8]}};
        }
        return transform_of(m.state()->parts[static_cast<std::size_t>(places.back())].placed);
    };
    const auto set = [this, &m, now](const Transform& to) {
        attempt(m, [&] {
            const auto places = m.part_places();
            if (!m.busy()) {
                before_ = now();
                if (to == before_) return;
                constexpr const char* labels[] = {"Move", "Turn", "Resize"};
                m.begin(std::string(labels[static_cast<int>(gizmo_.mode)]) + (places.empty() ? " Model" : places.size() == 1 ? " Part" : " Parts"));
                grabbed_.clear();
                const auto s = m.state();
                for (const std::int32_t p : places) grabbed_.emplace_back(p, s->parts[static_cast<std::size_t>(p)].placed);
                if (!places.empty()) m.go_on([](auto& e) { med_parts_hold(e.model()); });
            }
            m.go_on([&](MeshDocument::Edit& e) {
                if (grabbed_.empty()) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        e.file().placed[c] = to.position[c];
                        e.file().placed[3 + c] = to.rotation[c];
                        e.file().placed[6 + c] = to.scale[c];
                    }
                    return;
                }
                // Every part changes by as much as the active one.
                std::vector<std::int32_t> parts;
                std::vector<float> transforms;
                for (const auto& [part, was] : grabbed_) {
                    std::array<float, 12> p = was;
                    for (std::size_t c = 0; c < 3; ++c) {
                        p[3 + c] = was[3 + c] - before_.position[c] + to.position[c];
                        p[6 + c] = was[6 + c] - before_.rotation[c] + to.rotation[c];
                        p[9 + c] = before_.scale[c] == 0 ? to.scale[c] : was[9 + c] * (to.scale[c] / before_.scale[c]);
                    }
                    if (part == grabbed_.back().first) {  // to the last bit
                        for (std::size_t c = 0; c < 3; ++c) {
                            p[3 + c] = to.position[c];
                            p[6 + c] = to.rotation[c];
                            p[9 + c] = to.scale[c];
                        }
                    }
                    parts.push_back(part);
                    transforms.insert(transforms.end(), p.begin(), p.end());
                }
                e.check(med_parts_transform(e.model(), parts.data(), transforms.data(), static_cast<std::int32_t>(parts.size()), e.change()));
            });
        });
    };
    return {gizmo_, now, set, [](const Transform&) {}};
}

ViewportPanel::Hold MeshWorkspace::hold_rig(OpenMesh& m) {
    constexpr const char* labels[] = {"Move", "Turn", "Resize"};
    const auto s = m.state();
    if (const int place = s->socket(m.socket); place >= 0) {
        const auto now = [&m]() -> Transform {
            const auto t = m.state();
            const auto& p = t->sockets[static_cast<std::size_t>(t->socket(m.socket))].placed;
            return {{p[0], p[1], p[2]}, {p[3], p[4], p[5]}, {p[6], p[7], p[8]}};
        };
        const auto set = [this, &m, now, labels](const Transform& to) {
            if (!m.busy() && to == now()) return;
            attempt(m, [&] {
                if (!m.busy()) m.begin(std::string(labels[static_cast<int>(gizmo_.mode)]) + " Socket");
                const auto t = m.state();
                MeshState::Socket k = t->sockets[static_cast<std::size_t>(t->socket(m.socket))];
                for (std::size_t c = 0; c < 3; ++c) k.placed[c] = to.position[c], k.placed[3 + c] = to.rotation[c], k.placed[6 + c] = to.scale[c];
                m.go_on([&](MeshDocument::Edit& e) { put_socket(e, k); });
            });
        };
        return {gizmo_, now, set, [](const Transform&) {}};
    }
    const auto now = [&m]() -> Transform {
        const auto t = m.state();
        const int place = t->bone(m.bone);
        if (place < 0) return {};
        const auto& p = t->bones[static_cast<std::size_t>(place)].placed;
        return {{p[3], p[4], p[5]}, {p[6], p[7], p[8]}, {1, 1, 1}};
    };
    const auto set = [this, &m, now, labels](const Transform& to) {
        const Transform was = now();
        // It has no size of its own.
        if (m.state()->bone(m.bone) < 0 || (!m.busy() && to.position == was.position && to.rotation == was.rotation)) return;
        attempt(m, [&] {
            if (!m.busy()) {
                m.begin(std::string(labels[static_cast<int>(gizmo_.mode)]) + " Bone");
                m.go_on([](auto& e) { med_parts_hold(e.model()); });  // the parts that hang from it are baked when it is let go
            }
            const auto t = m.state();
            MeshState::Bone b = t->bones[static_cast<std::size_t>(t->bone(m.bone))];
            for (std::size_t c = 0; c < 3; ++c) b.placed[3 + c] = to.position[c], b.placed[6 + c] = to.rotation[c];
            m.go_on([&](MeshDocument::Edit& e) { put_bone(e, b); });
        });
    };
    return {gizmo_, now, set, [](const Transform&) {}};
}

// The drag ended in this frame, or was taken back.
void MeshWorkspace::finish_gizmo(OpenMesh& m) {
    if (!m.busy() || m.tool || m.brush.painting() || gizmo_.dragging()) return;
    attempt(m, [&] { m.end(); });
    grabbed_.clear();
}

}  // namespace mason::editor
