// The C++ editor with its windows (apps/editor, OpenMason #7), worked like somebody would, without a desktop: GLFW's null
// platform. Exit code 77 (skipped) where the machine has no OpenGL 3.3 to offer there.

#include "app/editor.hpp"
#include "app/ui.hpp"
#include "app/window.hpp"
#include "view/gl.hpp"
#include "view/viewport.hpp"

#include <imgui_impl_glfw.h>
#include <imgui_internal.h>

#include <chrono>
#include <cstdio>
#include <stdexcept>

using namespace mason::editor;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("mason-ui-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// The editor, and hands to use it with: widgets are pressed by their label in the window that holds them.
class Session {
public:
    Session(const AppPaths& paths, Window& window)
        : ui_(window.handle(), paths.config / "layout.ini"), editor(paths, {fs::path(MASON_EDITOR_FIXTURES) / "plugins"}, &window) {
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        editor.start();
        frames(3);
    }

    void frames(int n = 2) {
        for (int i = 0; i < n; ++i) {
            ui_.begin_frame();
            editor.draw(0.016f);
            ui_.end_frame();
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }

    // The front window whose own name begins so.
    static ImGuiWindow* window(std::string_view part) {
        ImGuiContext& g = *GImGui;
        for (int i = g.Windows.Size; i-- > 0;) {
            // A child's name is "parent/name_id".
            std::string_view name = g.Windows[i]->Name;
            name.remove_prefix(name.rfind('/') + 1);
            if (g.Windows[i]->Active && name.starts_with(part)) return g.Windows[i];
        }
        return nullptr;
    }
    static ImGuiID id(std::string_view in, std::initializer_list<const char*> labels) {
        const ImGuiWindow* w = window(in);
        if (!w) return 0;
        ImGuiID at = w->ID;
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        return at;
    }
    void press(std::string_view in, std::initializer_list<const char*> labels) {
        const ImGuiID item = id(in, labels);
        CHECK(item != 0);
        ImGui::ActivateItemByID(item);
        frames(3);
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }
    void key(ImGuiKey k, bool ctrl = false) {
        ImGuiIO& io = ImGui::GetIO();
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(k, true);
        frames(1);
        io.AddKeyEvent(k, false);
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frames(2);
    }
    void run(const char* command) {
        const Command* c = editor.known().commands.find(command);
        CHECK(c && c->run);
        if (c && c->run) c->run();
        frames(3);
    }
    static bool popup(const char* title) { return ImGui::FindWindowByName(title) && ImGui::FindWindowByName(title)->Active; }

private:
    Ui ui_;

public:
    Editor editor;
};

// Every panel lies in the workspace's dock space, and what is shown covers it.
void check_docked(Session& s, const WorkspaceInfo& w) {
    for (const std::string& name : w.workspace->panels()) {
        const ImGuiWindow* panel = ImGui::FindWindowByName(name.c_str());
        CHECK(panel && panel->DockNode);
        if (!panel || !panel->DockNode) continue;
        CHECK(ImGui::DockNodeGetRootNode(panel->DockNode)->ID == Workspaces::dock_space_id(w.id));
        CHECK(panel->Size.x > 80 && panel->Size.y > 60);
    }
    (void)s;
}

void hub_and_project(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    CHECK(s.editor.in_hub());
    // New project, by the button and the keyboard.
    s.press("##hub", {"New Project..."});
    CHECK(Session::popup("New Project"));
    s.type("My Fence");
    s.key(ImGuiKey_Enter);
    const fs::path file = paths.projects() / "My Fence" / "My Fence.omp";
    CHECK(fs::exists(file) && !s.editor.in_hub() && s.editor.session().is_open());
    CHECK(s.editor.session().target() == "stonebreak");  // the first game there is

    // A model beside it, opened, belongs to the project once that is saved.
    CHECK(!s.editor.session().dirty());
    const fs::path shapes = paths.projects() / "Biome";
    s.run("project.new");  // nothing to save: straight to the hub with the dialog
    CHECK(s.editor.in_hub() && Session::popup("New Project"));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("New Project"));

    CHECK(s.editor.open_project(file));
    for (const WorkspaceInfo* w : s.editor.workspaces().registry().all()) check_docked(s, (s.frames(3), *w));
    s.press("##main", {"Grid"});
    CHECK(s.editor.session().dirty() && !s.editor.viewer().options().grid);
    s.key(ImGuiKey_S, true);
    CHECK(!s.editor.session().dirty());
    CHECK(!ProjectFile::parse(*read_file(file))->viewport().grid);
    s.key(ImGuiKey_G, true);  // a key of the workspace
    CHECK(s.editor.viewer().options().grid);

    // Quitting with changes asks first.
    s.press("##main", {"Unrendered"});
    CHECK(s.editor.session().dirty());
    s.editor.ask_to_quit();
    s.frames(3);
    CHECK(Session::popup("Unsaved Changes") && !s.editor.wants_to_quit());
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("Unsaved Changes") && !s.editor.wants_to_quit() && s.editor.session().dirty());
    s.editor.ask_to_quit();
    s.frames(3);
    s.press("Unsaved Changes", {"Don't Save"});
    CHECK(s.editor.wants_to_quit());
    CHECK(!ProjectFile::parse(*read_file(file))->viewport().unrendered);
}

