// The scene viewer (OpenMason #207), worked through its windows, mouse and keys. What it does to a scene is compared with the Java editor
// in editor_scene_test.cpp; here every control is used once, and what the window alone decides.

static void scene_clean(const OpenScene* s) {
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(s != nullptr && !s->dragging());
}

// The panels push the scene as an ImGui ID, and the outliner each instance's.
static void scene_press(Session& s, const OpenScene& of, const char* panel, std::initializer_list<const char*> labels) {
    const ImGuiWindow* const p = Session::window(panel);
    CHECK(p != nullptr);
    if (!p) return;
    const void* const own = &of;
    ImGuiID at = ImHashData(&own, sizeof own, p->ID);
    for (const char* label : labels) at = ImHashStr(label, 0, at);
    ImGui::ActivateItemByID(at);
    s.frames(3);
}

void scenes(const AppPaths& paths, Window& window) {
    const AppPaths local{paths.config / "scenes", paths.data / "scenes"};
    const fs::path root = local.projects() / "Yard", project = root / "Yard.omp", scene_file = root / "Scenes" / "Yard.omsc";
    const auto omo = [&](const char* to, const char* from) { CHECK(write_file(root / to, *read_file(fs::path(MASON_EDITOR_FIXTURES) / "meshes" / from))); };
    omo("Well.omo", "start.omo");
    omo("Lamp.omo", "shapes-8.omo");
    Session s(local, window);
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(project, "Yard", &error) && s.editor.open_project(project));
    s.frames(6);
    MeshWorkspace& w = s.editor.models();
    SceneViewer& v = w.scenes();
    constexpr const char *kView = SceneViewer::kView, *kList = SceneViewer::kOutliner, *kFields = SceneViewer::kInspector, *kModel = "Model Editor###model.view";
    const auto shows = [](const char* panel) {
        const ImGuiWindow* const p = ImGui::FindWindowByName(panel);
        return p && p->WasActive && !p->Hidden;
    };

    // 1. A project that is new begins with the scene viewer, an empty scene in it. Nothing is unsaved.
    CHECK(shows(kView) && !shows(kModel) && shows(kList) && shows(kFields) && w.center() == MeshWorkspace::Center::scene);
    CHECK(ImGui::FindWindowByName(kView)->DockNode == ImGui::FindWindowByName(kModel)->DockNode && ImGui::FindWindowByName(kModel)->DockOrder < ImGui::FindWindowByName(kView)->DockOrder);
    CHECK(v.active() && v.active()->title() == "Untitled Scene" && !v.active()->unsaved() && s.editor.document() == v.active());
    CHECK(!s.editor.known().commands.find("scene.save")->enabled());
    // Opening a model brings the model editor to the front, opening a scene this.
    CHECK(s.editor.open_path(root / "Well.omo"));
    s.frames(6);
    CHECK(!shows(kView) && shows(kModel) && s.editor.document() == w.active());
    s.run("scene.new");
    s.frames(6);
    CHECK(shows(kView) && v.documents().all().size() == 1 && s.editor.document() == v.active());  // the untouched one is gone
    OpenScene* o = v.active();
    const auto names = [&] {
        std::string all;
        for (const SceneInstance* i : o->placed()) all += i->name + ",";
        return all;
    };
    const auto button = [&](const char* label) { scene_press(s, *o, kView, {label}); };
    const auto steps = [&] { return static_cast<const StepHistory&>(o->history()).done(); };

    // 2. The toolbar: a model by the dialog, and then every button.
    button("Add Model...");
    CHECK(Session::popup("Add Model###file-dialog"));
    s.press("Add Model###file-dialog", {"##path"});
    s.key(ImGuiKey_A, true);
    s.type(to_utf8(root / "Well.omo").c_str());
    s.key(ImGuiKey_Enter);
    CHECK(names() == "Well," && o->chosen.size() == 1 && o->first()->placed == omsc::Transform{} && o->unsaved());
    button("Duplicate");
    CHECK(names() == "Well,Well 2," && o->first()->name == "Well 2");
    button("Undo");
    CHECK(names() == "Well," && o->chosen.empty());
    button("Redo");
    CHECK(names() == "Well,Well 2,");
    const auto distance = [&] { return o->camera.distance(); };
    o->camera.set(50, 25, 315, 45);
    button("Frame All");
    const float all = distance();
    const auto middle = [&](std::size_t which) { return box_of(o->box_of(*o->placed()[which])).middle(); };
    const auto looks_at = [&](const Vec3& p) { return std::abs(o->camera.target()[0] - p[0]) + std::abs(o->camera.target()[1] - p[1]) + std::abs(o->camera.target()[2] - p[2]) < 1e-3f; };
    CHECK(all < 50 && looks_at({(middle(0)[0] + middle(1)[0]) / 2, middle(0)[1], (middle(0)[2] + middle(1)[2]) / 2}));
    o->chosen.select(o->placed()[0]->id);
    s.frames(2);
    button("Focus");
    CHECK(distance() < all && looks_at(middle(0)));
    for (const auto& [label, mode] : {std::pair{"Rotate", Gizmo::Mode::turn}, std::pair{"Scale", Gizmo::Mode::scale}, std::pair{"Move", Gizmo::Mode::move}}) {
        button(label);
        CHECK(v.gizmo().mode == mode);
    }
    button("Grid");
    button("Unrendered");
    button("Snap");
    CHECK(!o->grid && o->unrendered && o->snap && Session::id(kView, {}) != 0);
    button("Grid");
    button("Unrendered");
    o->camera.set(3, 10, 100, 45);
    button("Reset View");
    s.frames(40, 0.05f);
    CHECK(std::abs(distance() - 15) < 0.1f && std::abs(o->camera.yaw() - 315) < 0.5f);
    CHECK(v.models_on_card() == 1);  // both are the same model
    scene_clean(o);

    // 3. The mouse: a click chooses, Ctrl adds, beside everything it lets go. Not at the end of a drag, which turns the camera.
    o->transform(o->placed()[1]->id, {{4, 0, 0}, {}, {1, 1, 1}});
    o->camera.set(12, 30, 0, 45);
    o->camera.set_target({2, 0, 0});
    o->chosen.clear();
    s.frames(3);
    const auto at = [&](std::size_t which) { return v.on_screen(middle(which)); };
    const ImGuiWindow* const view = Session::window(kView);
    CHECK(view != nullptr);
    if (!view) return;
    const ImVec2 beside{view->InnerRect.Min.x + 40, view->InnerRect.Max.y - 40};
    s.click(at(0));
    CHECK(o->first() == o->placed()[0] && o->chosen.size() == 1);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    s.click(at(1));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    s.frames(1);
    CHECK(o->chosen.size() == 2 && o->first() == o->placed()[0]);
    const float yaw = o->camera.yaw();
    s.move(beside);
    s.button(0, true);
    s.move({beside.x + 40, beside.y});
    s.button(0, false);
    s.frames(2);
    CHECK(o->chosen.size() == 2 && o->camera.yaw() != yaw);
    o->camera.set(12, 30, 0, 45);
    s.click(beside);
    CHECK(o->chosen.empty());

    // 4. The gizmo: the group goes along, on the grid's steps, what is locked stays, and it is one step.
    s.key(ImGuiKey_A, true);
    CHECK(o->chosen.size() == 2);
    s.frames(2);
    const auto drag_up = [&](bool cancel) {
        const Vec3 center = v.gizmo().center();
        const ImVec2 arrow = v.on_screen({center[0], center[1] + v.gizmo().size() * 1.1f, center[2]});
        s.move(arrow);
        s.frames(1);
        s.button(0, true);
        for (int i = 1; i <= 5; ++i) s.move({arrow.x, arrow.y - 20.f * static_cast<float>(i)});
        CHECK(v.dragging() && o->dragging());
        s.run("scene.delete");  // not in the middle of it
        if (cancel) s.key(ImGuiKey_Escape);
        s.button(0, false);
        s.frames(3);
    };
    const std::size_t before = steps();
    drag_up(false);
    const float height = o->placed()[0]->placed.position[1];
    CHECK(o->placed().size() == 2 && height > 0.4f && std::abs(height / 0.25f - std::round(height / 0.25f)) < 1e-4f);
    CHECK(o->placed()[1]->placed.position[1] == height && o->placed()[1]->placed.position[0] == 4 && steps() == before + 1 && o->history().undo_label() == "Move Instances");
    drag_up(true);
    CHECK(o->placed()[0]->placed.position[1] == height && steps() == before + 1 && o->chosen.size() == 2);
    s.key(ImGuiKey_Z, true);
    CHECK(o->placed()[0]->placed.position[1] == 0 && o->placed()[1]->placed.position[1] == 0);
    s.key(ImGuiKey_Y, true);
    CHECK(o->placed()[1]->placed.position[1] == height);
    o->lock(o->placed()[0]->id, true);
    s.frames(2);
    {
        const Vec3 center = v.gizmo().center();
        const ImVec2 arrow = v.on_screen({center[0], center[1] + v.gizmo().size() * 1.1f, center[2]});
        s.move(arrow);
        s.button(0, true);
        s.move({arrow.x, arrow.y - 60});
        CHECK(!v.dragging());
        s.button(0, false);
        s.frames(2);
        CHECK(o->placed()[0]->placed.position[1] == height && o->placed()[1]->placed.position[1] == height);
    }
    o->history().undo();
    scene_clean(o);

    // 5. Its keys, which are others while the model editor is in front.
    o->camera.set(12, 30, 0, 45);
    s.key(ImGuiKey_Escape);
    CHECK(o->chosen.empty());
    s.key(ImGuiKey_E);
    CHECK(v.gizmo().mode == Gizmo::Mode::turn);
    s.key(ImGuiKey_R);
    CHECK(v.gizmo().mode == Gizmo::Mode::scale);
    s.key(ImGuiKey_W);
    CHECK(v.gizmo().mode == Gizmo::Mode::move);
    s.key(ImGuiKey_G, true);
    CHECK(!o->grid && w.options().grid);
    s.key(ImGuiKey_G, true);
    o->camera.set(50, 30, 0, 45);
    s.key(ImGuiKey_Home);
    CHECK(distance() < 50);
    o->chosen.select(o->placed()[1]->id);
    s.key(ImGuiKey_F);
    CHECK(looks_at(middle(1)));
    s.key(ImGuiKey_D, true);
    CHECK(o->placed().size() == 3 && o->first()->name == "Well 2 2");
    s.key(ImGuiKey_Delete);
    CHECK(o->placed().size() == 2 && o->chosen.empty());
    // Somebody who walks presses W, E and R by mistake.
    o->camera.set_mode(Camera::Mode::walk);
    s.move(v.on_screen({2, 0, 0}));
    s.frames(2);
    s.key(ImGuiKey_R);
    CHECK(v.gizmo().mode == Gizmo::Mode::move);
    o->camera.set_mode(Camera::Mode::orbit);

    // 6. The outliner: see, lock, choose, its menu, rename and filter.
    const std::string first = o->placed()[0]->id, second = o->placed()[1]->id;
    const auto in_list = [&](const std::string& id, const char* label) { scene_press(s, *o, kList, {id.c_str(), label}); };
    in_list(first, "O");
    CHECK(!o->instance(first)->visible && o->history().undo_label() == "Hide Instance");
    in_list(first, "-");
    in_list(first, " ###lock");
    CHECK(o->instance(first)->visible && o->instance(first)->locked);
    in_list(first, "L###lock");
    in_list(second, "Well 2###row");
    CHECK(!o->instance(first)->locked && o->chosen.first() == second);
    const auto place_of = [&](const std::string& id, const char* label) {
        const ImGuiWindow* const p = Session::window(kList);
        const void* const own = o;
        const ImGuiID wanted = ImHashStr(label, 0, ImHashStr(id.c_str(), 0, ImHashData(&own, sizeof own, p->ID)));
        for (float y = p->InnerRect.Min.y; y < p->InnerRect.Max.y; y += 4) {
            const ImVec2 to{p->InnerRect.Min.x + 100, y};
            s.move(to);
            if (GImGui->HoveredId == wanted) return to;
        }
        CHECK(!"a row under the mouse");
        return ImVec2{};
    };
    const auto choose_in_menu = [&](const std::string& id, const char* row, const char* entry) {
        s.click(place_of(id, row), 1);
        popup_press(s, entry);
    };
    o->camera.set(50, 30, 0, 45);
    choose_in_menu(first, "Well###row", "Focus");
    CHECK(o->chosen.first() == first && distance() < 50);
    choose_in_menu(first, "Well###row", "Duplicate");
    CHECK(o->placed().size() == 3);
    const std::string third = o->placed()[2]->id;
    choose_in_menu(third, "Well 3###row", "Rename");
    s.type("Old Well");
    s.key(ImGuiKey_Enter);
    CHECK(o->instance(third)->name == "Old Well" && w.center() == MeshWorkspace::Center::scene);
    choose_in_menu(third, "Old Well###row", "Rename");
    s.type("Never");
    s.key(ImGuiKey_Escape);
    CHECK(o->instance(third)->name == "Old Well" && o->placed().size() == 3);
    choose_in_menu(third, "Old Well###row", "Delete");
    CHECK(names() == "Well,Well 2,");
    scene_press(s, *o, kList, {"##sceneFilter"});
    s.type(" 2 ");
    in_list(first, "O");  // not to be seen, and so not pressed
    CHECK(o->instance(first)->visible);
    in_list(second, "O");
    CHECK(!o->instance(second)->visible);
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Backspace);
    s.key(ImGuiKey_Enter);
    s.run("edit.undo");
    CHECK(o->instance(second)->visible);
    // Two clicks look at it.
    o->camera.set(50, 30, 0, 45);
    const ImVec2 row = place_of(second, "Well 2###row");
    s.click(row);
    s.click(row);
    CHECK(o->chosen.first() == second && distance() < 50);

    // 7. The inspector: typed or dragged, a field is one step; the name; and the model's button.
    const std::size_t steps_now = steps();
    const auto type_into = [&](std::initializer_list<const char*> field, int part, const char* text) {
        const ImGuiWindow* const p = Session::window(kFields);
        const void* const own = o;
        ImGuiID id = ImHashData(&own, sizeof own, p->ID);
        for (const char* l : field) id = ImHashStr(l, 0, id);
        if (part >= 0) id = ImHashStr("", 0, ImHashData(&part, sizeof part, id));
        ImGui::ActivateItemByID(id);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;  // to type into it, not to push it with the arrows
        s.frames(3);
        s.key(ImGuiKey_A, true);
        s.type(text);
        s.key(ImGuiKey_Enter);
        s.frames(2);
    };
    type_into({"Position"}, 0, "7.5");
    CHECK(o->first()->placed.position[0] == 7.5f && steps() == steps_now + 1 && o->history().undo_label() == "Move Well 2");
    type_into({"Rotation"}, 1, "30");
    type_into({"Scale"}, 2, "2");
    CHECK(o->first()->placed.rotation[1] == 30 && o->first()->placed.scale[2] == 2 && steps() == steps_now + 3 && o->history().undo_label() == "Scale Well 2");
    s.run("edit.undo");
    CHECK(o->first()->placed.scale[2] == 1);
    type_into({"Name"}, -1, "Second");
    CHECK(o->first()->name == "Second" && o->history().undo_label() == "Rename Instance");
    scene_press(s, *o, kFields, {"Edit Model..."});
    s.frames(4);
    CHECK(shows(kModel) && !shows(kView) && w.active()->path() == root / "Well.omo");

    // 8. A model that is saved shows wherever it is placed. In front of a scene, "Save Model" saves the model, and Ctrl+S the scene.
    auto drawn = o->models().front().asset;
    w.active()->edit("Move Part", [](MeshDocument::Edit& e) {
        const std::int32_t part = 0;
        const float to[12]{0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 1, 1};
        e.check(med_parts_transform(e.model(), &part, to, 1, e.change()));
    });
    s.key(ImGuiKey_S, true);
    CHECK(!w.active()->unsaved() && o->models().front().asset != drawn && o->models().front().asset->high[1] > 2 && v.active() == o);
    drawn.reset();
    w.bring_forward(MeshWorkspace::Center::scene);
    s.frames(5);
    CHECK(v.models_on_card() == 1);  // the old one is gone from the card

    // 9. Saving: alone it asks where, in "Scenes"; with the project it finds a place by itself.
    s.key(ImGuiKey_S, true);
    CHECK(Session::popup("Save Untitled Scene As###file-dialog") && fs::is_directory(root / "Scenes"));
    s.key(ImGuiKey_A, true);
    s.type("Yard");
    s.key(ImGuiKey_Enter);
    CHECK(fs::exists(scene_file) && o->path() == scene_file && !o->unsaved() && o->title() == "Yard");
    s.run("scene.new");
    OpenScene* const other = v.active();
    CHECK(other != o && v.documents().all().size() == 2 && other->placed().empty());
    v.place(root / "Lamp.omo", {1, 0, 1});
    v.place(root / "Junk.omo", {});
    CHECK(other->placed().size() == 1 && s.editor.status().contains("Junk.omo"));
    s.run("project.save");
    CHECK(!other->unsaved() && other->path() == root / "Scenes" / "Untitled Scene.omsc" && !s.editor.session().dirty());
    const auto recorded = ProjectFile::parse(*read_file(project))->scene();
    CHECK(recorded && recorded->file == "Scenes/Untitled Scene.omsc" && recorded->center_tab == "SCENE_VIEWER");
    // It is there again, with its camera and its switches, in a project that says so.
    v.documents().activate(o);
    o->camera.set(9, -20, 77, 50);
    o->camera.set_target({1, 2, 3});
    o->unrendered = true;
    o->rename(first, "Seen");
    s.run("project.save");
    s.run("project.close");
    CHECK(v.active() && v.active()->path().empty() && !v.active()->unsaved());
    CHECK(s.editor.open_project(project));
    s.frames(6);
    o = v.active();
    CHECK(o && o->path() == scene_file && o->unrendered && o->snap && o->camera.distance() == 9 && o->camera.pitch() == -20 && o->camera.target() == (Vec3{1, 2, 3}) && o->camera.fov() == 50);
    CHECK(shows(kView));
    // One of two centre tabs, as the project has it.
    w.bring_forward(MeshWorkspace::Center::model);
    s.frames(5);
    s.run("project.save");
    CHECK(ProjectFile::parse(*read_file(project))->scene()->center_tab == "MODEL_EDITOR");
    CHECK(s.editor.open_project(project));
    s.frames(6);
    CHECK(shows(kModel) && !shows(kView) && v.active()->path() == scene_file);

    // 10. Placed by dragging it from the project's files, on the ground under the mouse and on the grid.
    w.bring_forward(MeshWorkspace::Center::scene);
    s.editor.browser().set_view(ProjectBrowser::View::list);
    s.editor.browser().refresh();
    s.frames(5);
    o = v.active();
    o->unrendered = false;
    o->camera.set(12, 40, 0, 45);
    o->camera.set_target({});
    s.frames(2);
    const std::string lamp = to_utf8(root / "Lamp.omo");
    const ImGuiID file_id = Session::id("##project", {"##list", lamp.c_str(), "###file"});
    ImVec2 from{};
    if (const ImGuiWindow* const files = Session::window("##project")) {
        for (float y = files->InnerRect.Min.y + 2; y < files->InnerRect.Max.y && from.x == 0; y += 4) {
            const ImVec2 to{files->InnerRect.Min.x + 120, y};
            s.move(to);
            if (GImGui->HoveredId == file_id) from = to;
        }
    }
    CHECK(from.x != 0);
    const ImVec2 to = v.on_screen({1.3f, 0, 1.05f});
    const std::size_t count = o->placed().size();
    s.move(from);
    s.button(0, true);
    for (int i = 1; i <= 4; ++i) s.move({from.x + (to.x - from.x) * static_cast<float>(i) / 4, from.y + (to.y - from.y) * static_cast<float>(i) / 4});
    s.button(0, false);
    s.frames(3);
    CHECK(o->placed().size() == count + 1 && o->first() && o->first()->name == "Lamp" && std::abs(o->first()->placed.position[0] - 1.25f) < 1e-4f &&
          std::abs(o->first()->placed.position[1]) < 1e-4f && std::abs(o->first()->placed.position[2] - 1) < 1e-4f);
    CHECK(s.editor.document() == o && o->history().undo_label() == "Place Lamp");
    scene_clean(o);

    // 11. In another project the scene's own copies are used, until they are imported.
    s.run("scene.save");
    CHECK(!o->unsaved());
    const fs::path far = local.projects() / "Far";
    fs::create_directories(far / "Scenes");
    fs::copy_file(scene_file, far / "Scenes" / "Yard.omsc");
    ProjectSession second_project;
    CHECK(second_project.save_as(far / "Far.omp", "Far", &error) && s.editor.open_project(far / "Far.omp") && s.editor.open_path(far / "Scenes" / "Yard.omsc"));
    s.frames(6);
    o = v.active();
    CHECK(o->path() == far / "Scenes" / "Yard.omsc" && o->wanting_import() == 2 && !o->unsaved());
    o->chosen.select(o->placed()[0]->id);
    s.frames(2);
    scene_press(s, *o, kFields, {"Edit Model..."});  // it has no file
    CHECK(shows(kView) && s.editor.status().contains("has no file to edit"));
    scene_press(s, *o, kList, {"Import to project"});
    CHECK(o->wanting_import() == 0 && fs::exists(far / "Well.omo") && fs::exists(far / "Lamp.omo") && o->unsaved());

    // 12. What is unsaved is asked about, and the menu switches the panels.
    CHECK(s.editor.document() == o);
    s.editor.workspaces().ask_to_close(MeshWorkspace::kId);
    s.frames(3);
    s.answer("Unsaved Scene", "Cancel");
    s.press("###shell", {"##MenuBar", "View"});
    popup_press(s, "Scene Outliner");
    CHECK(!v.shown().outliner && !shows(kList));
    s.press("###shell", {"##MenuBar", "View"});
    popup_press(s, "Scene Inspector");
    s.press("###shell", {"##MenuBar", "View"});
    popup_press(s, "Scene Viewer");
    CHECK(!shows(kFields) && !shows(kView) && shows(kModel) && w.center() == MeshWorkspace::Center::model);
    CHECK(s.editor.open_path(far / "Scenes" / "Yard.omsc"));  // what somebody asks for shows
    s.frames(6);
    CHECK(shows(kView));
    s.press("###shell", {"##MenuBar", "File"});
    popup_press(s, "Save Scene");
    CHECK(!o->unsaved());
    s.press("###shell", {"##MenuBar", "File"});
    popup_press(s, "Save Scene As...");
    CHECK(Session::popup("Save Yard As###file-dialog"));
    s.key(ImGuiKey_Escape);
    s.press("###shell", {"##MenuBar", "File"});
    popup_press(s, "Open Scene...");
    CHECK(Session::popup("Open Scene###file-dialog"));
    s.key(ImGuiKey_Escape);
    s.press("###shell", {"##MenuBar", "File"});
    popup_press(s, "New Scene");
    CHECK(v.active() != o && v.active()->placed().empty());
    scene_clean(v.active());
}
