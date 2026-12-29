// The Model workspace, worked through its windows, mouse and keys.

static void mesh_clean(const OpenMesh* m) {
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(m != nullptr);
    if (m) CHECK(m->error.empty());
}

static int mesh_steps(OpenMesh& m) { return static_cast<int>(static_cast<const StepHistory&>(m.history()).done()); }

// The panels push the model pointer as an ImGui ID before drawing their contents.
static void mesh_in(Session& s, OpenMesh& m, const char* panel, std::initializer_list<const char*> labels) {
    ImGui::SetWindowFocus(panel);
    s.frames(3);
    const ImGuiWindow* p = Session::window(panel);
    CHECK(p != nullptr);
    if (!p) return;
    const void* const own = &m;
    ImGuiID at = ImHashData(&own, sizeof own, p->ID);
    for (const char* label : labels) at = ImHashStr(label, 0, at);
    ImGui::ActivateItemByID(at);
    s.frames(3);
}

// What the Rigging panel scrolls, not the lists in it.
static ImGuiWindow* rig_window() {
    for (ImGuiWindow* w : GImGui->Windows) {
        const std::string_view name = w->Name;
        if (w->WasActive && name.starts_with("Rigging###model.rigging/##rigging_content") && name.rfind('/') == name.find('/')) return w;
    }
    return nullptr;
}

// Wherever that is scrolled to.
static void rig_press(Session& s, std::initializer_list<const char*> labels) {
    ImGui::SetWindowFocus("Rigging###model.rigging");
    s.frames(3);
    const ImGuiWindow* const content = rig_window();
    CHECK(content != nullptr);
    if (!content) return;
    ImGuiID at = content->ID;
    for (const char* label : labels) at = ImHashStr(label, 0, at);
    ImGui::ActivateItemByID(at);
    s.frames(3);
}

// Ordinary ImGui popups have a generated window name; their open-popup entry has the window to press in.
static void popup_press(Session& s, const char* label, int index = -1) {
    ImGuiWindow* p = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr;
    CHECK(p != nullptr);
    if (!p) return;
    ImGuiID seed = p->ID;
    if (index >= 0) seed = ImHashData(&index, sizeof index, seed);  // Combo pushes the item index.
    ImGui::ActivateItemByID(ImHashStr(label, 0, seed));
    s.frames(3);
}

static void mesh_mode(Session& s, OpenMesh& m, MeshMode mode) {
    ImGui::SetWindowFocus("Model Editor###model.view");  // in a panel Tab goes to its next field
    s.frames(1);
    for (int i = 0; i < 4 && m.selection.mode() != mode; ++i) s.key(ImGuiKey_Tab);
    CHECK(m.selection.mode() == mode);
}

static void mesh_clear_parts(Session& s, MeshWorkspace& w) {
    OpenMesh* m = w.active();
    if (!m) return;
    if (m->selection.mode() != MeshMode::none) mesh_mode(s, *m, MeshMode::none);
    const ImGuiWindow* view = Session::window("Model Editor###model.view");
    if (view) {
        s.move({view->InnerRect.Max.x - 16, view->InnerRect.Max.y - 16});
        s.frames(2);
        s.key(ImGuiKey_Escape);
    }
    CHECK(m->parts.empty());
}

static Vec3 mesh_position(const OpenMesh& m, std::int32_t vertex) {
    const auto xyz = m.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    if (vertex < 0) return {};
    const std::size_t at = static_cast<std::size_t>(vertex) * 3;
    if (at + 2 >= xyz.size()) return {};
    return {xyz[at], xyz[at + 1], xyz[at + 2]};
}

static Vec3 mesh_face_center(const OpenMesh& m, std::int32_t face) {
    const auto centers = m.derived<float>(CO_MESH_A_FACE_CENTROIDS);
    if (face < 0) return {};
    const std::size_t at = static_cast<std::size_t>(face) * 3;
    if (at + 2 >= centers.size()) return {};
    return {centers[at], centers[at + 1], centers[at + 2]};
}

