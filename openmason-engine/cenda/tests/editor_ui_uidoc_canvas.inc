// The designer of the UI workspace (OpenMason #210), worked through its own window: tabs, toolbar, every kind of drag on the canvas, a preview
// with real input. What a drag writes is compared with numbers worked out by hand from the Java editor's rules; the maths alone is in
// editor_uidoc_canvas.

namespace {

namespace uiwork = mason::editor::uiwork;

// The designer alone in the main window, with a project folder.
class DesignerRig {
public:
    DesignerRig(const fs::path& folder, Window& window)
        : app_window_(window), window_(window.handle()), ui_(window.handle(), {}), project([folder] { return folder; }), open(project, folder / "recovery"), shared(open, {}),
          panel(shared, {.create = [this](uidoc::Template t) { created = t; }, .open = [this] { asked += "open "; }, .graphs = [this] { asked += "graphs "; },
                         .open_file = [this](const fs::path& f) { opened = f; }, .close = [this](const std::vector<uidoc::UiDocumentPtr>& d) { closing = d; },
                         .errors = [this] { return errors; }}) {
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        ImGui::GetIO().MouseDoubleClickTime = 0;  // however fast the frames go, two clicks are two
        shared.gpu = false;
    }
    void frames(int n = 2) {
        for (int i = 0; i < n; ++i) {
            app_window_.poll();  // hands typed keys on, as in the program
            ui_.begin_frame();
            shared.begin_frame();
            const ImGuiViewport* const v = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(popped_out ? ImVec2(v->Pos.x + v->Size.x + 50, v->Pos.y) : v->Pos);
            ImGui::SetNextWindowSize(popped_out ? ImVec2(1500, 800) : v->Size);
            panel.draw(0.02f);
            if (popped_out) {
                if (ImGui::Begin("Beside")) ImGui::InputText("##field", field, sizeof field);
                ImGui::End();
            }
            if (!dragged.empty()) {  // stands in for the palette
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                    uiwork::set_drag_text(uiwork::kPalettePayload, dragged);
                    ImGui::EndDragDropSource();
                }
            }
            ui_.end_frame();
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }

    // --- Hands ---
    void move(ImVec2 to) {
        ImGui_ImplGlfw_CursorEnterCallback(window_, 1);
        ImGui_ImplGlfw_CursorPosCallback(window_, static_cast<double>(to.x), static_cast<double>(to.y));
        frames(1);
    }
    void button(int which, bool down) {
        ImGui::GetIO().AddMouseButtonEvent(which, down);
        frames(1);
    }
    void click(ImVec2 at, int which = 0) {
        move(at);
        frames(1);
        button(which, true);
        button(which, false);
        frames(1);
    }
    void double_click(ImVec2 at) {
        ImGuiIO& io = ImGui::GetIO();
        const float single = std::exchange(io.MouseSingleClickDelay, 61.f);  // ImGui wants that one longer
        io.MouseDoubleClickTime = 60;
        click(at);
        click(at);
        io.MouseDoubleClickTime = 0;
        io.MouseSingleClickDelay = single;
    }
    void drag(ImVec2 from, ImVec2 by, int which = 0) {
        move(from);
        button(which, true);
        move({from.x + by.x / 2, from.y + by.y / 2});
        move({from.x + by.x, from.y + by.y});
        button(which, false);
    }
    // An entry of the palette, which is not here: the drag begins outside the canvas.
    void drop(const char* entry, ImVec2 at) {
        const std::size_t before = steps();
        move({1500, 5});
        button(0, true);
        dragged = entry;
        move(at);
        frames(2);
        CHECK(steps() == before);
        button(0, false);
        dragged.clear();
        frames(4);  // until it is dropped, edited and shown
    }
    void hold(ImGuiKey key, bool down) {
        ImGui::GetIO().AddKeyEvent(key, down);
        frames(1);
    }
    void tap(ImGuiKey key) { hold(key, true), hold(key, false); }
    void wheel(float by) {
        ImGui::GetIO().AddMouseWheelEvent(0, by);
        frames(2);
    }
    // As GLFW tells it.
    void key(int key, int mods = 0) {
        ImGui_ImplGlfw_KeyCallback(window_, key, 0, GLFW_PRESS, mods);
        frames(1);
        ImGui_ImplGlfw_KeyCallback(window_, key, 0, GLFW_RELEASE, mods);
        frames(1);
    }
    void type(const char* text) {
        for (const char* c = text; *c; c++) ImGui_ImplGlfw_CharCallback(window_, static_cast<unsigned>(*c));
        frames(1);
    }
    static ImGuiWindow* designer() { return ImGui::FindWindowByName(uiwork::DesignerPanel::kTitle); }
    void press(const char* item) {
        ImGui::ActivateItemByID(ImHashStr(item, 0, designer()->ID));
        frames(3);
    }
    static ImGuiWindow* popup() { return GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr; }
    void pick(const char* list, const char* entry) {
        press(list);
        CHECK(popup());
        if (popup()) ImGui::ActivateItemByID(ImHashStr(entry, 0, popup()->ID));
        frames(3);
    }

