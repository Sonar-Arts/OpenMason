// The Rigging panel, worked through its rows, buttons and fields, and what it has in the view.

// A list in the section with this ID, scrolled to: ImGui leaves out what is in a list that is out of sight.
static ImGuiWindow* rig_list(Session& s, const char* section, const char* list) {
    ImGui::SetWindowFocus("Rigging###model.rigging");
    s.frames(3);
    ImGuiWindow* const content = rig_window();
    if (!content) return nullptr;
    const ImGuiID id = ImHashStr(list, 0, ImHashStr(section, 0, content->ID));
    for (ImGuiWindow* w : GImGui->Windows) {
        if (!w->WasActive || w->ChildId != id) continue;
        ImGui::SetScrollY(content, std::max(0.f, content->Scroll.y + w->Pos.y - content->InnerRect.Min.y - 60));
        s.frames(3);
        return w;
    }
    return nullptr;
}

// "[1]" is the second number of a field with several.
static ImGuiID rig_id(const ImGuiWindow* in, std::initializer_list<const char*> labels) {
    ImGuiID at = in ? in->ID : 0;
    for (const char* label : labels) {
        const int place = label[0] == '[' ? label[1] - '0' : -1;
        at = place < 0 ? ImHashStr(label, 0, at) : ImHashStr("", 0, ImHashData(&place, sizeof place, at));
    }
    return at;
}

// Scrolls to the widget and says where it is. ImGui keeps the rectangle of what the keyboard is on.
static ImRect rig_rect(Session& s, ImGuiWindow* in, std::initializer_list<const char*> labels) {
    CHECK(in != nullptr);
    if (!in) return {};
    ImGui::SetWindowFocus("Rigging###model.rigging");
    s.frames(2);
    const ImGuiID id = rig_id(in, labels);
    ImRect r;
    for (int i = 0; i < 2; ++i) {
        ImGui::FocusWindow(in);
        ImGui::SetNavID(id, ImGuiNavLayer_Main, 0, {});
        s.frames(2);
        r = ImGui::WindowRectRelToAbs(in, in->NavRectRel[0]);
        ImGuiWindow* const content = rig_window();
        if (i == 0) ImGui::SetScrollY(content, std::max(0.f, content->Scroll.y + r.Min.y - content->InnerRect.GetCenter().y));
        s.frames(2);
    }
    CHECK(GImGui->NavIdIsAlive && r.GetWidth() > 1);
    return r;
}

static void rig_drag_field(Session& s, ImGuiWindow* in, std::initializer_list<const char*> labels, float by) {
    const ImVec2 at = rig_rect(s, in, labels).GetCenter();
    s.move(at);
    s.button(0, true);
    for (int i = 1; i <= 4; ++i) s.move({at.x + by * static_cast<float>(i) / 4, at.y});
    s.button(0, false);
    s.frames(2);
}

static void rig_type(Session& s, ImGuiWindow* in, std::initializer_list<const char*> labels, const char* text, bool enter) {
    CHECK(in != nullptr);
    if (!in) return;
    ImGui::ActivateItemByID(rig_id(in, labels));
    s.frames(3);
    s.key(ImGuiKey_A, true);
    s.type(text);
    if (enter) s.key(ImGuiKey_Enter);
    s.frames(2);
}

static void rig_push(Session& s, ImGuiWindow* in, std::initializer_list<const char*> labels) {
    CHECK(in != nullptr);
    if (!in) return;
    ImGui::ActivateItemByID(rig_id(in, labels));
    s.frames(3);
}

// A row onto another one.
static void rig_drop(Session& s, std::initializer_list<const char*> what, std::initializer_list<const char*> onto) {
    ImGuiWindow* const w = rig_window();
    const ImRect to = rig_rect(s, w, onto), from = rig_rect(s, w, what);
    // Both rows are near the top, where the second look scrolls nothing.
    const ImVec2 a{from.Min.x + 20, from.GetCenter().y}, b{to.Min.x + 20, to.GetCenter().y};
    s.move(a);
    s.button(0, true);
    for (int i = 1; i <= 4; ++i) s.move({a.x + (b.x - a.x) * static_cast<float>(i) / 4, a.y + (b.y - a.y) * static_cast<float>(i) / 4});
    CHECK(ImGui::GetDragDropPayload() != nullptr);
    s.frames(1);
    s.button(0, false);
    s.frames(3);
}