static Vec3 mesh_face_normal(const OpenMesh& m, std::int32_t face) {
    const auto normals = m.derived<float>(CO_MESH_A_FACE_NORMALS);
    if (face < 0) return {};
    const std::size_t at = static_cast<std::size_t>(face) * 3;
    if (at + 2 >= normals.size()) return {};
    return {normals[at], normals[at + 1], normals[at + 2]};
}

static std::vector<std::int32_t> mesh_loop(const OpenMesh& m, std::int32_t face) {
    const auto slots = m.derived<std::int32_t>(CO_MESH_A_FACE_SLOTS);
    if (face < 0 || static_cast<std::size_t>(face) >= slots.size()) return {};
    const std::int32_t slot = slots[static_cast<std::size_t>(face)];
    if (slot < 0) return {};
    const auto offsets = m.derived<std::int32_t>(CO_MESH_A_LOOP_OFFSETS);
    const auto loops = m.derived<std::int32_t>(CO_MESH_A_LOOP_VERTICES);
    const std::size_t at = static_cast<std::size_t>(slot);
    if (at + 1 >= offsets.size()) return {};
    const std::int32_t first = offsets[at], last = offsets[at + 1];
    if (first < 0 || last < first || static_cast<std::size_t>(last) > loops.size()) return {};
    return {loops.begin() + static_cast<std::ptrdiff_t>(first), loops.begin() + static_cast<std::ptrdiff_t>(last)};
}

static int mesh_face(const OpenMesh& m, int part, int axis, float sign) {
    const auto state = m.state();
    if (part < 0 || static_cast<std::size_t>(part) >= state->parts.size() || axis < 0 || axis > 2) return -1;
    const auto& p = state->parts[static_cast<std::size_t>(part)];
    for (int face = p.face_start; face < p.face_start + p.face_count; ++face) {
        if (mesh_face_normal(m, face)[static_cast<std::size_t>(axis)] * sign > 0.9f) return face;
    }
    return -1;
}

static std::int32_t mesh_vertex(const OpenMesh& m, const Vec3& wanted) {
    const auto xyz = m.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    for (std::size_t v = 0; v + 2 < xyz.size(); v += 3) {
        bool same = true;
        for (std::size_t k = 0; k < 3; ++k) same = same && std::abs(xyz[v + k] - wanted[k]) < 1e-4f;
        if (same) return static_cast<std::int32_t>(v / 3);
    }
    return -1;
}

static std::int32_t mesh_edge(const OpenMesh& m, std::int32_t a, std::int32_t b) {
    const auto edges = m.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
    for (std::size_t e = 0; e + 1 < edges.size(); e += 2) {
        const std::int32_t x = edges[e], y = edges[e + 1];
        if ((x == a && y == b) || (x == b && y == a)) return static_cast<std::int32_t>(e / 2);
    }
    return -1;
}