    // --- What came of it ---
    uidoc::UiDocument& doc() { return *shared.doc(); }
    uidoc::DocumentView& view() { return *shared.view(); }
    ImVec2 at(float x, float y) { return {view().transform.to_screen_x(x), view().transform.to_screen_y(y)}; }  // of the document's pixels
    ImVec2 middle(const char* key) {
        const uidoc::Element el = shared.element(key);
        if (!el) throw std::logic_error(std::string("no element ") + key + ": " + shared.stage()->error());
        const mason::ui::Rect r = el.rect();
        return at(r.x + r.width / 2, r.y + r.height / 2);
    }
    // In a button, but not on its text.
    ImVec2 beside(const char* key) {
        const mason::ui::Rect r = shared.element(key).rect();
        return at(r.x + 10, r.y + r.height / 2);
    }
    double number(const char* id, const char* property) {
        const mason::ui::Node* const n = shared.node(id);
        const auto it = n ? n->style.find(property) : mason::ui::ValueMap::const_iterator();
        return n && it != n->style.end() && it->second.number() ? *it->second.number() : -1;
    }
    std::size_t steps() { return doc().steps().undo_labels().size(); }
    // The window of the desktop the designer is in.
    GLFWwindow* own_window() { return static_cast<GLFWwindow*>(designer()->Viewport->PlatformHandle); }
    std::vector<unsigned char> pixels(ImVec2 from, int width, int height) {  // the top row first
        const std::size_t row = static_cast<std::size_t>(width) * 4;
        std::vector<unsigned char> up(row * static_cast<std::size_t>(height)), out;
        int w = 0, h = 0;
        glfwGetFramebufferSize(own_window(), &w, &h);
        const ImVec2 corner = designer()->Viewport->Pos;
        glfwMakeContextCurrent(own_window());
        glReadPixels(static_cast<int>(from.x - corner.x), h - static_cast<int>(from.y - corner.y) - height, width, height, GL_RGBA, GL_UNSIGNED_BYTE, up.data());
        glfwMakeContextCurrent(window_);
        for (std::size_t y = static_cast<std::size_t>(height); y-- > 0;) {
            out.insert(out.end(), up.begin() + static_cast<std::ptrdiff_t>(y * row), up.begin() + static_cast<std::ptrdiff_t>((y + 1) * row));
        }
        return out;
    }

private:
    Window& app_window_;
    GLFWwindow* window_;
    Ui ui_;

public:
    uidoc::ProjectContext project;
    uidoc::Documents open;
    uiwork::Shared shared;
    uiwork::DesignerPanel panel;
    std::optional<uidoc::Template> created;
    std::string asked, dragged;
    bool popped_out = false;
    char field[32] = "";
    fs::path opened;
    std::vector<uidoc::UiDocumentPtr> closing;
    int errors = 0;
};

// A box with a position and a size of its own, in the root.
void add_box(DesignerRig& r, const char* id, float x, float y, float w, float h) {
    r.shared.run(uidoc::create_node("Box", uidoc::end_of("root"), [&](mason::ui::Node& n) {
        n.id = n.name = id;
        n.style = {{"position", "absolute"}, {"left", static_cast<double>(x)}, {"top", static_cast<double>(y)}, {"width", static_cast<double>(w)}, {"height", static_cast<double>(h)},
                   {"background-color", "#406080"}};
    }));
}

}  // namespace

