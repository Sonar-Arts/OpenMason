// The UI workspace as a part of the editor (OpenMason #210): the row above its panels, menus, keys, saving, the project's session, the browser, the Texture
// Editor beside it, recovery. What its panels do is in the other editor_ui_uidoc_*.inc.

#include "omui.hpp"
#include "uidoc/images.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/picture.hpp"

namespace {

void chord(Session& s, ImGuiKey k, ImGuiKey with) {
    ImGui::GetIO().AddKeyEvent(with, true);
    s.key(k);
    ImGui::GetIO().AddKeyEvent(with, false);
    s.frames(1);
}

// What the Java editor's imgui.ini has of its UI workspace.
constexpr const char* kJavaPanels = R"([Window][uiPalette]
DockId=0x00000015,1
[Window][uiAssets]
DockId=0x00000015,0
[Window][uiHierarchy]
DockId=0x00000016,0
[Window][uiDesigner]
DockId=0x00000013
[Window][uiDetails]
DockId=0x00000012,0
[Window][uiStyles]
DockId=0x00000014,0
[Window][uiScript]
DockId=0x00000014,1
[Window][uiDiagnostics]
DockId=0x00000014,2
[Window][uiHistory]
DockId=0x00000014,3
[Window][uiSprites]
DockId=0x00000012,2
[Window][uiTimeline]
DockId=0x00000012,1
[Docking][Data]
DockSpace       ID=0x9D996B5A Pos=4049,895 Size=1432,630 Split=X
  DockNode      ID=0x0000000F Parent=0x9D996B5A SizeRef=315,1315 Split=Y
    DockNode    ID=0x00000015 Parent=0x0000000F SizeRef=431,551 Selected=0xE8F3A0FA
    DockNode    ID=0x00000016 Parent=0x0000000F SizeRef=431,762 Selected=0x853617B6
  DockNode      ID=0x00000010 Parent=0x9D996B5A SizeRef=1115,1315 Split=X
    DockNode    ID=0x00000011 Parent=0x00000010 SizeRef=916,1315 Split=Y
      DockNode  ID=0x00000013 Parent=0x00000011 SizeRef=1434,919 CentralNode=1 NoTabBar=1 Selected=0x181DA768
      DockNode  ID=0x00000014 Parent=0x00000011 SizeRef=1434,394 Selected=0xC2100EA3
    DockNode    ID=0x00000012 Parent=0x00000010 SizeRef=197,1315 Selected=0x119F5EB3
)";

// An entry of the menu or list that is open.
void choose_entry(Session& s, const char* entry) {
    const ImGuiWindow* const open = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
    CHECK(open != nullptr);
    if (open == nullptr) return;
    ImGui::ActivateItemByID(ImHashStr(entry, 0, open->ID));
    s.frames(4);
}

}  // namespace

