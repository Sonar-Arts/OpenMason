// A model's face in the Texture Editor: opened from the model, painted there with the mouse, seen on the model, and saved with it.

// What the graphics card shows of a material's picture.
static paint::Color face_on_card(const OpenMesh& m, int material, int x, int y) {
    const auto& all = m.gpu->materials();
    const auto it = std::ranges::find(all, material, &mmd_material::id);
    CHECK(it != all.end() && it->texture);
    if (it == all.end()) return 0;
    int width = 0, height = 0;
    glBindTexture(GL_TEXTURE_2D, it->texture);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    std::vector<paint::Color> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return x < width && y < height ? pixels[static_cast<std::size_t>(y * width + x)] : 0;
}

static void face_edit(Session& s, OpenMesh& m, int face) {
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    m.selection.set_mode(MeshMode::faces);
    m.selection.choose(m, {face});
    ImGui::SetWindowFocus("Model Properties###model.properties");
    s.frames(3);
    mesh_in(s, m, "##properties_content", {"Edit Texture"});
    s.frames(2);
}

void texture_faces(const AppPaths& paths, Window& window) {
    using namespace paint;
    using P = paint::Point;
    const AppPaths local{paths.config / "faces", paths.data / "faces"};
    const fs::path root = local.projects() / "Faces";
    Session s(local, window);
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(root / "Faces.omp", "Faces", &error) && s.editor.open_project(root / "Faces.omp"));
    s.frames(4);
    MeshWorkspace& models = s.editor.models();
    TextureWorkspace& w = s.editor.textures();
    Painter& p = w.painter();
    const auto open_faces = [&] { return s.editor.faces().faces().size(); };
    const auto at = [&](P pixel) {
        const OnScreen on = w.canvas().on_screen();
        const auto xy = on.of({pixel.x + 0.5, pixel.y + 0.5});
        return ImVec2{xy[0], xy[1]};
    };
    const auto dot = [&](P pixel) {
        s.move(at(pixel));
        s.frames(1);
        s.button(0, true);
        s.button(0, false);
        s.frames(2);
    };

    // 1. A new texture of the face's size, in front, and one step in the model.
    models.create();
    OpenMesh* const m = models.active();
    const fs::path file = root / "one.omo";
    CHECK(m->save_as(file, &error) == SaveResult::saved);
    m->selection.set_mode(MeshMode::faces);
    m->selection.choose(*m, {0, 1});
    s.frames(3);
    mesh_in(s, *m, "##properties_content", {"Edit Texture"});
    CHECK(open_faces() == 0 && mesh_steps(*m) == 0);  // one face at a time
    face_edit(s, *m, 2);
    CHECK(s.editor.workspaces().active() == TextureWorkspace::kId && open_faces() == 1 && w.active() && w.active()->title() == "Face 2");
    CHECK(mesh_steps(*m) == 1 && m->history().undo_label() == "Edit Texture" && w.active()->width() == 16 && w.active()->canvas().at(4, 4) == 0xFFCCCCCCu);
    TextureDocument* const face = w.active();
    const int material = face->face()->material;

    // 2. Live: the card has each frame of a stroke, the model only the whole one.
    p.take(ToolId::pencil);
    p.color = 0xFF2040E0u;
    s.move(at({3, 3}));
    s.frames(1);
    s.button(0, true);
    s.move(at({6, 3}));
    CHECK(p.painting() && mesh_steps(*m) == 1 && face_on_card(*m, material, 5, 3) == p.color && !w.active()->unsaved());
    s.button(0, false);
    s.frames(2);
    CHECK(mesh_steps(*m) == 2 && m->history().undo_label() == "Paint Face 2" && m->unsaved());
    dot({8, 8});
    CHECK(mesh_steps(*m) == 2 && pixels_of(m->file().pictures.at(material)->image).at(8, 8) == p.color);

    // 3. The same face again is the same tab, from the model with its own undo.
    face_edit(s, *m, 2);
    CHECK(w.active() == face && open_faces() == 1 && w.documents()->all().size() == 1 && mesh_steps(*m) == 2);
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    s.key(ImGuiKey_Z, true);
    CHECK(mesh_steps(*m) == 1 && face->canvas().at(8, 8) == 0xFFCCCCCCu && face->canvas().at(5, 3) == 0xFFCCCCCCu && face_on_card(*m, material, 5, 3) == 0xFFCCCCCCu);
    s.key(ImGuiKey_Y, true);
    CHECK(mesh_steps(*m) == 2 && face->canvas().at(8, 8) == p.color && face_on_card(*m, material, 8, 8) == p.color);
    s.run("texture.open");
    s.key(ImGuiKey_Z, true);
    CHECK(face->canvas().at(8, 8) == 0xFFCCCCCCu && face->canvas().at(5, 3) == p.color && mesh_steps(*m) == 3);
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    CHECK(face_on_card(*m, material, 8, 8) == 0xFFCCCCCCu);
    mesh_clean(m);

    // 4. Another size, by the menu and its dialog. Something moved in the texture is put down before the model goes back.
    s.run("texture.open");
    const ImGuiWindow* const menus = Session::window("##texture-menus");
    CHECK(menus != nullptr);
    ImGui::ActivateItemByID(ImHashStr("Edit", 0, ImHashStr("##MenuBar", 0, menus->ID)));
    s.frames(3);
    popup_press(s, "Resize Face Texture...");
    CHECK(GImGui->OpenPopupStack.Size == 1);
    popup_press(s, "Width");
    s.key(ImGuiKey_A, true);
    s.type("32");
    s.key(ImGuiKey_Tab);
    popup_press(s, "Apply");
    CHECK(GImGui->OpenPopupStack.Size == 0 && face->width() == 32 && face->height() == 16 && m->history().undo_label() == "Resize Face Texture");
    CHECK(face->canvas().at(10, 3) == p.color && !face->history().can_undo());
    p.take(ToolId::rectangle);
    s.frames(1);
    face->select(Selection::rectangle(6, 3, 13, 3));
    p.take(ToolId::move);
    s.move(at({8, 3}));
    s.frames(1);
    s.button(0, true);
    s.move(at({8, 10}));
    s.button(0, false);
    CHECK(p.moving().floats());
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    s.run("edit.undo");
    CHECK(face->width() == 16 && !p.moving().active() && face->canvas().at(5, 3) == p.color);
    mesh_clean(m);

    // 5. Two models with the same faces, and a texture of its own beside them: each keeps to itself.
    models.create();
    OpenMesh* const other = models.active();
    CHECK(other != m);
    face_edit(s, *other, 2);
    CHECK(w.active() != face && open_faces() == 2 && w.active()->face()->material == material);
    p.take(ToolId::pencil);
    dot({1, 1});
    CHECK(mesh_steps(*other) == 2 && pixels_of(m->file().pictures.at(material)->image).at(1, 1) != p.color);
    w.create(16, 16);
    face_edit(s, *other, 3);
    CHECK(open_faces() == 3 && w.documents()->all().size() == 4);

    // A face that loses its material closes its texture; so does a model that goes, without a question about them.
    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    m->selection.set_mode(MeshMode::faces);
    other->selection.choose(*other, {3});
    s.frames(3);
    mesh_in(s, *other, "##properties_content", {"Clear"});
    CHECK(open_faces() == 2 && w.documents()->all().size() == 3);
    models.documents()->close(other);
    s.frames(3);
    CHECK(open_faces() == 1 && w.documents()->all().size() == 2 && GImGui->OpenPopupStack.Size == 0);

    // 6. Closing the texture saves the model; the whole workspace, too.
    s.run("texture.open");
    w.documents()->activate(face);
    s.frames(2);
    dot({12, 12});
    CHECK(m->unsaved());
    w.close_active();
    s.frames(3);
    CHECK(open_faces() == 0 && !m->unsaved() && s.editor.status() == "Saved one");
    CHECK(pixels_of(MeshDocument(file).file().pictures.at(material)->image).at(12, 12) == p.color);
    face_edit(s, *m, 2);
    dot({13, 12});
    CHECK(open_faces() == 1 && m->unsaved());
    s.editor.workspaces().ask_to_close(TextureWorkspace::kId);
    s.frames(4);
    CHECK(open_faces() == 0 && !w.active() && !s.editor.workspaces().is_open(TextureWorkspace::kId) && !m->unsaved());
    CHECK(pixels_of(MeshDocument(file).file().pictures.at(material)->image).at(13, 12) == p.color);

    // 7. A model without a file asks where to, as the Java editor does; another project takes all of it along.
    models.create();
    face_edit(s, *models.active(), 1);
    w.close_active();
    s.frames(3);
    CHECK(Session::popup(("Save " + models.active()->title() + " As###file-dialog").c_str()));
    s.key(ImGuiKey_Escape);
    face_edit(s, *models.active(), 1);
    p.take(ToolId::move);
    CHECK(open_faces() == 1 && s.editor.open_project(root / "Faces.omp"));
    s.run("texture.open");
    CHECK(open_faces() == 0 && w.documents()->all().size() == 1 && !w.active()->face());
}