void uidoc_canvas(const AppPaths& paths, Window& window) {
    const fs::path folder = paths.data / "ui-canvas";
    fs::create_directories(folder);
    glfwSetWindowSize(window.handle(), 1600, 900);
    DesignerRig r(folder, window);

    // 1. Nothing is open: what one can begin with, and the project's documents.
    CHECK(write_file(folder / "UI/demo/ui/first.omui", mason::ui::author::write_omui(uidoc::make_document(uidoc::Template::menu_screen, "demo:ui/first", "First"))));
    r.project.entries(true);
    r.frames(3);
    r.press("New Screen");
    CHECK(r.created == uidoc::Template::menu_screen);
    r.press("New Component");
    CHECK(r.created == uidoc::Template::button_component);
    r.press("Open...");
    CHECK(r.asked == "open ");
    r.press(("First   UI/demo/ui/first.omui##welcome" + to_utf8(folder / "UI/demo/ui/first.omui")).c_str());
    CHECK(r.opened == folder / "UI/demo/ui/first.omui");

    // 2. Documents and their tabs.
    CHECK(r.open.open(r.opened).document);
    const uidoc::UiDocumentPtr second = r.open.create(uidoc::Template::blank_screen, "demo:ui/second", "Second"), first = r.open.all().front();
    r.frames(3);
    CHECK(&r.doc() == second.get());
    const auto tab = [&](std::size_t i) {
        const ImGuiTabBar* const bar = GImGui->TabBars.GetByKey(ImHashStr("##uiDocTabs", 0, DesignerRig::designer()->ID));
        const ImGuiTabItem& t = bar->Tabs[static_cast<int>(i)];
        return ImVec2(bar->BarRect.Min.x + t.Offset + 20, bar->BarRect.GetCenter().y);
    };
    r.click(tab(0));
    CHECK(&r.doc() == first.get());
    r.click(tab(1), 1);  // its menu does not bring it to the front
    CHECK(&r.doc() == first.get() && DesignerRig::popup());
    ImGui::ActivateItemByID(ImHashStr("Close Others", 0, DesignerRig::popup()->ID));
    r.frames(3);
    CHECK(r.closing == std::vector{first});
    r.click(tab(0), 1);
    ImGui::ActivateItemByID(ImHashStr("Copy Path", 0, DesignerRig::popup()->ID));
    r.frames(3);
    CHECK(ImGui::GetClipboardText() == to_utf8(r.opened));
    r.click(tab(0), 1);
    ImGui::ActivateItemByID(ImHashStr("Close", 0, DesignerRig::popup()->ID));
    r.frames(3);
    CHECK(r.closing == std::vector{first});
    r.open.activate(second.get());  // from outside: the bar follows
    r.frames(3);
    CHECK(&r.doc() == second.get());

    // 3. The frame: fitted, sizes, scales, zoom.
    CHECK(r.view().frame_width == 1920 && r.view().transform.zoom() < 0.8f && r.view().auto_fit);
    r.pick("##res", "1280 x 720   HD 16:9");
    CHECK(r.view().frame_width == 1280 && r.view().frame_height == 720 && !r.view().fit_pending);
    const float fitted = r.view().transform.zoom();
    r.press("##swap");
    CHECK(r.view().frame_width == 720 && r.view().frame_height == 1280 && r.view().transform.zoom() < fitted);
    ImGui::ActivateItemByID(ImHashStr("##cw", 0, DesignerRig::designer()->ID));
    r.frames(2);
    ImGui::GetIO().AddInputCharactersUTF8("5");
    r.frames(1);
    r.tap(ImGuiKey_Enter);
    CHECK(r.view().frame_width == 16);  // the smallest there is
    r.view().frame_width = 640, r.view().frame_height = 360;
    r.pick("##uiscale", "1.25x");
    r.pick("##dpi", "2x");
    CHECK(r.view().ui_scale == 1.25f && r.view().pixel_ratio == 2);
    r.pick("##uiscale", "1x");
    r.pick("##dpi", "1x");
    r.pick("##zoom", "200%");
    CHECK(r.view().transform.zoom() == 2);
    r.pick("##zoom", "Fit to Frame");
    CHECK(r.view().transform.zoom() == 1);

    // 4. The switches.
    for (const auto& [id, on] : {std::pair("##ovBounds", &r.shared.show_bounds), std::pair("##ovSpacing", &r.shared.show_spacing), std::pair("##ovFlex", &r.shared.show_flex),
                                 std::pair("##ovRulers", &r.shared.show_rulers), std::pair("##snapEdges", &r.shared.snap_edges), std::pair("##snapGrid", &r.shared.snap_grid)}) {
        const bool before = *on;
        r.press(id);
        CHECK(*on != before);
        r.press(id);
        CHECK(*on == before);
    }
    r.pick("##gridStep", "10 px");
    CHECK(r.shared.grid_step == 10);
    r.press("Graphs...");
    CHECK(r.asked == "open graphs ");

    // 5. At 100 % the canvas shows the very pixels of the runtime, painted by the CPU or the graphics card.
    add_box(r, "a", 100, 40, 80, 60);
    add_box(r, "b", 300, 200, 120, 50);
    r.shared.run(uidoc::create_node("Label", uidoc::end_of("b"), [](mason::ui::Node& n) { n.id = "words", n.props["text"] = "Words"; }));
    r.doc().select({});
    r.shared.show_bounds = false;
    r.view().transform.set(1, 200, 100);
    r.move({5, 5});
    const auto same_as_runtime = [&](UiSurface::Path path) {  // at 100 % or a multiple
        r.frames(3);
        const auto zoom = static_cast<std::size_t>(std::lround(r.view().transform.zoom()));
        CHECK(r.at(0, 0).x == std::floor(r.at(0, 0).x) && r.at(0, 0).y == std::floor(r.at(0, 0).y));
        const auto large = r.pixels(r.at(0, 0), 640 * static_cast<int>(zoom), 360 * static_cast<int>(zoom));
        std::vector<unsigned char> shown;
        std::size_t uneven = 0;  // pixels of one of the document's that are not alike
        for (std::size_t y = 0; y < 360 * zoom; y++) {
            for (std::size_t x = 0; x < 640 * zoom; x++) {
                const unsigned char* const p = large.data() + (y * 640 * zoom + x) * 4;
                if (y % zoom == 0 && x % zoom == 0) shown.insert(shown.end(), p, p + 4);
                else uneven += std::memcmp(p, large.data() + ((y - y % zoom) * 640 * zoom + x - x % zoom) * 4, 3) != 0;
            }
        }
        uidoc::Screen runtime(r.doc().shared_archive(), {});
        std::vector<unsigned char> wanted(shown.size());
        if (path == UiSurface::Path::raster) {
            const auto picture = uidoc::picture_of(runtime, {640, 360, 1, 1});
            std::memcpy(wanted.data(), picture.pixels.data(), wanted.size());
        } else {  // Skia smooths letters a little differently there
            UiSurface surface;
            runtime.layout({640, 360, 1, 1});
            surface.paint(640, 360, [&](mp_surface& s) { uidoc::clear(s, uidoc::kBackdrop), runtime.paint(s); });
            int width = 0;
            glBindTexture(GL_TEXTURE_2D, surface.texture());
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
            int height = 0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
            std::vector<unsigned char> all(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
            glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, all.data());
            glBindTexture(GL_TEXTURE_2D, 0);
            for (std::size_t y = 0; y < 360; y++) std::memcpy(wanted.data() + y * 640 * 4, all.data() + y * static_cast<std::size_t>(width) * 4, 640 * 4);
        }
        std::size_t different = 0, painted = 0;
        for (std::size_t i = 0; i < shown.size(); i += 4) {
            different += shown[i] != wanted[i] || shown[i + 1] != wanted[i + 1] || shown[i + 2] != wanted[i + 2];
            painted += shown[i] != shown[0];
        }
        if (different > 0) std::fprintf(stderr, "%zu pixels differ\n", different);
        return different == 0 && uneven == 0 && painted > 4000;
    };
    CHECK(same_as_runtime(UiSurface::Path::raster));
    r.pick("##renderer", "GPU framebuffer");
    r.move({5, 5});
    CHECK(r.shared.gpu && same_as_runtime(UiSurface::Path::gpu));
    // Also where Fit, the wheel or a drag left it between two pixels, and enlarged; what is stored stays.
    r.view().transform.set(1, 200.5f, 100.3f);
    CHECK(same_as_runtime(UiSurface::Path::gpu) && r.view().transform.pan_x() == 200.5f && r.view().transform.pan_y() == 100.3f);
    r.view().transform.set(2.00001f, 20.4f, 11.7f);
    CHECK(same_as_runtime(UiSurface::Path::gpu));
    r.view().transform.set(1, 200, 100);
    r.pick("##renderer", "CPU raster");
    r.shared.show_bounds = true;

    // 6. Choosing: a click, one more with Ctrl, a frame around several, two clicks.
    r.click(r.middle("a"));
    CHECK(r.doc().selection() == uidoc::Keys{"a"});
    r.hold(ImGuiMod_Ctrl, true);
    r.click(r.at(410, 245));
    r.hold(ImGuiMod_Ctrl, false);
    CHECK((r.doc().selection() == uidoc::Keys{"a", "b"}));
    r.click(r.middle("a"));
    CHECK(r.doc().selection() == uidoc::Keys{"a"});
    r.click(r.at(600, 340));
    CHECK(r.doc().selection() == uidoc::Keys{"root"});
    r.drag(r.at(90, 30), {200, 150});
    CHECK(r.doc().selection() == uidoc::Keys{"a"});
    r.hold(ImGuiMod_Shift, true);
    r.drag(r.at(290, 190), {140, 70});
    r.hold(ImGuiMod_Shift, false);
    CHECK((r.doc().selection() == uidoc::Keys{"a", "b", "words"}));

    // 7. Moving: one step a drag, whole pixels, with Alt as the mouse goes, else to the edges and middles around it.
    r.doc().select({"a"});
    std::size_t steps = r.steps();
    r.hold(ImGuiMod_Alt, true);
    r.drag(r.middle("a"), {33, 21});
    CHECK(r.number("a", "left") == 133 && r.number("a", "top") == 61 && r.steps() == steps + 1 && r.doc().history().undo_label() == "Move a");
    r.hold(ImGuiMod_Alt, false);
    r.drag(r.middle("a"), {-131, -58});  // 2 and 3 pixels from the corner of the root
    CHECK(r.number("a", "left") == 0 && r.number("a", "top") == 0 && r.steps() == steps + 2);
    r.press("##snapEdges");
    r.press("##snapGrid");
    r.drag(r.middle("a"), {96, 37});
    CHECK(r.number("a", "left") == 100 && r.number("a", "top") == 40);
    r.press("##snapEdges");
    r.press("##snapGrid");
    // Several, at another zoom and scale of the UI.
    r.view().transform.set(2, 40, 40);
    r.view().ui_scale = 1.25f;
    r.frames(2);
    r.doc().select({"a", "b"});
    r.hold(ImGuiMod_Alt, true);
    r.drag(r.at(130, 60), {50, 25});  // 25 x 12.5 device pixels, 20 x 10 logical ones
    r.hold(ImGuiMod_Alt, false);
    CHECK(r.number("a", "left") == 120 && r.number("a", "top") == 50 && r.number("b", "left") == 320 && r.number("b", "top") == 210);
    CHECK(r.doc().history().undo_label() == "Move 2 elements");
    r.view().ui_scale = 1;
    r.view().transform.set(1, 200, 100);
    r.frames(2);
    r.doc().history().undo();

    // Escape in the middle takes it back, and leaves the steps before it alone.
    steps = r.steps();
    r.doc().select({"a"});
    r.move(r.middle("a"));
    r.button(0, true);
    r.move({r.middle("a").x + 60, r.middle("a").y + 90});
    CHECK(r.panel.dragging() && r.number("a", "left") != 100 && r.steps() == steps + 1);
    r.tap(ImGuiKey_Escape);
    CHECK(!r.panel.dragging() && r.number("a", "left") == 100 && r.number("a", "top") == 40 && r.steps() == steps);
    r.button(0, false);

    // 8. Resizing by the handles: the far edge stays, Shift keeps the proportions.
    r.hold(ImGuiMod_Alt, true);
    r.drag(r.at(180, 100), {41, 30});
    CHECK(r.number("a", "width") == 121 && r.number("a", "height") == 90 && r.number("a", "left") == 100 && r.doc().history().undo_label() == "Resize a");
    r.doc().history().undo();
    r.frames(2);
    r.drag(r.at(100, 70), {-25, 30});
    CHECK(r.number("a", "width") == 105 && r.number("a", "left") == 75 && r.number("a", "height") == 60);
    r.doc().history().undo();
    r.frames(2);
    r.hold(ImGuiMod_Shift, true);
    r.drag(r.at(180, 100), {40, 5});
    r.hold(ImGuiMod_Shift, false);
    CHECK(r.number("a", "width") == 120 && r.number("a", "height") == 90);
    r.doc().history().undo();
    r.hold(ImGuiMod_Alt, false);
    r.frames(2);

    // 9. What is placed by its container goes to another place in the tree.
    r.open.activate(first.get());
    r.view().frame_width = 640, r.view().frame_height = 400;
    r.frames(2);
    r.view().transform.set(1, 200, 100);
    r.frames(2);
    r.doc().select({"quit"});
    const ImVec2 play = r.beside("play"), quit = r.beside("quit");
    r.drag(quit, {0, play.y - 30 - quit.y});  // between the title and the first button
    const mason::ui::Node* const menu = r.shared.node("panel");
    CHECK(menu && menu->children.size() == 4 && menu->children[1]->id == "quit" && r.steps() == 1);
    r.doc().history().undo();
    // An entry of the palette: the line follows it, letting go puts it there.
    r.drop("widget:Toggle", {quit.x + 3, quit.y + 30});
    CHECK(r.steps() == 1 && r.shared.node("panel")->children.size() == 5 && r.shared.node("panel")->children.back()->type == "Toggle");
    r.doc().history().undo();
    r.frames(2);

    // 10. The menu of the right button, which a drag with it does not open; moving and zooming the view.
    r.click(r.middle("play"), 1);
    CHECK(DesignerRig::popup());
    r.tap(ImGuiKey_Escape);
    const float x = r.view().transform.pan_x(), y = r.view().transform.pan_y();
    r.drag(r.middle("play"), {30, 40}, 1);
    CHECK(!DesignerRig::popup() && r.view().transform.pan_x() == x + 30 && r.view().transform.pan_y() == y + 40 && !r.view().auto_fit);
    r.drag(r.middle("play"), {-30, -40}, 2);
    CHECK(r.view().transform.pan_x() == x && r.view().transform.pan_y() == y);
    r.hold(ImGuiKey_Space, true);
    r.drag(r.middle("play"), {10, 0});
    r.hold(ImGuiKey_Space, false);
    CHECK(r.view().transform.pan_x() == x + 10 && r.steps() == 0);
    const ImVec2 under = r.middle("play");
    r.move(under);
    r.wheel(1);
    CHECK(std::abs(r.view().transform.zoom() - 1.15f) < 1e-5f && std::abs(r.middle("play").x - under.x) < 0.01f);
    r.doc().select({"play"});
    r.shared.frame_selection = true;
    r.frames(2);
    CHECK(r.view().transform.zoom() > 2 && !r.view().auto_fit);
    r.view().transform.set(1, 200, 100);

    // 11. Forced states, and aligning.
    r.press(":hover##fshover");
    CHECK(r.shared.stage()->forced_states("play").contains("hover") && r.shared.element("play").has_state("hover"));
    r.press("Clear##fsClear");
    CHECK(r.shared.stage()->all_forced_states().empty() && !r.shared.element("play").has_state("hover") && !r.doc().unsaved());
    r.open.activate(second.get());
    r.frames(2);
    r.doc().select({"a"});
    r.frames(2);
    r.press("##alRIGHT");
    CHECK(r.number("a", "left") == 560);
    r.press("##alBOTTOM");
    CHECK(r.number("a", "top") == 300);

    // 12. What a crash left, in a banner.
    uidoc::Recovery::Slot slot;
    CHECK(r.open.recovery().write(r.doc()) && r.open.recovery().slots().size() == 1);
    slot = r.open.recovery().slots().front();
    r.panel.offer_recovery(second, slot);
    while (r.doc().history().undo()) {}
    r.frames(2);
    r.press("Restore");
    CHECK(r.number("a", "left") == 560);
    r.panel.offer_recovery(second, slot);
    r.frames(2);
    r.press("Discard");
    CHECK(r.open.recovery().slots().empty());

    // 13. A preview takes the mouse, the wheel and the keys, and leaves the document alone.
    r.shared.run(uidoc::create_node("TextField", uidoc::end_of("root"), [](mason::ui::Node& n) {
        n.id = n.name = "field";
        n.style = {{"position", "absolute"}, {"left", 20.0}, {"top", 20.0}, {"width", 200.0}, {"height", 30.0}};
    }));
    r.view().transform.set(1, 200, 100);
    const std::uint64_t revision = r.doc().revision();
    r.press("##mode_1");
    CHECK(r.shared.stage()->mode() == uidoc::Stage::Mode::preview && !r.panel.preview_has_keyboard());
    r.click(r.middle("field"));
    CHECK(r.panel.preview_has_keyboard() && r.shared.screen()->focused().key() == "field");
    r.type("hello");
    r.key(GLFW_KEY_BACKSPACE);
    r.frames(2);
    CHECK(r.shared.element("field").text("text") == "hell");
    CHECK(r.doc().revision() == revision && r.doc().selection() == uidoc::Keys{"field"});
    const float zoom = r.view().transform.zoom();
    r.wheel(1);
    CHECK(r.view().transform.zoom() == zoom);
    r.hold(ImGuiMod_Ctrl, true);
    r.wheel(1);
    r.hold(ImGuiMod_Ctrl, false);
    CHECK(r.view().transform.zoom() > zoom);
    r.press("Restart");
    CHECK(r.shared.stage()->mode() == uidoc::Stage::Mode::preview && r.shared.element("field").text("text").empty());
    r.press("##mode_0");
    CHECK(r.shared.stage()->mode() == uidoc::Stage::Mode::design && !r.panel.preview_has_keyboard());

    // 14. Two clicks go inside a component; what is chosen there cannot be moved from here.
    // (samples of components need their file in the project)
    CHECK(write_file(folder / "UI/demo/ui/knob.omui", mason::ui::author::write_omui(uidoc::make_document(uidoc::Template::button_component, "demo:ui/knob", "Knob"))));
    r.project.entries(true);
    r.drop("component:demo:ui/knob", r.at(410, 310));
    const std::string knob = r.doc().primary();
    CHECK(r.shared.node(knob) && r.shared.node(knob)->instance);
    r.double_click(r.middle(knob.c_str()));
    CHECK(uidoc::is_inner(r.doc().primary()) && r.doc().primary().starts_with(knob + "/"));
    steps = r.steps();
    r.drag(r.middle(knob.c_str()), {40, 40});
    CHECK(r.steps() == steps && !r.panel.dragging());

    // 15. In a window of its own the CPU paints, whatever the list says, and a preview there gets the keys of that window. Nobody else loses any.
    r.shared.run(uidoc::delete_nodes({knob}));
    r.shared.gpu = true;
    r.view().transform.set(1, 200.5f, 100.5f);
    r.doc().select({});
    r.shared.show_bounds = false;
    r.frames(3);
    CHECK(UiSurface::skia_contexts() == 1);
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    r.popped_out = true;
    r.frames(6);
    GLFWwindow* const own = r.own_window();
    CHECK(own && own != window.handle() && DesignerRig::designer()->Viewport != ImGui::GetMainViewport());
    ImGui::GetIO().AddMousePosEvent(5, 5);
    CHECK(UiSurface::skia_contexts() == 0);
    CHECK(same_as_runtime(UiSurface::Path::raster));
    ImGui::SetWindowFocus(uiwork::DesignerPanel::kTitle);
    r.press("##mode_1");
    CHECK(r.shared.stage()->mode() == uidoc::Stage::Mode::preview && r.shared.screen()->focus(r.shared.element("field")));
    const auto type = [&](GLFWwindow* into, unsigned letter) {
        ImGui_ImplGlfw_CharCallback(into, letter);
        r.frames(2);
    };
    r.frames(2);
    type(own, 'a');
    type(own, 'b');
    ImGui_ImplGlfw_KeyCallback(own, GLFW_KEY_BACKSPACE, 0, GLFW_PRESS, 0);
    r.frames(1);
    ImGui_ImplGlfw_KeyCallback(own, GLFW_KEY_BACKSPACE, 0, GLFW_RELEASE, 0);
    r.frames(1);
    CHECK(r.panel.preview_has_keyboard() && r.shared.element("field").text("text") == "a" && !*r.field);
    ImGui::SetWindowFocus("Beside");
    r.frames(1);
    ImGui::ActivateItemByID(ImHashStr("##field", 0, ImGui::FindWindowByName("Beside")->ID));
    r.frames(3);
    type(window.handle(), 'x');
    CHECK(std::string(r.field) == "x" && r.shared.element("field").text("text") == "a" && !r.panel.preview_has_keyboard());
    // Back in the main window it still has them.
    r.popped_out = false;
    r.frames(4);
    ImGui::SetWindowFocus(uiwork::DesignerPanel::kTitle);
    CHECK(r.own_window() == window.handle() && UiSurface::skia_contexts() == 1 && r.shared.screen()->focus(r.shared.element("field")));
    r.frames(2);
    type(window.handle(), 'c');
    CHECK(r.shared.element("field").text("text").contains('c') && std::string(r.field) == "x");
}