void uidoc_shell(const AppPaths& paths, Window& window) {
    namespace author = mason::ui::author;
    using namespace uidoc;
    using uiwork::DesignerPanel;
    const AppPaths local{paths.config / "uidoc", paths.data / "uidoc"};
    const fs::path root = local.projects() / "Screens", pause = root / "UI/demo/ui/pause.omui", other = root / "UI/demo/ui/other.omui", omp = root / "Screens.omp";
    CHECK(write_file(pause, author::write_omui(make_document(Template::menu_screen, "demo:ui/pause", "Pause"))));
    CHECK(write_file(other, author::write_omui(make_document(Template::blank_screen, "demo:ui/other", "Other"))));
    std::string error;
    {
        ProjectSession made;
        CHECK(made.save_as(omp, "Screens", &error));
        // As the Java editor left it: a document that is gone since, the one in front, and how the canvas was.
        made.file().set_session({"UI", {"UI/demo/ui/pause.omui", "UI/gone.omui", "UI/demo/ui/other.omui"}, "UI/demo/ui/pause.omui", {}, {{"gridStep", "16"}, {"snapGrid", "true"}, {"renderer", "raster"}}});
        CHECK(made.save(false, &error) == SaveResult::saved);
    }
    const auto stored = [&] { return *ProjectFile::parse(*read_file(omp))->session(); };
    const auto on_disk = [](const fs::path& file) { return author::read_omui(*read_file(file)).archive; };
    {
        Session s(local, window);
        UiWorkspace& w = s.editor.ui_documents();
        uiwork::Shared& shared = w.shared();
        const auto designer = [&] {
            ImGui::SetWindowFocus(DesignerPanel::kTitle);
            s.frames(2);
        };
        const auto header = [&](const char* button) { s.press("##main", {button}); };
        const auto nodes = [&] { return shared.doc()->root().children.size(); };

        // 1. A tab beside the scene's, which cannot be closed. The project brings its documents, and nothing of that is a change.
        CHECK(s.editor.open_project(omp));
        s.frames(4);
        const auto tabs = s.editor.workspaces().registry().all();
        CHECK(tabs[1]->id == UiWorkspace::kId && tabs[1]->title == "UI" && !tabs[1]->closable && tabs[1]->session == "UI");
        CHECK(s.editor.workspaces().active() == UiWorkspace::kId && w.open_documents().all().size() == 2 && shared.doc()->path() == pause);
        CHECK(shared.grid_step == 16 && shared.snap_grid && !shared.gpu && shared.show_rulers && !s.editor.session().dirty());
        check_docked(s, *s.editor.workspaces().registry().find(UiWorkspace::kId));
        s.editor.workspaces().open(MeshWorkspace::kId);
        s.frames(3);
        s.press("###shell", {"##MenuBar", "Tools"});
        choose_entry(s, "UI Editor###ui.open_editor");
        CHECK(s.editor.workspaces().active() == UiWorkspace::kId);

        // 2. Another one in front belongs to the project, and going back to the one it names is no way to unsay it.
        shared.documents.activate(w.open_documents().all()[1].get());
        s.frames(3);
        CHECK(s.editor.session().dirty());
        s.run("project.save");
        SessionState now = stored();
        CHECK(now.workspace == "UI" && now.documents == std::vector<std::string>({"UI/demo/ui/pause.omui", "UI/demo/ui/other.omui"}) && now.active_document == "UI/demo/ui/other.omui");
        CHECK(now.settings.size() == 8 && now.settings["gridStep"] == "16" && now.settings["renderer"] == "raster" && now.settings["showBounds"] == "true" && now.settings["snapEdges"] == "true");
        CHECK(!s.editor.session().dirty());
        shared.documents.activate(w.open_documents().all()[0].get());
        s.frames(3);
        CHECK(s.editor.session().dirty() && shared.doc()->path() == pause);
        s.run("project.save");
        // What cannot be read of the canvas's settings leaves them as they are.
        {
            ProjectSession odd = s.editor.session();
            const SessionState as_is = stored();
            odd.file().set_session({"UI", {}, "", {}, {{"gridStep", "lots"}, {"snapGrid", "maybe"}, {"renderer", "vulkan"}}});
            w.restore_session(odd);
            w.save_session(odd);
            CHECK(odd.file().session()->settings == as_is.settings && odd.file().session()->documents == as_is.documents);
        }

        // 3. Keys of the workspace, while one of its panels has the focus.
        designer();
        const std::string panel = shared.doc()->root().children.front()->id;
        shared.doc()->select({panel});
        const std::size_t before = nodes();
        s.key(ImGuiKey_D, true);
        CHECK(nodes() == before + 1 && shared.doc()->history().undo_label().starts_with("Duplicate"));
        s.key(ImGuiKey_Z, true);
        CHECK(nodes() == before && !shared.doc()->unsaved());
        s.key(ImGuiKey_Y, true);
        s.key(ImGuiKey_Delete);
        CHECK(nodes() == before);
        shared.doc()->select({panel});
        s.key(ImGuiKey_C, true);
        s.key(ImGuiKey_V, true);
        CHECK(shared.doc()->history().undo_label().starts_with("Paste"));
        s.key(ImGuiKey_Z, true);
        s.key(ImGuiKey_A, true);
        CHECK(shared.doc()->selection().size() == nodes());
        s.key(ImGuiKey_Escape);
        CHECK(shared.doc()->selection().empty());
        shared.doc()->select({shared.doc()->root().children.front()->id});
        chord(s, ImGuiKey_Enter, ImGuiMod_Shift);
        CHECK(shared.doc()->primary() == shared.doc()->root().id);
        s.key(ImGuiKey_F5);
        CHECK(shared.stage()->mode() == Stage::Mode::preview);
        // What runs is not edited: neither by a key of the workspace nor by one for everything. Its keys do not reach those either.
        shared.doc()->select({panel});
        designer();
        const std::string label = shared.doc()->history().undo_label();
        s.key(ImGuiKey_Delete);
        s.key(ImGuiKey_Z, true);
        CHECK(shared.doc()->history().undo_label() == label && nodes() == before);
        s.key(ImGuiKey_F5);
        CHECK(shared.stage()->mode() == Stage::Mode::design);
        ImGui::SetWindowFocus(nullptr);
        s.frames(2);
        s.key(ImGuiKey_Delete);
        s.key(ImGuiKey_N, true);
        CHECK(nodes() == before && !s.editor.in_hub());
        // Rebound as everywhere.
        s.editor.preferences().set(std::string(pref::kKeybindPrefix) + "ui.duplicate", "Ctrl+J");
        designer();
        s.key(ImGuiKey_J, true);
        CHECK(nodes() == before + 1 && shared.shortcut("ui.duplicate") == "Ctrl+J" && shared.shortcut("ui.undo") == "Ctrl+Z");
        s.key(ImGuiKey_Z, true);

        // 4. The arrows, on what has a place of its own. While one is held it is one step.
        CHECK(shared.run(create_node("Box", end_of(shared.doc()->root().id))));
        const std::string box = shared.doc()->primary();
        CHECK(shared.run(set_style({box}, {{"position", mason::ui::Value("absolute")}, {"left", mason::ui::Value(10.0)}, {"top", mason::ui::Value(20.0)}}, "Place")));
        s.frames(3);
        const auto left = [&] { return *shared.node(box)->style.find("left")->second.number(); };
        designer();
        s.key(ImGuiKey_RightArrow);
        CHECK(left() == 11 && shared.doc()->history().undo_label() == "Nudge");
        chord(s, ImGuiKey_RightArrow, ImGuiMod_Shift);
        CHECK(left() == 21);
        s.key(ImGuiKey_Z, true);
        CHECK(left() == 11);
        ImGuiIO& io = ImGui::GetIO();
        const float delay = std::exchange(io.KeyRepeatDelay, 0.0002f), rate = std::exchange(io.KeyRepeatRate, 0.0001f);  // frames take no time here
        io.AddKeyEvent(ImGuiKey_RightArrow, true);
        s.frames(10);
        io.KeyRepeatDelay = delay;
        io.KeyRepeatRate = rate;
        const double held = left();
        io.AddKeyEvent(ImGuiKey_RightArrow, false);
        s.frames(3);
        CHECK(held > 14 && left() == held);
        s.key(ImGuiKey_Z, true);
        CHECK(left() == 11);

        // 5. The row above the panels saves it, and with everything also what is only looked at in another way.
        header("Save");
        CHECK(!shared.doc()->unsaved() && find(*on_disk(pause).document.root, box) != nullptr);
        shared.view()->frame_width = 1280;
        CHECK(!shared.doc()->unsaved() && w.open_documents().stamps_changed(*shared.doc()));
        s.run("project.save");
        CHECK(!w.open_documents().stamps_changed(*shared.doc()));
        CHECK(shared.run(delete_nodes({box})) && w.any_unsaved());
        header("Save All");
        CHECK(!w.any_unsaved() && find(*on_disk(pause).document.root, box) == nullptr);

        // 6. A new one goes where its id belongs; when something is there, somebody is asked.
        const UiDocumentPtr fresh = w.open_documents().create(Template::blank_screen, "demo:ui/deep/fresh", "Fresh One");
        s.frames(3);
        s.key(ImGuiKey_S, true);
        CHECK(fresh->path() == root / "UI/demo/ui/deep/fresh.omui" && !fresh->unsaved() && s.editor.session().dirty());
        const UiDocumentPtr twin = w.open_documents().create(Template::blank_screen, "demo:ui/deep/fresh", "Twin");
        s.frames(3);
        s.key(ImGuiKey_S, true);
        CHECK(Session::popup("Save Twin As###file-dialog"));
        s.key(ImGuiKey_A, true);
        s.type("twin");
        s.key(ImGuiKey_Enter);
        CHECK(twin->path() == root / "UI/twin.omui" && !twin->unsaved());

        // Its graphs are saved with it. Looking at them is no edit; and one that has no file yet is saved from their window, too.
        {
            const auto node = [&](const char* kind) { w.graphs().state()->session->edit([&](GraphSession::Editor& e) { return e.add_node("", kind, {}, 0, 0); }); };
            constexpr const char* graphs = "UI Behavior Graph";
            const fs::path place = root / "UI/demo/ui/deep/graphs.omui";
            const UiDocumentPtr drawn = w.open_documents().create(Template::blank_screen, "demo:ui/deep/graphs", "Graphs");
            s.frames(3);
            w.open_graphs();
            s.frames(3);
            CHECK(!w.graphs().unsaved());
            s.press(graphs, {"Save"});
            CHECK(drawn->path() == place && !drawn->unsaved() && on_disk(place).graphs.empty());
            s.run("project.save");
            CHECK(!w.any_unsaved() && on_disk(place).graphs.empty());

            node("ui:event.open");
            CHECK(w.unsaved(*drawn) && w.any_unsaved() && !drawn->unsaved());
            designer();
            s.key(ImGuiKey_S, true);
            CHECK(!w.any_unsaved() && on_disk(place).graphs.at("behaviors").nodes.size() == 1);
            node("ui:log");
            s.run("file.save_as");
            CHECK(Session::popup("Save Graphs As###file-dialog") && drawn->archive().graphs.at("behaviors").nodes.size() == 2);
            s.key(ImGuiKey_Escape);

            // What the document refuses keeps it from being saved, and it says why.
            CHECK(w.graphs().state()->session->convert_to_script("both").empty() && shared.run(set_script("both", "return 1")));
            const std::string file = *read_file(place);
            header("Save");
            CHECK(drawn->message.starts_with("Not saved: its graphs: both changed both here") && drawn->unsaved() && *read_file(place) == file && w.graphs().unsaved());
            s.run("file.save_as");
            CHECK(!Session::popup("Save Graphs As###file-dialog") && drawn->message.starts_with("Not saved: its graphs: "));
            w.close_active();
            s.frames(3);
            CHECK(shared.doc() == drawn.get() && drawn->message.starts_with("Not closed: its graphs: both changed"));
            w.graphs().state()->session->undo();
            s.run("file.save");
            CHECK(!w.any_unsaved() && on_disk(place).graphs.at("behaviors").nodes.size() == 2 && on_disk(place).scripts.at("both") == "return 1");

            // Where something lies already, somebody is asked, also from there.
            const UiDocumentPtr second = w.open_documents().create(Template::blank_screen, "demo:ui/deep/graphs", "Second");
            s.frames(3);
            w.open_graphs();
            s.frames(3);
            node("ui:event.open");
            s.frames(2);
            s.press(graphs, {"Save *"});
            CHECK(Session::popup("Save Second As###file-dialog") && second->archive().graphs.contains("behaviors"));
            s.key(ImGuiKey_Escape);
            w.graphs().close();
            w.open_documents().close(second.get());
            w.open_documents().close(drawn.get());
            w.open_documents().activate(twin.get());
            s.frames(3);
        }

        // 7. Closing one asks about its changes, and what was let go leaves nothing behind.
        CHECK(shared.run(create_node("Label", end_of(twin->root().id))) && w.open_documents().recovery().write(*twin));
        header("File");
        choose_entry(s, "Close");
        s.answer("Unsaved UI Document", "Cancel");
        CHECK(shared.doc() == twin.get() && w.open_documents().recovery().slots().size() == 1);
        designer();
        s.key(ImGuiKey_W, true);
        s.answer("Unsaved UI Document", "Don't Save");
        CHECK(w.open_documents().all().size() == 3 && w.open_documents().recovery().slots().empty() && on_disk(root / "UI/twin.omui").document.root->children.empty());

        // 8. In a window of its own. The keys follow the focus, also those for everything.
        header("Pop Out");
        const char* const own = "Open Mason Toolset - UI###own-ui";
        CHECK(s.editor.workspaces().is_detached(UiWorkspace::kId) && s.editor.workspaces().active() == MeshWorkspace::kId && Session::popup(own));
        s.editor.workspaces().open(UiWorkspace::kId);  // brings its window forward
        s.frames(3);
        designer();
        CHECK(s.editor.workspaces().in_use() == UiWorkspace::kId && s.editor.document() == shared.doc());
        const std::size_t children = nodes();
        CHECK(shared.run(create_node("Label", end_of(shared.doc()->root().id))));
        s.key(ImGuiKey_Z, true);
        CHECK(nodes() == children);
        ImGui::SetWindowFocus("Model Editor###model.view");
        s.frames(2);
        CHECK(s.editor.workspaces().in_use() == MeshWorkspace::kId && s.editor.document() == s.editor.models().active());
        s.run("project.save");
        CHECK(stored().detached == std::vector<std::string>{"UI"} && stored().workspace == "MODELING");
        s.press(own, {"Dock Back"});
        CHECK(!s.editor.workspaces().is_detached(UiWorkspace::kId) && s.editor.workspaces().active() == UiWorkspace::kId);
        header("Window");
        choose_entry(s, "Reset Layout");
        check_docked(s, *s.editor.workspaces().registry().find(UiWorkspace::kId));
        header("File");
        choose_entry(s, "Open UI Document...");
        CHECK(Session::popup("Open UI Document###file-dialog"));
        s.key(ImGuiKey_Escape);

        // 9. The Texture Editor opens what an image shows, and a save there changes the picture of every document that has it.
        const fs::path omt = root / "UI/demo/ui/textures/tile.omt";
        {
            paint::TextureDocument tile("tile", 8, 8);
            tile.canvas().fill(paint::Color(0xFF0000FF));
            CHECK(write_file(omt, tile.bytes()));
        }
        ProjectContext& project = w.open_documents().project();
        const auto images = project_images(project);
        const auto image = std::ranges::find(images, omt, &ProjectImage::path);
        CHECK(image != images.end() && image->id == "demo:ui/textures/tile");
        const auto middle = [&](UiDocument& d) {
            Stage& stage = shared.stage(d);
            stage.sync();
            if (stage.screen() == nullptr) return std::string("no screen");
            const auto picture = picture_of(*stage.screen(), {64, 64, 1, 1});
            const std::size_t at = (32 * 64 + 32) * 4;
            return std::string(picture.pixels.begin() + static_cast<std::ptrdiff_t>(at), picture.pixels.begin() + static_cast<std::ptrdiff_t>(at) + 3);
        };
        const std::vector<UiDocumentPtr> both{w.open_documents().open(other).document, w.open_documents().open(root / "UI/demo/ui/deep/fresh.omui").document};
        for (const UiDocumentPtr& d : both) {
            CHECK(d && d->execute(add_image(project, *image)));
            CHECK(d->execute(set_style({d->root().id}, {{"background-image", mason::ui::Value(image->id)}, {"width", mason::ui::Value("100%")}, {"height", mason::ui::Value("100%")}}, "Tile")));
            CHECK(!paint_problem().empty() || middle(*d) == std::string("\xFF\0\0", 3));
        }
        CHECK(shared.open_texture(omt).empty() && s.editor.workspaces().active() == TextureWorkspace::kId && s.editor.textures().active()->path() == omt);
        CHECK(shared.open_texture(root / "none.omt") == "Could not open none.omt");
        s.frames(3);
        s.editor.textures().active()->layers_for_scripts().active().pixels->fill(paint::Color(0xFF00FFFF));
        const std::uint64_t epoch = shared.asset_epoch();
        s.key(ImGuiKey_S, true);
        CHECK(shared.asset_epoch() > epoch);
        for (const UiDocumentPtr& d : both) {
            CHECK(!paint_problem().empty() || middle(*d) == std::string("\xFF\xFF\0", 3));
            CHECK(d->history().undo() && d->history().undo() && !d->unsaved());
        }

        // 10. The browser shows them as they look, and opens them here.
        s.editor.workspaces().open(MeshWorkspace::kId);
        const auto& files = s.editor.browser().project();
        const auto asset = std::ranges::find(files, pause, &Asset::path);
        CHECK(asset != files.end() && asset->type == "omui");
        Thumbnails& thumbnails = s.editor.browser().thumbnails();
        const Thumbnails::Picture* picture = nullptr;
        for (int i = 0; i < 400 && asset != files.end() && (picture == nullptr || picture->textures[0] == 0); ++i) {
            picture = thumbnails.of(*asset);
            s.frames(1);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(paint_problem().empty() ? picture != nullptr && picture->textures[0] != 0 : true);
        CHECK(s.editor.open_path(other) && s.editor.workspaces().active() == UiWorkspace::kId && shared.doc()->path() == other);
        CHECK(!s.editor.open_path(root / "UI/none.omui") && s.editor.status().starts_with("none.omui: "));

        // 11. A document made for a game: it opens without that, too, and another target shows what is open anew.
        {
            const UiDocumentPtr d = w.open_documents().create(Template::blank_screen, "demo:ui/stone", "Stone");
            CHECK(d->execute(create_node("Box", end_of(d->root().id))) &&
                  d->execute(set_style({d->primary()}, {{"-sb-surface", mason::ui::Value("container")}, {"width", mason::ui::Value(60.0)}, {"height", mason::ui::Value(60.0)}}, "Stone")));
            CHECK(d->execute(create_node("ItemSlot", end_of(d->root().id))) && w.open_documents().save(*d).empty());
            const fs::path file = d->path();
            w.open_documents().close(d.get());
            CHECK(s.editor.open_path(file) && s.editor.session().target().empty());
            const auto look = [&] {
                s.frames(3);
                Stage& stage = *shared.stage();
                stage.sync();
                if (stage.screen() == nullptr) return stage.error();
                const auto now_shown = picture_of(*stage.screen(), {200, 200, 1, 1});
                return std::string(now_shown.pixels.begin(), now_shown.pixels.end());
            };
            const auto target = [&](const char* entry) {
                s.press("###shell", {"##MenuBar", "File"});
                for (const char* step : {"Game Target", entry}) choose_entry(s, step);
            };
            const auto shown = [&] { return shared.stage()->screen() != nullptr ? shared.stage()->screen()->serial() : 0; };
            const std::string plain = look();
            CHECK(shared.doc()->path() == file && !shared.doc()->unsaved() && (!paint_problem().empty() || shown() != 0));
            std::uint64_t before_change = shown();
            target("Stonebreak##target_stonebreak");
            const std::string stone = look();
            CHECK(s.editor.session().target() == "stonebreak" && !shared.theme_names("-sb-surface").empty() && shared.theme_names("width").empty());
            CHECK(!paint_problem().empty() || (shown() != before_change && std::set<char>(stone.begin(), stone.end()).size() > 20));  // more than flat colours
            before_change = shown();
            target("None (project only)");
            CHECK(s.editor.session().target().empty() && (!paint_problem().empty() || (look() == plain && shown() != before_change)));
            s.run("project.save");
        }

        // 12. What is typed and in no document yet counts, too, before everything closes.
        CHECK(s.editor.open_path(other));
        const auto flush = std::exchange(shared.flush_pending, [&](UiDocument& d) {
            if (&d == shared.doc()) d.execute(create_node("Label", end_of(d.root().id)));
        });
        const auto pending = std::exchange(shared.has_pending, [&](const UiDocument& d) { return &d == shared.doc() && !d.unsaved(); });
        CHECK(w.any_unsaved() && w.open_documents().unsaved().empty());
        s.run("project.save");
        s.editor.workspaces().open(UiWorkspace::kId);
        CHECK(on_disk(other).document.root->children.size() == 1);
        s.editor.ask_to_quit();
        s.frames(3);
        s.answer("Unsaved Changes", "Cancel");
        CHECK(!s.editor.wants_to_quit() && w.open_documents().unsaved().size() == 1);
        shared.flush_pending = flush;
        shared.has_pending = pending;

        // 13. Without a project nothing of it is open, and what is unsaved when the editor goes stays for the next time.
        s.run("project.close");
        s.answer("Return to Home Screen", "Save");
        CHECK(w.open_documents().all().empty() && on_disk(other).document.root->children.size() == 2);
        w.open_documents().create(Template::blank_screen, "demo:ui/lost", "Lost");
        CHECK(shared.run(create_node("Label", end_of(shared.doc()->root().id))));
    }
    // The next time that is offered, and the panels are where somebody had them in the Java editor: Details with the Timeline, the assets before
    // the palette, which shows.
    CHECK(write_file(local.data / "imgui.ini", kJavaPanels));
    AppPaths again = local;
    again.config /= "again";
    again.java_layouts = {local.data / "imgui.ini"};
    Session s(again, window);
    UiWorkspace& w = s.editor.ui_documents();
    CHECK(w.open_documents().recovery().slots().size() == 1);
    s.run("ui.open_editor");
    s.frames(3);
    CHECK(Session::popup("Recover UI Documents##uiRecover"));
    s.key(ImGuiKey_Escape);
    for (const Recovery::Slot& slot : w.open_documents().recovery().slots()) w.open_documents().recovery().clear(slot);
    check_docked(s, *s.editor.workspaces().registry().find(UiWorkspace::kId));
    const auto place = [](const char* panel) { return ImGui::FindWindowByName(panel)->DockNode; };
    const ImGuiDockNode* const lists = place(uiwork::PalettePanel::kTitle);
    CHECK(lists == place(uiwork::AssetsPanel::kTitle) && lists->VisibleWindow == ImGui::FindWindowByName(uiwork::PalettePanel::kTitle));
    CHECK(ImGui::FindWindowByName(uiwork::AssetsPanel::kTitle)->DockOrder < ImGui::FindWindowByName(uiwork::PalettePanel::kTitle)->DockOrder);
    CHECK(place(uiwork::DetailsPanel::kTitle) == place(uiwork::TimelinePanel::kTitle) && place(uiwork::DetailsPanel::kTitle) != place(uiwork::StylesPanel::kTitle));
    CHECK(place(DesignerPanel::kTitle)->IsCentralNode() && place(DesignerPanel::kTitle)->IsNoTabBar());
}