static void rig_menu(Session& s, std::initializer_list<const char*> row, const char* item) {
    const ImRect r = rig_rect(s, rig_window(), row);
    s.click({r.Min.x + 20, r.GetCenter().y}, 1);
    popup_press(s, item);
}

static void gizmo_drag(Session& s, MeshWorkspace& w, float by) {
    Vec3 arrow = w.gizmo().center();
    arrow[0] += 1.5f * w.gizmo().size() * 0.75f;
    s.move(w.on_screen(arrow));
    s.frames(1);
    CHECK(w.gizmo().hovered() == Gizmo::Handle::x);
    s.button(0, true);
    CHECK(w.gizmo().dragging());
    for (int i = 1; i <= 3; ++i) {
        Vec3 at = arrow;
        at[0] += by * static_cast<float>(i) / 3;
        s.move(w.on_screen(at));
    }
    s.button(0, false);
    s.frames(2);
}

void rigging(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path project_file = paths.projects() / "Rig UI" / "Rig UI.omp";
    ProjectSession fresh;
    std::string error;
    CHECK(fresh.save_as(project_file, "Rig UI", &error) && s.editor.open_project(project_file));
    MeshWorkspace& w = s.editor.models();
    OpenMesh* const m = w.active();
    CHECK(m != nullptr);
    if (!m) return;
    w.bring_forward(MeshWorkspace::Center::model);  // a project that is new begins with the scene viewer
    ImGui::GetIO().MouseDoubleClickTime = 0;  // two fields are dragged at the same place on screen
    m->camera.set(6, 30, 30, 45);
    s.frames(3);
    const auto now = [&] { return m->state(); };
    const auto undo = [&] { s.run("edit.undo"); };
    const auto redo = [&] { s.run("edit.redo"); };
    const std::string block = now()->parts[0].id, block_name = now()->parts[0].name;
    ImGui::SetWindowFocus("Rigging###model.rigging");
    s.frames(3);
    CHECK(rig_window() != nullptr);

    // 1. Bones: two, the second with a name, then one hangs from the other, a part from a bone and a bone from a part, and back.
    rig_press(s, {"+ Bone"});
    s.press("##pane", {"Add Bone"});
    CHECK(now()->bones.size() == 1 && !Session::window("##pane") && m->bone == now()->bones[0].id && m->parts.empty());
    rig_press(s, {"+ Bone"});
    s.press("##pane", {"##add_bone_name"});
    s.type("tip_l");
    s.press("##pane", {"Add Bone"});
    CHECK(now()->bones.size() == 2 && now()->bones[1].name == "tip_l");
    if (now()->bones.size() != 2) return;
    const std::string root = now()->bones[0].id, root_name = now()->bones[0].name, tip = now()->bones[1].id;
    int steps = mesh_steps(*m);
    rig_drop(s, {tip.c_str(), "tip_l"}, {root.c_str(), root_name.c_str()});
    CHECK(now()->bones[1].parent == root && mesh_steps(*m) == steps + 1);
    undo();
    CHECK(now()->bones[1].parent.empty());
    redo();
    CHECK(now()->bones[1].parent == root);
    rig_drop(s, {block.c_str(), block_name.c_str()}, {root.c_str(), root_name.c_str()});
    CHECK(now()->parts[0].parent == root);
    rig_menu(s, {root.c_str(), block.c_str(), block_name.c_str()}, "Detach to root");
    CHECK(now()->parts[0].parent.empty());
    rig_menu(s, {root.c_str(), tip.c_str(), "tip_l"}, "Detach to root");
    CHECK(now()->bones[1].parent.empty());
    rig_drop(s, {tip.c_str(), "tip_l"}, {block.c_str(), block_name.c_str()});
    CHECK(now()->bones[1].parent == block);
    rig_menu(s, {block.c_str(), tip.c_str(), "tip_l"}, "Delete");
    CHECK(now()->bones.size() == 1);
    undo();
    CHECK(now()->bones.size() == 2 && now()->bones[1].parent == block);
    undo();
    CHECK(now()->bones[1].parent.empty());

    // 2. The chosen bone's numbers and its gizmo: a drag is one step.
    rig_press(s, {tip.c_str(), "tip_l"});
    CHECK(m->bone == tip);
    steps = mesh_steps(*m);
    for (const char* group : {"Origin", "Position", "Rotation", "Endpoint"}) {
        const auto before = now()->bones[1].placed;
        rig_drag_field(s, rig_window(), {group, "##y"}, 40);
        CHECK(now()->bones[1].placed != before && mesh_steps(*m) == ++steps);
    }
    rig_type(s, rig_window(), {"Name"}, "arm_l", true);
    CHECK(now()->bones[1].name == "arm_l" && mesh_steps(*m) == steps + 1);
    const auto bone_before = now()->bones[1].placed;
    steps = mesh_steps(*m);
    m->camera.set(12, 30, 30, 45);
    s.frames(3);
    gizmo_drag(s, w, 0.6f);
    CHECK(now()->bones[1].placed[3] != bone_before[3] && now()->bones[1].placed[4] == bone_before[4] && mesh_steps(*m) == steps + 1);
    CHECK(m->history().undo_label() == "Move Bone");
    undo();
    CHECK(now()->bones[1].placed == bone_before);
    w.shows_bones() = true;
    s.frames(2);
    w.shows_bones() = false;

    // 3. Sockets: one with the button, one on a face; the list, the numbers, the gizmo, the menus.
    rig_press(s, {block.c_str(), block_name.c_str()});
    rig_press(s, {"+ Socket"});
    CHECK(now()->sockets.size() == 1 && m->socket == now()->sockets[0].id && now()->sockets[0].part == block && m->bone.empty());
    const std::string first = now()->sockets[0].id, first_name = now()->sockets[0].name;
    mesh_mode(s, *m, MeshMode::faces);
    const int top = mesh_face(*m, 0, 1, 1);
    m->selection.choose(*m, {top});
    ImGui::SetWindowFocus("Model Properties###model.properties");
    s.frames(3);
    CHECK(top >= 0);
    mesh_in(s, *m, "##properties_content", {"Add Socket"});
    CHECK(now()->sockets.size() == 2 && m->socket == now()->sockets[1].id && now()->sockets[1].placed[1] > 0.4f);
    undo();
    CHECK(now()->sockets.size() == 1 && m->socket.empty());
    mesh_mode(s, *m, MeshMode::none);
    rig_press(s, {"list", first.c_str(), first_name.c_str()});
    CHECK(m->socket == first);
    steps = mesh_steps(*m);
    for (const char* group : {"Position", "Rotation", "Scale"}) {
        const auto before = now()->sockets[0].placed;
        rig_drag_field(s, rig_window(), {group, "##z"}, 40);
        CHECK(now()->sockets[0].placed != before && mesh_steps(*m) == ++steps);
    }
    rig_rect(s, rig_window(), {"Parent Part"});  // the list closes when its field is out of sight
    rig_press(s, {"Parent Part"});
    popup_press(s, "(model root)");
    CHECK(now()->sockets[0].part.empty() && m->history().undo_label() == "Attach Socket");
    undo();
    CHECK(now()->sockets[0].part == block);
    const auto socket_before = now()->sockets[0].placed;
    steps = mesh_steps(*m);
    gizmo_drag(s, w, 0.6f);
    CHECK(now()->sockets[0].placed[0] != socket_before[0] && mesh_steps(*m) == steps + 1);
    rig_press(s, {"Copy"});
    CHECK(std::string_view(ImGui::GetClipboardText()) == first);
    rig_menu(s, {"list", first.c_str(), first_name.c_str()}, "Copy Name");
    CHECK(ImGui::GetClipboardText() == first_name);
    // Another model at it, to look at.
    rig_menu(s, {"list", first.c_str(), first_name.c_str()}, "Test Model...");
    s.press("Attachable Model###file-dialog", {"##path"});
    s.key(ImGuiKey_A, true);
    s.type(to_utf8(fs::path(MASON_EDITOR_FIXTURES) / "rigging" / "bones-6.omo").c_str());
    s.key(ImGuiKey_Enter);
    CHECK(m->tests.size() == 1 && m->tests.contains(first) && m->tests.at(first)->gpu && m->tests.at(first)->label == "bones-6.omo" && !m->busy());
    rig_menu(s, {block.c_str(), first.c_str(), first_name.c_str()}, "Clear Test (bones-6.omo)");
    CHECK(m->tests.empty() && mesh_steps(*m) == steps + 1);
    rig_menu(s, {block.c_str(), first.c_str(), first_name.c_str()}, "Copy ID");
    CHECK(ImGui::GetClipboardText() == first);
    rig_menu(s, {block.c_str(), first.c_str(), first_name.c_str()}, "Delete");
    CHECK(now()->sockets.empty());
    undo();
    CHECK(now()->sockets.size() == 1);
    mesh_clean(m);

    // 4. Weights: bound, cleaned up, and painted.
    CHECK(now()->parts[0].weighted == 0);
    rig_press(s, {"skin", "All parts"});
    rig_push(s, rig_list(s, "skin", "##skin_bones"), {root.c_str(), root_name.c_str()});
    CHECK(m->left_out.size() == 1);
    rig_press(s, {"skin", "All"});
    CHECK(m->left_out.empty());
    rig_press(s, {"skin", "None"});
    CHECK(m->left_out.size() == 2);
    rig_press(s, {"skin", "Auto Weights"});
    CHECK(now()->parts[0].weighted == 0);  // no bone, nothing to press
    rig_press(s, {"skin", "All"});
    rig_press(s, {"skin", "Auto Weights"});
    CHECK(now()->parts[0].weighted == now()->parts[0].vertices && m->skin_said.text.starts_with("Auto Weights: ") && !m->skin_said.error);
    rig_press(s, {"skin", "Rigid (nearest bone)"});
    rig_press(s, {"skin", "Auto Weights"});
    rig_press(s, {"skin", "Rigid (nearest bone)"});
    for (const auto& [button, said] : {std::pair{"Normalize", "Normalize Weights: "}, {"Prune", "Prune Weights: "}, {"Mirror", "Mirror Weights: "}, {"Clear Weights", "Clear Weights: "}}) {
        rig_press(s, {"skin", button});
        CHECK(m->skin_said.text.starts_with(said) && !m->skin_said.error);
    }
    CHECK(now()->parts[0].weighted == 0);
    rig_press(s, {"skin", "Undo"});
    CHECK(now()->parts[0].weighted > 0);
    rig_press(s, {"skin", "Redo"});
    CHECK(now()->parts[0].weighted == 0);

    // A mesh with many vertices, of which the brush reaches a few.
    rig_press(s, {"+ Part"});
    s.press("##pane", {"Sphere"});
    s.press("##pane", {"Add Part"});
    CHECK(now()->parts.size() == 2);
    if (now()->parts.size() != 2) return;
    m->camera.set(4, 30, 30, 45);
    m->camera.set_target({now()->parts[1].placed[3], now()->parts[1].placed[4], now()->parts[1].placed[5]});  // it stands beside the block
    rig_press(s, {block.c_str(), " U "});
    CHECK(now()->parts[0].locked);
    rig_press(s, {block.c_str(), " L "});
    rig_press(s, {block.c_str(), " o "});
    CHECK(!now()->parts[0].locked && !now()->parts[0].visible);
    rig_press(s, {"skin", "###paint"});
    CHECK(m->brush.on());
    m->brush.radius = 0.12f;
    m->brush.joint = tip;
    s.frames(3);
    CHECK(m->heat != nullptr);
    if (!m->heat) return;
    const std::size_t whole = m->heat->sent();
    const ImGuiWindow* const view = Session::window("Model Editor###model.view");
    // At the vertex of the sphere that is nearest to the camera.
    const Mat4 to_eye = m->camera.view();
    std::int32_t nearest = -1;
    float depth = -1e9f;
    for (std::int32_t v = 0; v < now()->vertices; ++v) {
        const Vec3 p = mesh_position(*m, v);
        const float z = to_eye[2] * p[0] + to_eye[6] * p[1] + to_eye[10] * p[2] + to_eye[14];
        if (std::abs(p[0] - now()->parts[1].placed[3]) < 0.6f && z > depth) nearest = v, depth = z;
    }
    const ImVec2 on = w.on_screen(mesh_position(*m, nearest));
    // The first weights of a part are new to it: the stroke that is measured is the second one.
    const auto stroke = [&] {
        s.move(on);
        s.frames(1);
        s.button(0, true);
        CHECK(m->brush.painting() && m->busy());
        for (int i = 1; i <= 6; ++i) s.move({on.x + 3 * static_cast<float>(i), on.y + 2 * static_cast<float>(i)});
        s.button(0, false);
        s.frames(2);
        CHECK(!m->brush.painting() && !m->busy());
    };
    steps = mesh_steps(*m);
    stroke();
    CHECK(mesh_steps(*m) == steps + 1 && m->history().undo_label() == "Paint Weights");
    const std::size_t before_stroke = m->heat->sent();
    stroke();
    const std::size_t of_stroke = m->heat->sent() - before_stroke;
    std::printf("  a stroke sent %zu bytes, the model %zu\n", of_stroke, whole);
    CHECK(of_stroke > 0 && of_stroke * 4 < whole);
    undo();
    undo();
    CHECK(mesh_steps(*m) == steps);
    // Beside the mesh the button turns the camera.
    const float yaw = m->camera.yaw();
    s.move({view->InnerRect.Max.x - 40, view->InnerRect.Max.y - 60});
    s.frames(1);
    s.button(0, true);
    s.move({view->InnerRect.Max.x - 100, view->InnerRect.Max.y - 60});
    s.button(0, false);
    s.frames(10, 0.05f);
    CHECK(m->camera.yaw() != yaw && mesh_steps(*m) == steps);
    s.run("model.paint");
    CHECK(!m->brush.on() && !m->heat);
    rig_press(s, {block.c_str(), " - "});
    CHECK(now()->parts[0].visible);
    mesh_clean(m);

    // 5. Shape keys: begun, cancelled, captured, shown, named, bounded, ordered, removed.
    rig_press(s, {"keys", "New Shape Key"});
    CHECK(med_key_begun(m->model()));
    rig_press(s, {"keys", "Capture"});
    CHECK(m->key_said.error && now()->keys.empty());  // nothing moved
    rig_press(s, {"keys", "Cancel"});
    CHECK(!med_key_begun(m->model()));
    const auto capture = [&](const char* name) {
        rig_press(s, {"keys", "New Shape Key"});
        const std::int32_t vertex = 0;
        const Vec3 was = mesh_position(*m, vertex);
        m->edit("Move Vertices", [&](MeshDocument::Edit& e) {
            const std::array<float, 3> to{was[0], was[1] + 0.5f, was[2]};
            e.check(med_move_vertices(e.model(), &vertex, to.data(), 1, e.change()));
            e.check(med_commit(e.model(), e.change()));
            e.check(med_parts_take_vertices(e.model(), &vertex, 1));
        });
        rig_type(s, rig_window(), {"keys", "Name##new"}, name, false);
        rig_press(s, {"keys", "Capture"});
        CHECK(!m->key_said.error && m->key == name && mesh_position(*m, vertex) == was);
    };
    capture("smile");
    capture("frown");
    CHECK(now()->keys.size() == 2 && m->preview.value(now()->keys[1]) == 1);
    if (now()->keys.size() != 2) return;
    rig_push(s, rig_list(s, "keys", "##list"), {"smile", "smile"});
    CHECK(m->key == "smile");
    {
        const ImRect r = rig_rect(s, rig_list(s, "keys", "##list"), {"smile", "##value"});
        s.click({r.Min.x + r.GetWidth() * 0.4f, r.GetCenter().y});
        const float shown = m->preview.value(now()->keys[0]);
        CHECK(shown > 0.2f && shown < 0.6f);
    }
    rig_press(s, {"keys", "Reset preview"});
    CHECK(m->preview.value(now()->keys[0]) == now()->keys[0].value);
    rig_drag_field(s, rig_window(), {"keys", "smile", "Default"}, 40);
    CHECK(now()->keys[0].value > 0);
    const float high = now()->keys[0].high;
    rig_drag_field(s, rig_window(), {"keys", "smile", "Range", "[1]"}, 40);
    CHECK(now()->keys[0].high > high);
    rig_press(s, {"keys", "smile", "Down"});
    CHECK(now()->keys[1].name == "smile");
    rig_press(s, {"keys", "smile", "Up"});
    CHECK(now()->keys[0].name == "smile");
    rig_type(s, rig_window(), {"keys", "smile", "Name"}, "frown", true);
    CHECK(m->key_said.error && now()->keys[0].name == "smile");
    rig_type(s, rig_window(), {"keys", "smile", "Name"}, "grin", true);
    CHECK(now()->keys[0].name == "grin" && m->key == "grin");
    rig_press(s, {"keys", "grin", "Remove"});
    CHECK(now()->keys.size() == 1 && m->key.empty());
    rig_press(s, {"keys", "Undo"});
    CHECK(now()->keys.size() == 2);
    rig_press(s, {"keys", "Redo"});
    CHECK(now()->keys.size() == 1);
    mesh_clean(m);

    // 6. Vertex groups: made of what is chosen, more and fewer vertices, chosen again, hidden, named, ordered, deleted.
    mesh_mode(s, *m, MeshMode::vertices);
    m->selection.choose(*m, {0, 1, 2});
    rig_type(s, rig_window(), {"groups", "##new_name"}, "hem", false);
    rig_press(s, {"groups", "New Group"});
    CHECK(now()->groups.size() == 1 && m->group == "hem" && !m->group_said.error);
    rig_type(s, rig_window(), {"groups", "##new_name"}, "cuff", false);
    rig_press(s, {"groups", "New Group"});
    CHECK(now()->groups.size() == 2);
    if (now()->groups.size() != 2) return;
    rig_press(s, {"groups", "New Group"});
    CHECK(m->group_said.error && now()->groups.size() == 2);
    rig_push(s, rig_list(s, "groups", "##list"), {"hem", "###row"});
    CHECK(m->group == "hem");
    const int rows = now()->groups[0].rows;
    m->selection.choose(*m, {3});
    rig_press(s, {"groups", "hem", "Assign"});
    CHECK(now()->groups[0].rows > rows);
    rig_press(s, {"groups", "hem", "Remove"});
    CHECK(now()->groups[0].rows == rows);
    rig_press(s, {"groups", "hem", "Select"});
    CHECK(m->selection.chosen().size() == 3 && m->selection.has(0) && !m->selection.has(3));
    mesh_mode(s, *m, MeshMode::none);
    rig_press(s, {"groups", "hem", "Select"});
    CHECK(m->selection.mode() == MeshMode::none && m->group_said.text == "0 vertices selected");
    rig_push(s, rig_list(s, "groups", "##list"), {"hem", "Hide"});
    CHECK(m->preview.hides("hem"));
    rig_push(s, rig_list(s, "groups", "##list"), {"hem", "Hide"});
    CHECK(!m->preview.hides("hem"));
    rig_press(s, {"groups", "hem", "Down"});
    CHECK(now()->groups[1].name == "hem");
    rig_press(s, {"groups", "hem", "Up"});
    CHECK(now()->groups[0].name == "hem");
    rig_type(s, rig_window(), {"groups", "hem", "Name"}, "edge", true);
    CHECK(now()->groups[0].name == "edge" && m->group == "edge");
    rig_press(s, {"groups", "edge", "Delete"});
    CHECK(now()->groups.size() == 1 && m->group.empty());
    rig_press(s, {"groups", "Undo"});
    CHECK(now()->groups.size() == 2);
    rig_press(s, {"groups", "Redo"});
    CHECK(now()->groups.size() == 1);
    mesh_clean(m);
}
