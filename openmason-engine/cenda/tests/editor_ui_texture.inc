// The Texture Editor (OpenMason #208), worked through its windows, mouse and keys. What the tools do to pixels is compared with the Java
// editor in editor_texture_test.cpp; here is what the window decides: where the mouse paints, keys, tabs, menus, files.

#include "editor_ui_texture_color.inc"
#include "editor_ui_texture_faces.inc"
#include "editor_ui_texture_panels.inc"

namespace {

// A plugin with entries for the Texture Editor's own menu.
fs::path texture_plugin(const fs::path& folder) {
    CHECK(write_file(folder / "packer" / "plugin.json", R"({"id": "packer", "version": "1.0", "api": "1.2", "logic": "packer.lua", "contributes": {
        "commands": [{"id": "packer.pack", "title": "Pack..."}, {"id": "packer.show", "title": "Show Packs"}],
        "textureActions": [{"command": "packer.show", "order": 20, "separator": true, "needsTexture": false}, {"command": "packer.pack", "order": 10}]}})"));
    CHECK(write_file(folder / "packer" / "packer.lua", R"(
mason.command("packer.pack", function()
  local t = mason.texture.current()
  mason.editor.status { text = "packs " .. t.name .. " " .. t.width .. "x" .. t.height .. (t.path ~= "" and " from a file" or "") }
end)
mason.command("packer.show", function() mason.editor.status { text = mason.texture.current() and "something" or "nothing" } end)
)"));
    return folder;
}

}  // namespace

