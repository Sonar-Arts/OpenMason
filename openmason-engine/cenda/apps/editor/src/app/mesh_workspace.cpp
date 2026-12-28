#include "app/mesh_workspace.hpp"

#include "app/cards.hpp"
#include "app/document_tabs.hpp"
#include "app/toolbar.hpp"
#include "app/ui.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>
#include <tuple>

namespace mason::editor {

namespace {

constexpr const char *kView = "Model###model.view", *kParts = "Parts###model.parts", *kProperties = "Properties###model.properties",
                     *kFiles = "Project###model.browser";


Vec3 at(const Mat4& m, const Vec3& p) {
    Vec3 out{};
    for (std::size_t r = 0; r < 3; ++r) out[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
    return out;
}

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
    if (!more) parts.clear();
    else std::erase(parts, id);
    if (!more || !was) parts.push_back(id);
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
    const Handle<co_doc, co_doc_destroy> doc(co_doc_create());
    co_doc_set_string(doc.get(), CO_FIELD_OBJECT_NAME, "New Model");
    const Handle<co_bytes, co_bytes_destroy> bytes(co_doc_write(doc.get()));
    std::string error;
    if (!create("New Model", {reinterpret_cast<const char*>(co_bytes_data(bytes.get())), static_cast<std::size_t>(co_bytes_size(bytes.get()))}, false, &error) && say) say(error);
}

bool MeshWorkspace::create(const std::string& name, std::string_view omo, bool only_copy, std::string* error) {
    try {
        documents_.add(std::make_shared<OpenMesh>(name, omo));
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    if (only_copy) active()->lose_file();
    frame();
    active()->camera.update(1);
    return true;
}

bool MeshWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    try {
        documents_.add(std::make_shared<OpenMesh>(file));
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    OpenMesh& m = *active();
    if (!m.file().lost.empty()) {
        m.error = "These parts of the file cannot be read, and a save leaves them out:";
        for (const std::string& name : m.file().lost) m.error += " " + name;
    }
    frame();
    m.camera.update(1);
    session_.mark_dirty();  // the project remembers it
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
    stored_.grid = options_.grid;
    stored_.unrendered = options_.unrendered;
    const OpenMesh* m = active();
    if (!m || m->path().empty()) return;
    const Camera& c = m->camera;
    f.set_camera({c.mode() == Camera::Mode::walk ? "FIRST_PERSON" : "ARCBALL", c.distance(), c.pitch(), c.yaw(), c.fov()});
    f.set_model(project.relative(m->path()), to_utf8(m->path().stem()));
}

void MeshWorkspace::restore_session(const ProjectSession& project) {
    if (!project.is_open()) return;
    stored_ = project.file().viewport();
    options_.grid = stored_.grid;
    options_.unrendered = stored_.unrendered;
    options_.axes = stored_.axes;
    shows_gizmo_ = stored_.gizmo;
    snaps_ = stored_.snap;
    snap_step_ = stored_.snap_increment;
    const fs::path model = project.resolve(project.file().model());
    if (lower(to_utf8(model.extension())) != MeshDocument::kExtension || !open_file(model, nullptr)) return;
    const CameraState c = project.file().camera();
    Camera& camera = active()->camera;
    camera.set_mode(c.mode == "FIRST_PERSON" ? Camera::Mode::walk : Camera::Mode::orbit);
    camera.set(c.distance, c.pitch, c.yaw, c.fov);
}

// ---- Edits -------------------------------------------------------------------------------------------------------------------------

bool MeshWorkspace::attempt(OpenMesh& m, const std::function<void()>& what) {
    m.error.clear();
    m.note.clear();
    try {
        what();
        return true;
    } catch (const std::exception& e) {
        m.error = e.what();
        return false;
    }
}

bool MeshWorkspace::edit(OpenMesh& m, const std::string& label, const MeshDocument::What& what, const std::string& merge_key) {
    return attempt(m, [&] { m.edit(label, what, merge_key); });
}

void MeshWorkspace::frame() {
    OpenMesh* const m = active();
    if (!m) return;
    Vec3 low{}, high{};
    const auto s = m->state();
    const auto chosen = [&](int face) {
        if (m->selection.mode() == MeshMode::faces && !m->selection.empty()) return m->selection.has(face);
        if (m->parts.empty()) return true;
        const int p = s->part_of_face(face);
        return p >= 0 && m->chosen(s->parts[static_cast<std::size_t>(p)].id);
    };
    if (!box_of(*m, chosen, low, high) && !box_of(*m, [](int) { return true; }, low, high)) return;
    const Mat4 placed = m->placed();
    const Vec3 a = at(placed, low), b = at(placed, high);
    m->camera.frame({std::min(a[0], b[0]), std::min(a[1], b[1]), std::min(a[2], b[2])}, {std::max(a[0], b[0]), std::max(a[1], b[1]), std::max(a[2], b[2])});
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
    attempt(*m, [&] { make_face(*m, m->selection.chosen(), m->material); });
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
    std::vector<std::int32_t> places = m->part_places();
    if (places.size() >= m->state()->parts.size()) {
        m->error = "A model keeps at least one part";
        return;
    }
    std::ranges::sort(places, std::greater());
    edit(*m, places.size() == 1 ? "Delete Part" : "Delete Parts", [&](MeshDocument::Edit& e) {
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
    m->parts.clear();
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

bool MeshWorkspace::keeps(const KeyChord& key) const { return panel_.keeps(key); }

// ---- Layout ------------------------------------------------------------------------------------------------------------------------

void MeshWorkspace::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock;
    const ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.2f, nullptr, &middle);
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.27f, nullptr, &middle);
    ImGuiID parts = left;
    const ImGuiID files = ImGui::DockBuilderSplitNode(parts, ImGuiDir_Down, 0.42f, nullptr, &parts);
    ImGui::DockBuilderDockWindow(kParts, parts);
    ImGui::DockBuilderDockWindow(kFiles, files);
    ImGui::DockBuilderDockWindow(kView, middle);
    ImGui::DockBuilderDockWindow(kProperties, right);
}

std::vector<std::string> MeshWorkspace::panels() const { return {kView, kParts, kProperties, kFiles}; }

std::string MeshWorkspace::tip(const std::string& text, const char* command) const {
    const std::string key = key_of ? key_of(command) : "";
    return key.empty() ? text : text + " (" + key + ")";
}

void MeshWorkspace::draw_toolbar() {
    draw_document_tabs(documents_, saving_);
    OpenMesh* const m = active();
    Toolbar bar(Toolbar::Kind::workspace);
    if (bar.button("New", tip("A new model", "model.new"))) on_new ? on_new() : create();
    if (bar.button("Import...", tip("A glTF or OBJ model", "model.import")) && on_import) on_import();
    if (bar.button("Open", tip("Open a file", "file.open")) && on_open) on_open();
    if (bar.button("Save", m && m->unsaved() ? tip("Save this model", "file.save") : "Nothing to save", m && m->unsaved() && !working())) {
        saving_.save({documents_.all()[static_cast<std::size_t>(std::ranges::find(documents_.all(), m, [](const auto& d) { return d.get(); }) - documents_.all().begin())]});
    }
    bar.divide();
    if (bar.button("Reset", tip("The view as it was at first", "model.reset"), m)) m->camera.reset();
    if (bar.button("Fit", tip("Look at what is chosen, or at the whole model", "model.frame"), m)) frame();
    bar.divide();
    if (bar.button("+", "Closer", m)) m->camera.zoom(-1);
    if (bar.button("-", "Further away", m)) m->camera.zoom(1);
    if (m && !m->path().empty()) bar.text_at_the_right(to_utf8(m->path()));
}

void MeshWorkspace::draw_panels(float seconds, bool shown) {
    OpenMesh* const m = active();
    if (!shown) return;
    if (m) {
        m->camera.mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
        m->camera.pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
        m->camera.update(seconds);
        m->selection.follow(*m);
        const auto s = m->state();
        std::erase_if(m->parts, [&](const std::string& id) { return s->part(id) < 0; });
    }
    // The first time, ImGui shows the last one drawn of those in one place.
    const auto panel = [&](const char* name, void (MeshWorkspace::*draw)(OpenMesh&)) {
        if (ImGui::Begin(name) && m) {
            ImGui::PushID(m);  // so that what somebody types into belongs to this model
            ImGui::BeginDisabled(m->tool != nullptr);
            (this->*draw)(*m);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::End();
    };
    panel(kProperties, &MeshWorkspace::draw_properties);
    panel(kParts, &MeshWorkspace::draw_parts);
    if (ImGui::Begin(kFiles)) browser_.draw();
    ImGui::End();
    if (ImGui::Begin(kView, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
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
    const auto on = on_picture(eye, at(m->placed(), p));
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
// Where the camera looks from. The front of a model is towards -Z.
struct Look {
    const char* name;
    float yaw, pitch;
};
constexpr std::array<Look, 5> kLooks{{{"Front", 180, 0}, {"Side", 90, 0}, {"Top", 180, Camera::kMaxPitch}, {"Bottom", 180, -Camera::kMaxPitch}, {"Isometric", 225, 30}}};
constexpr std::array<const char*, 6> kLookNames{"Perspective", "Front", "Side", "Top", "Bottom", "Isometric"};
constexpr std::array<const char*, 3> kPaneNames{"Camera", "Rendering", "Transform"};
constexpr std::array<const char*, 2> kRenderModes{"Textured", "Unrendered"};
constexpr std::array<const char*, 3> kGizmoModes{"Move", "Rotate", "Scale"};

// Between -180 and 180.
float turned(float degrees) { return std::remainder(degrees, 360.f); }

int look_of(const Camera& c) {
    for (std::size_t i = 0; i < kLooks.size(); ++i) {
        if (std::abs(turned(c.yaw() - kLooks[i].yaw)) < 0.05f && std::abs(c.pitch() - kLooks[i].pitch) < 0.05f) return static_cast<int>(i) + 1;
    }
    return 0;
}
}  // namespace

void MeshWorkspace::draw_header(OpenMesh& m) {
    Toolbar bar(Toolbar::Kind::view);
    ImGui::BeginDisabled(working());
    constexpr std::array<const char*, 4> modes{"Parts", "Vertices", "Edges", "Faces"};
    constexpr std::array<MeshMode, 4> values{MeshMode::none, MeshMode::vertices, MeshMode::edges, MeshMode::faces};
    const std::array<std::string, 4> mode_tips{tip("Whole parts, with the gizmo", "model.mode"), tip("Choose and move vertices", "model.mode"),
                                               tip("Choose, split and cut edges", "model.mode"), tip("Choose, extrude and texture faces", "model.mode")};
    const auto mode = std::ranges::find(values, m.selection.mode()) - values.begin();
    if (const int to = bar.choice(modes, static_cast<int>(mode), mode_tips); to >= 0) set_mode(values[static_cast<std::size_t>(to)]);
    bar.divide();
    const std::array<std::string, 3> gizmo_tips{tip("The gizmo moves", "model.gizmo_move"), tip("The gizmo turns", "model.gizmo_turn"),
                                                tip("The gizmo scales", "model.gizmo_scale")};
    if (const int to = bar.choice(kGizmoModes, static_cast<int>(gizmo_.mode), gizmo_tips); to >= 0) gizmo_.mode = static_cast<Gizmo::Mode>(to);
    ImGui::EndDisabled();
    bar.divide();
    int look = look_of(m.camera);
    if (bar.combo("##look", kLookNames, look, "Look from one side") && look > 0) {
        const Look& to = kLooks[static_cast<std::size_t>(look - 1)];
        m.camera.set_mode(Camera::Mode::orbit);
        m.camera.set(m.camera.distance(), to.pitch, to.yaw, m.camera.fov());
    }
    constexpr std::array<const char*, 2> cameras{"Arcball", "First-Person"};
    int walks = m.camera.mode() == Camera::Mode::walk ? 1 : 0;
    if (bar.combo("##camera", cameras, walks, tip("How the mouse moves the camera", "model.walk"))) toggle_walk();
    int unrendered = options_.unrendered ? 1 : 0;
    if (bar.combo("##render", kRenderModes, unrendered, tip("With textures, or the shape alone", "model.unrendered"))) options_.unrendered = unrendered == 1;
    bar.divide();
    bar.toggle("Grid", options_.grid, tip("The ground, one line a block", "model.grid"));
    bar.toggle("Axes", options_.axes, tip("X and Z in colours", "model.axes"));
    bar.toggle("Snap", snaps_, tip("Moves go in steps of the grid", "model.snap"));
    bar.toggle("Mesh", shows_edges_, "The edges of the faces, also while parts are chosen");
    bar.divide();
    if (bar.button("Reset", tip("The view as it was at first", "model.reset"))) m.camera.reset();
    if (bar.button("Fit", tip("Look at what is chosen, or at the whole model", "model.frame"))) frame();

    bar.to_the_right(Toolbar::width_of(kPaneNames));
    for (std::size_t i = 0; i < kPaneNames.size(); ++i) {
        const auto which = static_cast<Pane>(i + 1);
        bool open = pane_ == which;
        if (bar.toggle(kPaneNames[i], open, std::string("The ") + kPaneNames[i] + " panel")) pane_ = open ? which : Pane::none;
    }
}

void MeshWorkspace::draw_marks(OpenMesh& m) {
    constexpr std::array<const char*, 4> names{"Parts", "Vertices", "Edges", "Faces"};
    constexpr std::array<MeshMode, 4> values{MeshMode::none, MeshMode::vertices, MeshMode::edges, MeshMode::faces};
    const float gap = points(4);
    ImVec2 at{view_.at.x + points(10) + (pane_ == Pane::none ? 0 : points(kPaneWidth)), view_.at.y + points(10)};
    std::string text = std::string("Edit Mode: ") + names[static_cast<std::size_t>(std::ranges::find(values, m.selection.mode()) - values.begin())];
    if (!m.selection.empty()) text += std::format("  |  {} chosen", m.selection.chosen().size());
    at.y = pill(at, text, Tone::warning) + gap;
    if (snaps_) at.y = pill(at, "Grid Snap: ON", Tone::success) + gap;
    if (m.boxing) at.y = pill(at, "Box Select", Tone::warning) + gap;
    if (m.tool && !m.tool->says.empty()) at.y = pill(at, m.tool->says, Tone::warning) + gap;
}

void MeshWorkspace::draw_pane(OpenMesh& m) {
    over_pane_ = false;
    if (pane_ == Pane::none) return;
    ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    back.w = 0.96f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, back);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {points(10), points(8)});
    ImGui::SetCursorScreenPos(view_.at);
    ImGui::BeginChild("##pane", {points(kPaneWidth), view_.size.y}, ImGuiChildFlags_Borders);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(kPaneNames[static_cast<std::size_t>(pane_) - 1]);
    const float side = ImGui::GetFrameHeight();
    ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - side);
    const Pane shown = pane_;
    if (ImGui::Button("x", {side, side})) pane_ = Pane::none;
    ImGui::Separator();
    ImGui::Spacing();
    const auto label = [](const char* text) { ImGui::TextDisabled("%s", text); };
    if (shown == Pane::camera) {
        Camera& c = m.camera;
        float distance = c.distance(), pitch = c.pitch(), yaw = turned(c.yaw()), fov = c.fov();
        bool changed = false;
        const auto slider = [&](const char* name, const char* id, float& v, float low, float high, const char* format, ImGuiSliderFlags flags = 0) {
            ImGui::TextUnformatted(name);
            ImGui::SetNextItemWidth(-1);
            changed |= ImGui::SliderFloat(id, &v, low, high, format, flags | ImGuiSliderFlags_AlwaysClamp);
        };
        label("Position");
        slider("Distance", "##distance", distance, Camera::kMinDistance, Camera::kMaxDistance, "%.2f", ImGuiSliderFlags_Logarithmic);
        slider("Pitch", "##pitch", pitch, -Camera::kMaxPitch, Camera::kMaxPitch, "%.1f deg");
        slider("Yaw", "##yaw", yaw, -180, 180, "%.1f deg");
        ImGui::Spacing();
        label("Field of View");
        slider("FOV", "##fov", fov, 30, 120, "%.0f deg");
        if (changed) c.set(distance, pitch, yaw, fov);
        ImGui::Spacing();
        if (ImGui::Button("Reset Camera", {-1, 0})) c.reset();
    } else if (shown == Pane::rendering) {
        label("Render Mode");
        int unrendered = options_.unrendered ? 1 : 0;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##mode", &unrendered, kRenderModes.data(), static_cast<int>(kRenderModes.size()))) options_.unrendered = unrendered == 1;
    } else {
        ImGui::Checkbox("Show Gizmo", &shows_gizmo_);
        ImGui::Spacing();
        label("Mode");
        const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        for (std::size_t i = 0; i < kGizmoModes.size(); ++i) {
            if (i > 0) ImGui::SameLine();
            const bool on = static_cast<std::size_t>(gizmo_.mode) == i;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
            if (ImGui::Button(kGizmoModes[i], {width, 0})) gizmo_.mode = static_cast<Gizmo::Mode>(i);
            if (on) ImGui::PopStyleColor();
        }
        ImGui::Spacing();
        label("Snap Step");
        constexpr std::array<std::pair<const char*, float>, 5> steps{{{"1 block", 1.f}, {"1/2 block", 0.5f}, {"1/4 block", 0.25f}, {"1/8 block", 0.125f}, {"1/16 block", 0.0625f}}};
        const auto now = std::ranges::find(steps, snap_step_, &std::pair<const char*, float>::second);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##step", now == steps.end() ? "?" : now->first)) {
            for (const auto& [name, step] : steps) {
                if (ImGui::Selectable(name, step == snap_step_)) snap_step_ = step;
            }
            ImGui::EndCombo();
        }
        ImGui::Spacing();
        constexpr std::array<const char*, 3> hints{"Drag arrows to move along an axis.", "Drag rings to rotate around an axis.",
                                                   "Drag boxes to scale along an axis, the one in the middle to scale evenly."};
        hint(hints[static_cast<std::size_t>(gizmo_.mode)]);
    }
    ImGui::EndChild();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    over_pane_ = mouse.x >= view_.at.x && mouse.x < view_.at.x + points(kPaneWidth) && mouse.y >= view_.at.y && mouse.y < view_.at.y + view_.size.y;
}

void MeshWorkspace::take_drop() {
    if (working() || !ImGui::BeginDragDropTarget()) return;
    if (const auto file = accept_asset(takes); file && on_drop) on_drop(file->path);
    ImGui::EndDragDropTarget();
}

void MeshWorkspace::draw_view(OpenMesh& m) {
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
    const bool gizmo = shows_gizmo_ && m.selection.mode() == MeshMode::none && !m.tool;
    const ViewportPanel::Hold held = hold(m);
    view_ = panel_.draw(m.camera, [&](int width, int height) {
        const MeshDocument::Changes changes = m.take_changes();
        if (!m.gpu) m.gpu = std::make_unique<EditModel>();
        if (!m.overlay) m.overlay = std::make_unique<MeshOverlay>();
        m.gpu->follow(m, changes);
        m.overlay->follow(m, changes);
        marks_.mode = m.selection.mode();
        marks_.edges = shows_edges_ || marks_.mode != MeshMode::none;
        marks_.chosen = m.selection.chosen();
        marks_.version = m.selection.version();
        marks_.lines = m.tool ? m.tool->lines : std::vector<std::array<Vec3, 2>>{};
        marks_.points = m.tool ? m.tool->points : std::vector<Vec3>{};
        if (gizmo) draw_gizmo(gizmo_, panel_.viewport().shapes());
        const Mat4 placed = m.placed();
        Vec3 low{}, high{};
        options_.ground = box_of(m, [](int) { return true; }, low, high) ? std::min(0.f, at(placed, low)[1]) : 0;
        Scene scene;
        scene.placed = placed;
        scene.edited = m.gpu.get();
        scene.overlay = m.overlay.get();
        scene.marks = &marks_;
        panel_.viewport().render(width, height, m.camera, {&scene, 1}, options_);
    }, gizmo ? &held : nullptr, nullptr, nullptr, m.tool != nullptr || m.boxing);
    take_drop();
    finish_gizmo(m);
    draw_marks(m);
    draw_pane(m);
    if (shown() != before) session_.mark_dirty();
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) tools_press_ = m.tool || m.boxing;
    if (m.tool) work_tool(m);
    else if (m.boxing) work_box(m);
    else work_mouse(m);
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
        m.parts.clear();
    }
    if (!view_.clicked || tools_press_ || working()) return;
    const ImGuiIO& io = ImGui::GetIO();
    const Picked hit = panel_.viewport().pick(query);
    if (mode == MeshMode::none) {
        const auto s = m.state();
        const int part = hit.face ? s->part_of_face(hit.face.id) : -1;
        if (part >= 0) m.choose_part(s->parts[static_cast<std::size_t>(part)].id, io.KeyCtrl);
        else if (!io.KeyCtrl) m.parts.clear();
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

// It stands in the middle of the chosen parts, or of the whole model, and changes the active part's own transform, or the model's.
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
    const Mat4 placed = m.placed();
    gizmo_.place(at(placed, middle), Gizmo::size_for(at(placed, low), at(placed, high)));
}

ViewportPanel::Hold MeshWorkspace::hold(OpenMesh& m) {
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

// The drag ended in this frame, or was taken back.
void MeshWorkspace::finish_gizmo(OpenMesh& m) {
    if (!m.busy() || m.tool || gizmo_.dragging()) return;
    attempt(m, [&] { m.end(); });
    grabbed_.clear();
}

}  // namespace mason::editor