static Vec3 mesh_edge_center(const OpenMesh& m, std::int32_t edge) {
    const auto edges = m.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
    if (edge < 0) return {};
    const std::size_t at = static_cast<std::size_t>(edge) * 2;
    if (at + 1 >= edges.size()) return {};
    const Vec3 a = mesh_position(m, edges[at]), b = mesh_position(m, edges[at + 1]);
    return {(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f};
}

void models(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path root = paths.projects() / "Model UI";
    const fs::path project_file = root / "Model UI.omp";
    ProjectSession fresh;
    std::string error;
    CHECK(fresh.save_as(project_file, "Model UI", &error));
    CHECK(s.editor.open_project(project_file));
    s.frames(3);

    MeshWorkspace& w = s.editor.models();
    // By the button of the project panel.
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(4);
    // The project records no model, so there is a block to begin with. It is no document yet, and gives way to one.
    const Document* const blank = w.active();
    CHECK(blank && blank->path().empty() && !blank->unsaved());
    s.run("project.save");
    CHECK(ProjectFile::parse(*read_file(project_file))->model().empty());
    ImGui::SetWindowFocus("Project Browser###model.browser");
    s.frames(3);
    s.press("Project Browser###model.browser", {"New Model"});
    OpenMesh* m = w.active();
    CHECK(m != nullptr && m != blank && w.documents()->all().size() == 1);
    if (!m) return;

    // 1. A new document is a block, in front, with every panel docked and no unsaved edit yet.
    CHECK(s.editor.workspaces().active() == MeshWorkspace::kId);
    CHECK(m->state()->parts.size() == 1 && m->state()->vertices == 8 && m->state()->edges == 12);
    CHECK(m->state()->faces == 6 && m->state()->triangles == 12 && m->path().empty() && !m->unsaved());
    check_docked(s, *s.editor.workspaces().registry().find(MeshWorkspace::kId));
    m->camera.set(4, 30, 30, 45);
    s.frames(3);
    mesh_clean(m);

    // 2. Add a cylinder in the pane over the view, then use the commands for undo and redo.
    rig_press(s, {"+ Part"});
    CHECK(Session::window("##pane"));
    s.press("##pane", {"Cylinder"});
    s.press("##pane", {"Add Part"});
    CHECK(!Session::window("##pane"));
    CHECK(m->state()->parts.size() == 2 && m->state()->parts[1].name == "Cylinder");
    if (m->state()->parts.size() != 2) {
        mesh_clean(m);
        return;
    }
    const std::string cylinder = m->state()->parts[1].id;
    CHECK(m->parts.size() == 1 && m->parts.back() == cylinder && m->history().undo_label() == "Add Cylinder");
    s.run("edit.undo");
    CHECK(m->state()->parts.size() == 1);
    s.run("edit.redo");
    CHECK(m->state()->parts.size() == 2);

    // Choose the cylinder row again: redo restores the model, not the selection.
    const MeshState::Part row = m->state()->parts[1];
    rig_press(s, {row.id.c_str(), row.name.c_str()});
    CHECK(m->chosen(cylinder));

    m->camera.set(9, 30, 30, 45);  // Keep the arrow and its drag inside the picture.
    s.frames(3);
    const auto transform = [&] { return m->state()->parts[1].placed; };
    const auto before = transform();
    const auto drag = [&](bool escape) {
        const Vec3 center = w.gizmo().center();
        Vec3 arrow = center;
        arrow[0] += 1.5f * w.gizmo().size() * 0.75f;
        s.move(w.on_screen(arrow));
        s.frames(1);
        CHECK(w.gizmo().hovered() == Gizmo::Handle::x);
        s.button(0, true);
        CHECK(w.gizmo().dragging());
        for (const float distance : {0.2f, 0.4f, 0.6f}) {
            Vec3 at = arrow;
            at[0] += distance;
            s.move(w.on_screen(at));
        }
        if (escape) s.key(ImGuiKey_Escape);
        s.button(0, false);
        s.frames(2);
    };
    const int steps = mesh_steps(*m);
    s.frames(2);
    drag(false);
    const auto moved = transform();
    CHECK(moved[3] != before[3] && moved[4] == before[4] && moved[5] == before[5]);
    CHECK(m->history().undo_label() == "Move Part" && mesh_steps(*m) == steps + 1);
    s.frames(2);
    s.run("edit.undo");
    CHECK(transform() == before);
    s.run("edit.redo");
    CHECK(transform() == moved);
    const auto escape_before = transform();
    const int escape_steps = mesh_steps(*m);
    s.frames(2);
    drag(true);
    CHECK(transform() == escape_before && !m->busy() && !w.gizmo().dragging() && mesh_steps(*m) == escape_steps);

    // The green arrow pulls the part through the ground, which stays where it is.
    {
        const Vec3 center = w.gizmo().center();
        Vec3 tip = center, below = center;
        tip[1] += 1.5f * w.gizmo().size() * 0.75f;
        below[1] = tip[1] - 2;
        s.move(w.on_screen(tip));
        s.frames(2);
        CHECK(w.gizmo().hovered() == Gizmo::Handle::y);
        const ImVec2 at = w.on_screen(center);
        s.button(0, true);
        s.move(w.on_screen(below));
        s.frames(2);
        CHECK(w.gizmo().dragging() && w.gizmo().center()[1] < center[1] - 1);
        const ImVec2 still = w.on_screen(center);
        CHECK(w.options().ground == 0 && still.x == at.x && still.y == at.y);
        s.key(ImGuiKey_Escape);
        s.button(0, false);
        s.frames(2);
        CHECK(mesh_steps(*m) == escape_steps);
    }
    mesh_clear_parts(s, w);
    w.reset_view();
    m->camera.set(4, 30, 30, 45);
    s.frames(3);
    mesh_clean(m);

    // 3. Tab cycles through vertices, edges, faces and parts.
    mesh_mode(s, *m, MeshMode::vertices);
    mesh_mode(s, *m, MeshMode::edges);
    mesh_mode(s, *m, MeshMode::faces);
    mesh_mode(s, *m, MeshMode::none);
    mesh_clean(m);

    // 4. Faces toggle, extrude in one step, cancel an inset, and delete one face.
    mesh_mode(s, *m, MeshMode::faces);
    const int base_faces = m->state()->faces;
    const int top = mesh_face(*m, 0, 1, 1);
    CHECK(top >= 0);
    const Vec3 top_center = mesh_face_center(*m, top);
    const ImVec2 top_at = w.on_screen(top_center);
    s.click(top_at);
    CHECK(m->selection.has(top));
    s.click(top_at);
    CHECK(!m->selection.has(top));
    // A second click toggles off; choose it once more for the extrusion.
    s.click(top_at);
    CHECK(m->selection.has(top));
    const int face_steps = mesh_steps(*m);
    s.frames(2);
    s.key(ImGuiKey_E);
    CHECK(m->tool != nullptr);
    const Vec3 normal = mesh_face_normal(*m, top);
    Vec3 extruded = top_center;
    for (std::size_t k = 0; k < 3; ++k) extruded[k] += normal[k] * 0.75f;
    const ImVec2 extrude_at = w.on_screen(extruded);
    s.move(extrude_at);
    s.frames(2);
    s.click(extrude_at);
    CHECK(m->state()->faces == base_faces + 4 && m->history().undo_label() == "Extrude Faces");
    CHECK(mesh_steps(*m) == face_steps + 1);
    s.frames(2);
    CHECK(m->selection.chosen().size() == 1 && m->selection.has(top) && mesh_face_center(*m, top)[1] > top_center[1] + 0.1f);

    const int inset_faces = m->state()->faces;
    const std::string inset_label = m->history().undo_label();
    const int inset_steps = mesh_steps(*m);
    s.frames(2);
    s.key(ImGuiKey_I);
    CHECK(m->tool != nullptr);
    s.key(ImGuiKey_Escape);
    CHECK(!m->tool && m->state()->faces == inset_faces && m->history().undo_label() == inset_label && mesh_steps(*m) == inset_steps);
    s.key(ImGuiKey_X);
    CHECK(m->state()->faces == inset_faces - 1 && m->history().undo_label() == "Delete Faces");
    s.run("edit.undo");
    s.run("edit.undo");
    CHECK(m->state()->faces == base_faces);
    mesh_clean(m);

    // 5. Move a vertex, cancel a second move, snap, and rectangle-select every vertex.
    mesh_mode(s, *m, MeshMode::vertices);
    const std::int32_t corner = mesh_vertex(*m, {0.5f, 0.5f, 0.5f});
    CHECK(corner >= 0);
    s.click(w.on_screen(mesh_position(*m, corner)));
    CHECK(m->selection.chosen().size() == 1);
    const std::int32_t chosen = m->selection.chosen().back();
    const Vec3 original = mesh_position(*m, chosen);
    const int vertex_steps = mesh_steps(*m);
    s.frames(2);
    s.move(w.on_screen(original));
    s.key(ImGuiKey_G);
    CHECK(m->tool != nullptr);
    Vec3 target = original;
    target[0] += 0.23f;
    target[1] += 0.17f;
    const ImVec2 target_at = w.on_screen(target);
    s.move(target_at);
    s.frames(2);
    s.click(target_at);
    CHECK(mesh_position(*m, chosen) != original && m->history().undo_label() == "Move Vertices");
    CHECK(mesh_steps(*m) == vertex_steps + 1);
    s.frames(2);

    const Vec3 stayed = mesh_position(*m, chosen);
    const int cancel_steps = mesh_steps(*m);
    s.frames(2);
    s.move(w.on_screen(stayed));
    s.key(ImGuiKey_G);
    Vec3 cancelled = stayed;
    cancelled[0] += 0.31f;
    cancelled[1] -= 0.22f;
    s.move(w.on_screen(cancelled));
    s.key(ImGuiKey_Escape);
    CHECK(!m->tool && mesh_position(*m, chosen) == stayed && mesh_steps(*m) == cancel_steps);
    s.frames(2);

    mesh_in(s, *m, "Model Editor###model.view", {"Snap"});
    const Vec3 snap_before = mesh_position(*m, chosen);
    s.move(w.on_screen(snap_before));
    s.key(ImGuiKey_G);
    CHECK(m->tool != nullptr);
    Vec3 snapped_target = snap_before;
    snapped_target[0] += 0.5f;
    snapped_target[1] += 0.5f;
    const ImVec2 snapped_at = w.on_screen(snapped_target);
    s.move(snapped_at);
    s.frames(2);
    s.click(snapped_at);
    const Vec3 snapped = mesh_position(*m, chosen);
    for (std::size_t k = 0; k < 3; ++k) {
        const float amount = (snapped[k] - snap_before[k]) / 0.5f;
        CHECK(std::abs(amount - std::round(static_cast<double>(amount))) < 1e-3);
    }
    CHECK(snapped != snap_before && m->history().undo_label() == "Move Vertices");
    mesh_in(s, *m, "Model Editor###model.view", {"Snap"});

    // The panels over the view come and go with their buttons, and a click on one is none on the model.
    mesh_in(s, *m, "Model Editor###model.view", {"Transform"});
    CHECK(Session::window("##pane"));
    if (const ImGuiWindow* pane = Session::window("##pane")) {
        const auto was = m->selection.chosen();
        s.click({pane->Pos.x + pane->Size.x / 2, pane->Pos.y + pane->Size.y - 20});
        CHECK(m->selection.chosen() == was);
    }
    mesh_in(s, *m, "Model Editor###model.view", {"Transform"});
    s.frames(3);
    CHECK(!Session::window("##pane"));
    mesh_in(s, *m, "Model Editor###model.view", {"Rotate"});
    CHECK(w.gizmo().mode == Gizmo::Mode::turn);
    mesh_in(s, *m, "Model Editor###model.view", {"Move"});
    CHECK(w.gizmo().mode == Gizmo::Mode::move);

    // The Java editor's "Fit": one direction, at the distance there was.
    m->camera.set(9, 30, 30, 45);
    mesh_in(s, *m, "Model Editor###model.view", {"Fit"});
    CHECK(m->camera.yaw() == 45 && m->camera.pitch() == -30 && m->camera.distance() == 9);
    // The gizmo shows while a part is chosen; its key overrides that until something else is.
    const auto parts = m->parts;
    m->parts.clear();
    s.frames(2);
    CHECK(!w.shows_gizmo());
    m->parts = {m->state()->parts[0].id};
    s.frames(2);
    CHECK(w.shows_gizmo());
    s.run("model.gizmo");
    CHECK(!w.shows_gizmo());
    s.run("model.gizmo");
    m->parts = parts;
    s.frames(2);

    m->camera.set(9, 30, 30, 45);
    s.frames(3);
    const ImGuiWindow* view_panel = Session::window("Model Editor###model.view");
    CHECK(view_panel != nullptr);
    if (view_panel) {
        const float bar = ImGui::GetFontSize() * 7;  // the toolbar's rows
        const ImVec2 from{view_panel->InnerRect.Min.x + 16, view_panel->InnerRect.Min.y + bar + 16};
        const ImVec2 to{view_panel->InnerRect.Max.x - 16, view_panel->InnerRect.Max.y - 16};
        s.key(ImGuiKey_B);
        CHECK(m->boxing);
        s.move(from);
        s.button(0, true);
        for (int i = 1; i <= 4; ++i) {
            const float t = static_cast<float>(i) / 4.0f;
            s.move({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t});
        }
        s.button(0, false);
        s.frames(2);
        CHECK(!m->boxing && m->selection.chosen().size() == static_cast<std::size_t>(m->state()->vertices));
    }
    m->camera.set(4, 30, 30, 45);
    s.frames(3);
    // Take back the two vertex moves, leaving the original block for the edge tools.
    s.run("edit.undo");
    s.run("edit.undo");
    CHECK(mesh_vertex(*m, {0.5f, 0.5f, 0.5f}) >= 0);
    mesh_clean(m);

    // 6. Alt chooses along an edge, Alt+Ctrl chooses the across-face loop, Ctrl+E splits it.
    mesh_mode(s, *m, MeshMode::edges);
    const int edge_top = mesh_face(*m, 0, 1, 1);
    const auto loop = mesh_loop(*m, edge_top);
    CHECK(loop.size() == 4);
    std::array<std::int32_t, 4> edges{};
    int near_edge = 0, edge_index = 0;
    float best = -1;
    const Vec3 camera = m->camera.position();
    if (loop.size() == 4) {
        for (std::size_t i = 0; i < 4; ++i) {
            edges[i] = mesh_edge(*m, loop[i], loop[(i + 1) % 4]);
            const Vec3 p = mesh_edge_center(*m, edges[i]);
            const float score = p[0] * camera[0] + p[1] * camera[1] + p[2] * camera[2];
            if (score > best) best = score, near_edge = static_cast<int>(i), edge_index = edges[i];
        }
    }
    CHECK(edge_index >= 0);
    const ImVec2 edge_at = w.on_screen(mesh_edge_center(*m, edge_index));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
    s.click(edge_at);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
    s.frames(2);
    CHECK(!m->selection.empty());
    s.key(ImGuiKey_Escape);
    CHECK(m->selection.empty());
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    s.click(edge_at);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    s.frames(2);
    CHECK(m->selection.chosen().size() == 4);
    const int split_vertices = m->state()->vertices;
    s.key(ImGuiKey_E, true);
    CHECK(m->state()->vertices > split_vertices && m->history().undo_label() == "Subdivide Edges");
    s.run("edit.undo");
    CHECK(m->state()->vertices == split_vertices);

    // K cuts between two opposite edges of the same face; Escape only ends the tool.
    const int knife_first = edges[static_cast<std::size_t>(near_edge)];
    const int knife_second = edges[static_cast<std::size_t>((near_edge + 2) % 4)];
    const ImVec2 first_at = w.on_screen(mesh_edge_center(*m, knife_first));
    const ImVec2 second_at = w.on_screen(mesh_edge_center(*m, knife_second));
    s.key(ImGuiKey_K);
    CHECK(m->tool != nullptr);
    const auto tool_click = [&](ImVec2 at, std::size_t points) {
        s.move(at);
        for (int i = 0; i < 200 && (!m->tool || m->tool->points.size() < points); ++i) {
            glFlush();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            s.frames(1);
        }
        CHECK(m->tool && m->tool->points.size() >= points);
        if (!m->tool) return;
        s.button(0, true);
        s.button(0, false);
        s.frames(2);
    };
    tool_click(first_at, 1);
    tool_click(second_at, 2);
    CHECK(m->state()->faces == base_faces + 1 && m->history().undo_label() == "Knife Cut");
    s.key(ImGuiKey_Escape);
    CHECK(!m->tool && m->state()->faces == base_faces + 1);
    mesh_clean(m);

    // 7. While something is being typed, command keys do not reach the workspace.
    s.press("Project Browser###model.browser", {"##search"});
    CHECK(ImGui::GetIO().WantTextInput);
    const int typed_faces = m->state()->faces;
    const std::string typed_label = m->history().undo_label();
    s.key(ImGuiKey_G);
    s.key(ImGuiKey_X);
    CHECK(!m->tool && m->state()->faces == typed_faces && m->history().undo_label() == typed_label);
    s.key(ImGuiKey_Escape);
    s.frames(2);
    mesh_clean(m);

    // The properties have the Java editor's sections: Face Material only while faces are edited, Shading shut at first.
    const char* const properties = "##properties_content";
    const auto front = [&] {  // "Rigging" is in the same place
        ImGui::SetWindowFocus("Model Properties###model.properties");
        s.frames(3);
    };
    front();
    mesh_mode(s, *m, MeshMode::none);
    const float without = Session::window(properties) ? Session::window(properties)->ContentSize.y : 0;
    mesh_mode(s, *m, MeshMode::faces);
    s.frames(3);
    CHECK(Session::window(properties) && Session::window(properties)->ContentSize.y > without + 26);
    mesh_mode(s, *m, MeshMode::none);

    // 8. Smooth shades the whole model; undo returns to flat normals.
    mesh_clear_parts(s, w);
    CHECK(m->selection.empty());
    const std::int16_t* normals = nullptr;
    std::int32_t changed[2]{};
    CHECK(med_corner_normals(m->model(), &normals, changed) == MED_NONE);
    mesh_in(s, *m, properties, {"Shading"});  // opens it
    mesh_in(s, *m, properties, {"Shade Smooth"});
    normals = nullptr;
    const int normal_count = med_corner_normals(m->model(), &normals, changed);
    CHECK(normal_count > 0 && normals != nullptr);
    s.run("edit.undo");
    normals = nullptr;
    CHECK(med_corner_normals(m->model(), &normals, changed) == MED_NONE);
    mesh_clean(m);

    // 9. Save As, reopen in this workspace, and let the project remember the file.
    const std::string model_name = m->title();
    const fs::path file = root / (model_name + ".omo");
    const std::string save_dialog = "Save " + model_name + " As###file-dialog";
    s.key(ImGuiKey_S, true);
    CHECK(Session::popup(save_dialog.c_str()));
    s.key(ImGuiKey_Enter);
    CHECK(!Session::popup(save_dialog.c_str()) && m->path() == file && fs::exists(file) && !m->unsaved());
    const auto saved_bytes = read_file(file);
    CHECK(saved_bytes && *saved_bytes == m->bytes());
    const std::size_t part_count = m->state()->parts.size();
    const int face_count = m->state()->faces, triangle_count = m->state()->triangles;
    const auto same_counts = [&](const OpenMesh& x) {
        return x.state()->parts.size() == part_count && x.state()->faces == face_count && x.state()->triangles == triangle_count;
    };
    s.editor.workspaces().ask_to_close(MeshWorkspace::kId);
    m = nullptr;
    s.frames(3);
    CHECK(!s.editor.workspaces().is_open(MeshWorkspace::kId));
    CHECK(s.editor.open_path(file));
    s.frames(3);
    m = w.active();
    CHECK(m && m->path() == file && same_counts(*m));
    CHECK(s.editor.workspaces().active() == MeshWorkspace::kId);
    CHECK(!s.editor.viewer().file() || s.editor.viewer().file()->path() != file);
    s.run("project.save");
    const auto project_bytes = read_file(project_file);
    const auto saved_project = project_bytes ? ProjectFile::parse(*project_bytes) : std::nullopt;
    CHECK(saved_project && !saved_project->model().empty());
    if (saved_project) CHECK(s.editor.session().resolve(saved_project->model()) == file);
    s.run("project.close");
    CHECK(s.editor.in_hub());
    CHECK(s.editor.open_project(project_file));
    s.frames(3);
    m = w.active();
    CHECK(m && m->path() == file && same_counts(*m));
    mesh_clean(m);

    // 10. Closing a workspace with an unsaved edit asks first; Cancel keeps it open.
    front();
    mesh_in(s, *m, properties, {"Shade Smooth"});
    CHECK(m->unsaved());
    s.editor.workspaces().ask_to_close(MeshWorkspace::kId);
    s.frames(3);
    CHECK(Session::popup("Unsaved Model"));
    s.answer("Unsaved Model", "Cancel");
    CHECK(s.editor.workspaces().is_open(MeshWorkspace::kId) && w.documents()->all().size() == 1 && m->unsaved());
    s.run("edit.undo");
    CHECK(!m->unsaved());
    mesh_clean(m);

    // 11. The Model grid is independent of the Viewer grid and survives later project saves.
    mesh_in(s, *m, "Model Editor###model.view", {"Grid"});
    CHECK(!w.options().grid && s.editor.viewer().options().grid);
    s.run("project.save");
    const auto grid_bytes = read_file(project_file);
    const auto grid_project = grid_bytes ? ProjectFile::parse(*grid_bytes) : std::nullopt;
    CHECK(grid_project && !grid_project->viewport().grid);
    s.editor.workspaces().open(Viewer::kId);
    s.frames(3);
    CHECK(s.editor.viewer().options().grid);
    s.run("project.save");
    const auto grid_again_bytes = read_file(project_file);
    const auto grid_again = grid_again_bytes ? ProjectFile::parse(*grid_again_bytes) : std::nullopt;
    CHECK(grid_again && !grid_again->viewport().grid);
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    CHECK(w.active() && w.active()->path() == file);
    mesh_clean(w.active());

    // 12. Drag the saved file from the project list onto the empty model view.
    if (m) w.documents()->close(m);
    m = nullptr;
    s.frames(3);
    CHECK(w.documents()->all().empty());
    s.editor.browser().set_view(ProjectBrowser::View::list);
    s.editor.browser().refresh();
    s.frames(4);
    const std::string file_name = to_utf8(file);
    const ImGuiID file_id = Session::id("##project", {"##list", file_name.c_str(), "###file"});
    const ImGuiWindow* files = Session::window("##project");
    CHECK(files != nullptr && file_id != 0);
    ImVec2 from{};
    bool found = false;
    if (files && file_id != 0) {
        for (float y = files->InnerRect.Min.y + 2; y < files->InnerRect.Max.y && !found; y += 4) {
            const ImVec2 at{files->InnerRect.Min.x + 120, y};  // on its name
            s.move(at);
            if (GImGui->HoveredId == file_id) from = at, found = true;
        }
    }
    CHECK(found);
    const ImGuiWindow* empty_view = Session::window("Model Editor###model.view");
    CHECK(empty_view != nullptr);
    if (found && empty_view) {
        const ImVec2 to = empty_view->InnerRect.GetCenter();
        s.move(from);
        s.button(0, true);
        for (int i = 1; i <= 4; ++i) {
            const float t = static_cast<float>(i) / 4.0f;
            s.move({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t});
        }
        CHECK(ImGui::GetDragDropPayload() != nullptr);
        s.button(0, false);
        s.frames(3);
    }
    m = w.active();
    CHECK(s.editor.workspaces().active() == MeshWorkspace::kId && m && m->path() == file && same_counts(*m));
    mesh_clean(m);

    // 13. Import: options, the model opens by itself with its clips beside it, and a summary; one that cannot be read says why.
    const fs::path fixtures = fs::path(MASON_EDITOR_FIXTURES).parent_path() / "import";
    const auto import_file = [&](const char* name) {
        s.run("model.import");
        s.press("Import Model###file-dialog", {"##path"});
        s.key(ImGuiKey_A, true);
        s.type(to_utf8(fixtures / name).c_str());
        s.key(ImGuiKey_Enter);
        CHECK(Session::popup("Import Model##modelImportOptions"));
    };
    const auto finished = [&] {
        for (int i = 0; i < 500 && !Session::popup("Import Finished##modelImportSummary"); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            s.frames(1);
        }
        return Session::popup("Import Finished##modelImportSummary");
    };
    import_file("animation.gltf");
    s.answer("Import Model##modelImportOptions", "Cancel");
    CHECK(!Session::popup("Import Model##modelImportOptions") && w.active() == m);
    import_file("animation.gltf");
    s.press("Import Model##modelImportOptions", {"Vertex groups"});
    s.answer("Import Model##modelImportOptions", "Import");
    CHECK(finished() && w.active() != m && w.active()->unsaved() && w.active()->title() == "animation");
    CHECK(fs::exists(project_file.parent_path() / "Animations") && s.editor.status().contains("clip(s) saved"));
    s.answer("Import Finished##modelImportSummary", "Close");
    const OpenMesh* const imported = w.active();
    import_file("bad_json.gltf");
    s.answer("Import Model##modelImportOptions", "Import");
    CHECK(finished() && w.active() == imported && s.editor.status().starts_with("Import failed: "));
    s.answer("Import Finished##modelImportSummary", "Close");
    CHECK(!Session::popup("Import Finished##modelImportSummary"));
}