void textures(const AppPaths& paths, Window& window) {
    using namespace paint;
    using P = paint::Point;
    const AppPaths local{paths.config / "textures", paths.data / "textures"};
    const fs::path root = local.projects() / "Tiles";
    const fs::path fixtures = fs::path(MASON_EDITOR_FIXTURES) / "textures";
    for (const char* file : {"three-16x16.omt", "names-24x16.omt", "leaf-10x6.png"}) CHECK(write_file(root / file, *read_file(fixtures / file)));
    Session s(local, window, {texture_plugin(local.plugins())});
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(root / "Tiles.omp", "Tiles", &error) && s.editor.open_project(root / "Tiles.omp"));
    s.frames(4);
    TextureWorkspace& w = s.editor.textures();
    Painter& p = w.painter();
    ImGuiIO& io = ImGui::GetIO();
    const auto shows = [](const char* panel) {
        const ImGuiWindow* const shown = ImGui::FindWindowByName(panel);
        return shown && shown->WasActive && !shown->Hidden;
    };
    const auto at = [&](P pixel) {
        const OnScreen on = w.canvas().on_screen();
        const auto xy = on.of({pixel.x + 0.5, pixel.y + 0.5});
        return ImVec2{xy[0], xy[1]};
    };
    const auto drag = [&](std::initializer_list<P> way, int button = 0) {
        s.move(at(*way.begin()));
        s.frames(1);
        s.button(button, true);
        for (const P& to : way) s.move(at(to));
        s.button(button, false);
        s.frames(1);
    };
    const auto pixel = [&](P of) { return w.active()->canvas().at(of.x, of.y); };

    // 1. From the Tools menu it comes with something to paint on; every panel has its place.
    s.run("texture.open");
    CHECK(s.editor.workspaces().active() == TextureWorkspace::kId && w.active() && w.active()->title() == "Untitled-1" && w.active()->width() == 16);
    CHECK(shows(TextureWorkspace::kCanvas) && shows(TextureWorkspace::kLayers) && !shows(TextureWorkspace::kNoise) && !shows(TextureWorkspace::kSymmetry));
    CHECK(!w.active()->unsaved() && s.editor.document() == w.active() && p.tool().id() == ToolId::grabber);
    s.run("texture.open");
    CHECK(w.documents()->all().size() == 1);

    // 2. The mouse paints where it points, one step a stroke.
    p.take(ToolId::pencil);
    drag({{2, 2}, {5, 2}});
    CHECK(pixel({2, 2}) == p.color && pixel({5, 2}) == p.color && pixel({6, 2}) == 0 && w.active()->unsaved());
    CHECK((w.canvas().hovered() == std::optional(P{5, 2})));
    s.key(ImGuiKey_Z, true);
    CHECK(pixel({2, 2}) == 0 && !w.active()->unsaved());
    s.key(ImGuiKey_Y, true);
    CHECK(pixel({2, 2}) == p.color);
    // What is let go beside the canvas ends when the mouse is back over it.
    drag({{8, 8}, {8, 30}});
    CHECK(pixel({8, 8}) == p.color && w.active()->history().can_undo());

    // 3. The view: wheel, keys, middle button, grabber.
    const auto zoom = [&] { return w.active()->view.zoom; };
    s.move(at({8, 8}));
    io.AddMouseWheelEvent(0, 1);
    s.frames(2);
    CHECK(std::abs(zoom() - 9.6f) < 1e-3f);
    io.AddMouseWheelEvent(0, -1);
    s.frames(2);
    CHECK(std::abs(zoom() - 8) < 1e-3f);
    s.key(ImGuiKey_Equal);
    s.key(ImGuiKey_KeypadAdd);
    CHECK(std::abs(zoom() - 11.52f) < 1e-3f);
    s.key(ImGuiKey_Minus);
    s.key(ImGuiKey_KeypadSubtract);
    CHECK(std::abs(zoom() - 8) < 1e-3f);
    for (const int button : {2, 0}) {
        if (button == 0) p.take(ToolId::grabber);
        const ImVec2 from = at({8, 8});
        s.move(from);
        s.button(button, true);
        s.frames(1);
        s.move({from.x + 30, from.y + 10});
        s.button(button, false);
        CHECK(w.active()->view.pan_x == 30 && w.active()->view.pan_y == 10);
        s.key(button == 2 ? ImGuiKey_0 : ImGuiKey_Keypad0);
        CHECK(w.active()->view.pan_x == 0 && zoom() == 8);
    }
    const bool grid = w.shows_grid();
    s.run("texture.toggle_grid");
    CHECK(w.shows_grid() != grid);
    s.run("texture.toggle_grid");

    // 4. Select, copy, paste, move, confirm, all by mouse and keys.
    p.take(ToolId::rectangle);
    drag({{2, 2}, {5, 3}});
    CHECK(w.active()->has_selection() && (w.active()->selection()->bounds() == paint::Box{2, 2, 4, 2}));
    w.active()->view.set_zoom(24);  // else a corner's grip is nearer than the pixels beside it
    s.frames(2);
    s.key(ImGuiKey_C, true);
    s.key(ImGuiKey_V, true);
    CHECK(p.pasting() && p.tool().id() == ToolId::move);
    drag({{2, 2}, {2, 10}});
    CHECK(p.moving().floats() && pixel({3, 10}) == 0 && p.shown()->at(3, 10) == p.color);
    s.key(ImGuiKey_Enter);
    CHECK(!p.pasting() && p.tool().id() == ToolId::rectangle && pixel({3, 10}) == p.color && pixel({2, 2}) == p.color);
    s.key(ImGuiKey_X, true);
    CHECK(pixel({3, 10}) == 0);
    s.run("edit.undo");
    s.key(ImGuiKey_Delete);
    CHECK(pixel({3, 10}) == 0);
    s.run("edit.undo");
    s.key(ImGuiKey_Backspace);
    CHECK(pixel({3, 10}) == 0);
    s.run("edit.undo");
    s.key(ImGuiKey_D, true);
    CHECK(!w.active()->has_selection() && pixel({3, 10}) == p.color);

    // 5. The grips: scaled by a corner, turned by the one above, whose drag goes on beside the canvas.
    p.take(ToolId::rectangle);
    drag({{2, 2}, {5, 2}});
    p.take(ToolId::move);
    const auto grip = [&](Grip g) {
        const auto xy = grip_on_screen(g, w.active()->selection()->bounds(), p.moving().placement(), w.canvas().on_screen());
        return ImVec2{xy[0], xy[1]};
    };
    ImVec2 from = grip(Grip::south_east);
    s.move(from);
    s.frames(1);
    CHECK(p.moving().hovered == Grip::south_east);
    s.button(0, true);
    s.move(at({5, 4}));
    s.button(0, false);
    s.frames(1);
    CHECK(p.moving().placement().scale_y == 3 && p.moving().placement().scale_x == 1);
    s.key(ImGuiKey_Escape);
    CHECK(!p.moving().active() && !w.active()->has_selection());
    p.take(ToolId::rectangle);
    drag({{2, 2}, {5, 2}});
    p.take(ToolId::move);
    from = grip(Grip::rotate);
    s.move(from);
    s.frames(1);
    s.button(0, true);
    s.frames(1);
    CHECK(p.moving().turning());
    s.move({from.x - 90, from.y});
    s.move({from.x - 180, from.y});
    CHECK(p.moving().placement().degrees == 90);
    s.button(0, false);
    s.frames(1);
    CHECK(!p.moving().turning());
    s.key(ImGuiKey_KeypadEnter);
    CHECK(p.tool().id() == ToolId::grabber && pixel({2, 2}) == 0 && w.active()->history().undo_label().contains("rotate"));

    w.active()->view.reset();

    // 6. Files: another tab, no second one for the same file, saved in place.
    CHECK(s.editor.open_path(root / "three-16x16.omt"));
    s.frames(3);
    TextureDocument* const three = w.active();
    CHECK(three->title() == "three-16x16.omt" && p.texture() == three && w.documents()->all().size() == 2);
    CHECK(s.editor.open_path(root / "three-16x16.omt") && w.documents()->all().size() == 2);
    CHECK(s.editor.open_path(root / "names-24x16.omt") && s.editor.open_path(root / "three-16x16.omt"));
    s.frames(3);
    CHECK(w.active() == three);
    p.take(ToolId::eraser);
    drag({{4, 4}, {6, 6}});
    CHECK(three->unsaved());
    s.key(ImGuiKey_S, true);
    CHECK(!three->unsaved() && TextureDocument(root / "three-16x16.omt").canvas().at(5, 5) == 0);
    CHECK(s.editor.status().contains("three-16x16.omt"));
    const fs::path broken = root / "broken.omt";
    CHECK(write_file(broken, "no texture"));
    CHECK(!s.editor.open_path(broken) && s.editor.status().contains("broken.omt") && w.documents()->all().size() == 3);

    // 7. Pictures dropped on the window are layers of what is open, to be moved into place; a texture asks what to take of it.
    const int layers = three->layers().size();
    s.editor.drop({root / "leaf-10x6.png"});
    s.frames(2);
    CHECK(three->layers().size() == layers + 1 && three->layers().active().name == "leaf-10x6" && p.tool().id() == ToolId::move);
    CHECK((three->selection()->bounds() == paint::Box{3, 5, 10, 6}));
    s.run("edit.undo");
    CHECK(three->layers().size() == layers);
    s.editor.drop({root / "three-16x16.omt"});
    s.frames(3);
    CHECK(GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);
    CHECK(GImGui->OpenPopupStack.Size == 0);

    // 8. Its menus. What a plugin adds has a menu of its own.
    const auto bar = [&](std::initializer_list<const char*> way) {
        const ImGuiWindow* const menus = Session::window("##texture-menus");
        CHECK(menus != nullptr);
        const char* const* it = way.begin();
        ImGuiID item = ImHashStr(*it++, 0, ImHashStr("##MenuBar", 0, menus->ID));
        ImGui::ActivateItemByID(item);
        s.frames(3);
        for (; it != way.end(); ++it) {
            const ImGuiWindow* const popup = GImGui->OpenPopupStack.Size ? GImGui->OpenPopupStack.back().Window : nullptr;
            CHECK(popup != nullptr);
            if (!popup) return;
            ImGui::ActivateItemByID(ImHashStr(*it, 0, popup->ID));
            s.frames(3);
        }
    };
    bar({"Filters", "Noise..."});
    bar({"Edit", "Symmetry..."});
    s.frames(3);
    CHECK(ImGui::FindWindowByName(TextureWorkspace::kNoise)->WasActive && ImGui::FindWindowByName(TextureWorkspace::kSymmetry)->WasActive);
    check_docked(s, *s.editor.workspaces().registry().find(TextureWorkspace::kId));
    bar({"Filters", "Noise..."});
    bar({"Edit", "Symmetry..."});
    CHECK(!ImGui::FindWindowByName(TextureWorkspace::kNoise)->WasActive);
    bar({"View", "Panels", "Layers"});
    CHECK(!shows(TextureWorkspace::kLayers));
    bar({"View", "Panels", "Layers"});
    bar({"View", "Panels", "Color"});
    CHECK(!Session::window("##color_column"));
    bar({"View", "Panels", "Color"});
    CHECK(shows(TextureWorkspace::kLayers) && Session::window("##color_column"));
    bar({"View", "Zoom In"});
    CHECK(zoom() > 9);
    bar({"View", "Reset View"});
    CHECK(zoom() == 8);
    bar({"Tools", "Pack..."});
    CHECK(s.editor.status() == "packs three-16x16.omt 16x16 from a file");
    bar({"Tools", "Show Packs"});
    CHECK(s.editor.status() == "something");
    bar({"About"});
    CHECK(Session::popup("About Texture Creator"));
    s.key(ImGuiKey_Escape);
    bar({"File", "New..."});
    CHECK(GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);

    // 9. Closing: the tab beside it comes to the front, and unsaved work is asked about.
    bar({"File", "Close Texture"});
    CHECK(w.documents()->all().size() == 2 && w.active() != three && p.texture() == w.active());
    w.documents()->activate(w.documents()->all().front().get());
    s.frames(2);
    CHECK(w.active()->title() == "Untitled-1" && w.active()->unsaved());
    w.close_active();
    s.frames(3);
    CHECK(w.documents()->all().size() == 2 && GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);
    CHECK(w.documents()->all().size() == 2);
    s.key(ImGuiKey_Z, true);
    while (w.active()->history().can_undo()) w.active()->history().undo();
    w.close_active();
    w.close_active();
    s.frames(3);
    CHECK(!w.active() && !p.texture() && !w.any());
    // With nothing open its keys do nothing, and what it says there works.
    for (const char* command : {"texture.copy", "texture.paste", "texture.zoom_in", "texture.confirm", "texture.cancel"}) CHECK(!s.editor.known().commands.find(command)->enabled());
    s.press(TextureWorkspace::kCanvas, {"New Texture..."});
    CHECK(GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);
}