void models_and_layout(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path cow = fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs/SB_Cow.sbe";
    CHECK(s.editor.open_path(cow));
    s.frames(3);
    Viewer& v = s.editor.viewer();
    CHECK(v.file() && v.file()->object_id() == "stonebreak:cow" && v.show_state("Walking"));
    s.frames(5);
    const float before = v.camera().distance();
    v.frame_model();
    s.frames(60);
    CHECK(v.camera().distance() < before && v.camera().distance() > 1);
    CHECK(!s.editor.open_path(fs::path(MASON_EDITOR_FIXTURES) / "plugins/hello/hello.lua") && v.message().contains("no plugin"));
    CHECK(v.file());  // what was open stays

    // The layout: reset, a window of its own, and back.
    const WorkspaceInfo& w = *s.editor.workspaces().registry().find(Viewer::kId);
    ImGui::DockBuilderRemoveNodeDockedWindows(Workspaces::dock_space_id(w.id));
    s.frames(3);
    CHECK(!ImGui::FindWindowByName(w.workspace->panels()[0].c_str())->DockNode);
    s.run("layout.reset");
    check_docked(s, w);

    // A right click on a tab opens its menu and does not choose the tab.
    struct Second final : Workspace {
        void build_layout(ImGuiID dock, ImVec2) override { ImGui::DockBuilderDockWindow("Second", dock); }
        std::vector<std::string> panels() const override { return {"Second"}; }
        void draw_panels(float, bool shown) override {
            if (shown) ImGui::Begin("Second"), ImGui::End();
        }
    };
    s.editor.workspaces().registry().add("test", {"second", "Second", true, 1, std::make_shared<Second>()});
    s.editor.workspaces().open("second");
    s.editor.workspaces().open(Viewer::kId);
    s.frames(3);
    CHECK(s.editor.workspaces().active() == Viewer::kId);
    ImGuiTabBar* bar = ImGui::TabBarFindByID(Session::id("##main", {"##workspaces"}));
    CHECK(bar && bar->Tabs.Size == 2);
    if (bar && bar->Tabs.Size == 2) {
        const ImGuiTabItem& tab = bar->Tabs[0].ID == bar->SelectedTabId ? bar->Tabs[1] : bar->Tabs[0];
        ImGuiIO& io = ImGui::GetIO();
        // Through the backend, which else reports where the real mouse is.
        ImGui_ImplGlfw_CursorEnterCallback(window.handle(), 1);
        ImGui_ImplGlfw_CursorPosCallback(window.handle(), static_cast<double>(bar->BarRect.Min.x + tab.Offset + 10),
                                         static_cast<double>(bar->BarRect.GetCenter().y));
        s.frames(2);
        io.AddMouseButtonEvent(1, true);
        s.frames(2);
        io.AddMouseButtonEvent(1, false);
        s.frames(2);
        CHECK(s.editor.workspaces().active() == Viewer::kId);
        CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
        s.press("##Popup", {"Open in Own Window"});
        const ImGuiWindow* own = ImGui::FindWindowByName("Second - Open Mason###own-second");
        CHECK(own && own->Active && s.editor.workspaces().active() == Viewer::kId);
        CHECK(ImGui::FindWindowByName("Second") && ImGui::FindWindowByName("Second")->DockNode);
    }
}

void preferences(const AppPaths& paths, Window& window) {
    // A layout of an older version is built again.
    {
        Preferences p(paths.config / "config.properties");
        CHECK(p.integer(std::string(pref::kLayoutPrefix) + Viewer::kId, 0) == Viewer::kLayoutVersion);
        p.set(std::string(pref::kLayoutPrefix) + Viewer::kId, 0);
        CHECK(p.save());
    }
    // One that holds none of the panels, too: a stale file.
    Session s(paths, window);
    s.press("##hub", {"Continue Without Project"});
    s.frames(4);
    check_docked(s, *s.editor.workspaces().registry().find(Viewer::kId));
    CHECK(s.editor.preferences().integer(std::string(pref::kLayoutPrefix) + Viewer::kId, 0) == Viewer::kLayoutVersion);

    s.key(ImGuiKey_Comma, true);
    CHECK(Session::popup("Preferences"));
    s.press("##pages", {"Appearance"});
    const ImVec4 dark = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    s.press("##page_", {"Mason Spectrum Light"});
    CHECK(ImGui::GetStyle().Colors[ImGuiCol_WindowBg].x > dark.x + 0.5f);
    s.press("##pages", {"Keyboard"});
    s.press("##pages", {"Plugins"});
    // A page a plugin describes: typed into, applied, kept.
    s.press("##pages", {"Hello"});
    s.press("##page_", {"name", "##v"});
    s.key(ImGuiKey_A, true);
    s.type("you");
    s.key(ImGuiKey_Enter);
    s.press("##page_", {"Apply"});
    CHECK(s.editor.plugins().setting("hello", "name") == "you");
    CHECK(read_file(paths.plugin_settings() / "hello.properties").value_or("").contains("name=you"));
}

void backends() {
    CHECK(choose_backend("", true, true, true).backend == Backend::x11 && choose_backend("", true, true, true).note.empty());
    CHECK(choose_backend("", false, false, false).backend == Backend::standard);
    CHECK(choose_backend("Wayland", true, true, true).backend == Backend::wayland);
    CHECK(choose_backend("wayland", true, true, false).backend == Backend::standard);
    CHECK(choose_backend("any", true, true, true).backend == Backend::standard);
    CHECK(choose_backend("headless", false, false, false).backend == Backend::headless);
    CHECK(!choose_backend("beos", true, true, true).note.empty() && !choose_backend("", true, false, true).note.empty());
}

}  // namespace

int main() {
    backends();
    const TempFolder folder;
    const AppPaths paths{folder.path / "config", folder.path / "data"};
    try {
        Window::Options o;
        o.headless = true;
        Window window(o);
        hub_and_project(paths, window);
        models_and_layout(paths, window);
        preferences(paths, window);
    } catch (const std::runtime_error& e) {
        const std::string_view why = e.what();
        if (!why.contains("OpenGL") && !why.contains("GLFW")) throw;
        std::printf("skipped: %s\n", e.what());
        return failures ? 1 : 77;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    return failures ? 1 : 0;
}
