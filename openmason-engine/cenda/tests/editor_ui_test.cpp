// The C++ editor with its windows (apps/editor, OpenMason #7), worked like somebody would, without a desktop: GLFW's null
// platform. Exit code 77 (skipped) where the machine has no OpenGL 3.3 to offer there.

#include "app/agent/agents.hpp"
#include "app/asset/form_ui.hpp"
#include "app/asset/object_picker.hpp"
#include "app/asset/sound_preview.hpp"
#include "app/cards.hpp"
#include "app/document_tabs.hpp"
#include "app/editor.hpp"
#include "app/java_layout.hpp"
#include "app/mesh_workspace.hpp"
#include "app/ui.hpp"
#include "app/uidoc/designer_panel.hpp"
#include "app/uidoc/details_panel.hpp"
#include "app/uidoc/drag_payloads.hpp"
#include "app/uidoc/styles_panel.hpp"
#include "app/uidoc/ui_thumbnails.hpp"
#include "app/uidoc/value_fields.hpp"
#include "app/window.hpp"
#include "asset/container.hpp"
#include "editor_asset_small_game.hpp"
#include "json.hpp"
#include "app/uidoc/graph_window.hpp"
#include "app/uidoc/sprites_panel.hpp"
#include "graph_kinds.hpp"
#include "model/scaffold.hpp"
#include "omui.hpp"
#include "paint/texture_document.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/animation_commands.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/picture.hpp"
#include "uidoc/hierarchy.hpp"
#include "uidoc/images.hpp"
#include "uidoc/override_commands.hpp"
#include "view/gl.hpp"
#include "view/ui_surface.hpp"
#include "view/viewport.hpp"

#include <imgui_impl_glfw.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <variant>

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

// The assistant asks its server whether it is there: in tests nobody's own, but a port without one.
const AppPaths& offline(const AppPaths& paths) {
    const fs::path file = paths.config / "assistant.properties";
    if (!fs::exists(file)) CHECK(write_file(file, "assistant.endpoint=http\\://127.0.0.1\\:9/v1\n"));
    return paths;
}

// The editor, and hands to use it with: widgets are pressed by their label in the window that holds them.
class Session {
public:
    Session(const AppPaths& paths, Window& window, const std::vector<fs::path>& plugins = {fs::path(MASON_EDITOR_FIXTURES) / "plugins"})
        : window_(window.handle()), ui_(window.handle(), paths.config / "layout.ini"), editor(offline(paths), plugins, &window) {
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        editor.start();
        frames(3);
    }

    void frames(int n = 2, float delta = 0) {
        for (int i = 0; i < n; ++i) {
            ui_.begin_frame();
            if (delta > 0) ImGui::GetIO().DeltaTime = delta;
            editor.draw(delta > 0 ? delta : 0.016f);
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
        if (!item) std::fprintf(stderr, "no window %.*s\n", static_cast<int>(in.size()), in.data());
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
    // Through the backend, which else reports where the real mouse is.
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
        frames(2);
    }
    // Two clicks are one however long the frames between them take: on a busy runner, longer than ImGui waits by default.
    void double_click(ImVec2 at) {
        ImGuiIO& io = ImGui::GetIO();
        const float wait = std::exchange(io.MouseDoubleClickTime, 60.f), single = std::exchange(io.MouseSingleClickDelay, 61.f);  // ImGui wants that one longer
        click(at);
        click(at);
        io.MouseDoubleClickTime = wait;
        io.MouseSingleClickDelay = single;
    }
    // Presses a button of a dialog and waits for what comes after it.
    void answer(const char* dialog, const char* choice) {
        CHECK(popup(dialog));
        press(dialog, {choice});
    }
    void run(const char* command) {
        const Command* c = editor.known().commands.find(command);
        CHECK(c && c->run);
        if (c && c->run) c->run();
        frames(3);
    }
    static bool popup(const char* title) { return ImGui::FindWindowByName(title) && ImGui::FindWindowByName(title)->Active; }

private:
    GLFWwindow* window_;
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
    s.press("##hub-nav", {"+  New Project"});
    CHECK(Session::window("##hub-panel"));
    s.press("##hub-panel", {"##name"});
    s.type("My Fence");
    s.press("##hub-panel", {"Create Project"});
    const fs::path file = paths.projects() / "My Fence" / "My Fence.omp";
    CHECK(fs::exists(file) && !s.editor.in_hub() && s.editor.session().is_open());
    CHECK(s.editor.session().target() == "stonebreak");  // the first game there is
    // It begins with a blank model in the model editor.
    CHECK(s.editor.workspaces().active() == MeshWorkspace::kId);
    CHECK(s.editor.models().active() && s.editor.models().active()->state()->parts.size() == 1 && !s.editor.models().active()->unsaved());

    // The house at the right end of the menu bar goes to the hub.
    const ImGuiWindow* const shell = Session::window("###shell");
    CHECK(shell);
    if (shell) s.click({shell->Pos.x + shell->Size.x - ImGui::GetStyle().WindowPadding.x - 12, shell->MenuBarRect().GetCenter().y});
    CHECK(s.editor.in_hub() && !s.editor.session().is_open());
    CHECK(s.editor.open_project(file));
    s.frames(3);

    // A model beside it, opened, belongs to the project once that is saved.
    CHECK(!s.editor.session().dirty());
    const fs::path shapes = paths.projects() / "Biome";
    s.run("project.new");  // nothing to save: straight to the hub with the panel
    CHECK(s.editor.in_hub() && Session::window("##hub-panel"));
    s.press("##hub-nav", {"Home"});
    s.frames(40, 0.05f);
    CHECK(!Session::window("##hub-panel"));

    CHECK(s.editor.open_project(file));
    for (const WorkspaceInfo* w : s.editor.workspaces().registry().all()) {
        s.editor.workspaces().open(w->id);
        if (w->id == TextureWorkspace::kId) s.editor.textures().show_all_panels();
        s.frames(3);
        check_docked(s, *w);
    }
    s.editor.workspaces().open(Viewer::kId);
    s.frames(3);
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

void hub(const AppPaths& paths, Window& window) {
    const AppPaths local{paths.config / "hub", paths.data / "hub"};
    const fs::path projects = local.projects();
    const fs::path alpha = projects / "Alpha" / "Alpha.omp";
    const fs::path beta = projects / "Beta" / "Beta.omp";
    const fs::path external = local.data / "External" / "External.omp";
    const fs::path missing = local.data / "Missing" / "Missing.omp";
    const fs::path keep = alpha.parent_path() / "keep.txt";
    std::string error;
    ProjectSession alpha_project, beta_project, external_project;
    CHECK(alpha_project.save_as(alpha, "Alpha", &error));
    CHECK(beta_project.save_as(beta, "Beta", &error));
    CHECK(external_project.save_as(external, "External", &error));
    CHECK(write_file(keep, "keep"));
    ProjectList recents(local.config / "recent-projects.json", projects);
    recents.opened(external, "External");
    recents.opened(missing, "Missing");
    CHECK(!fs::exists(missing));

    Session s(local, window);
    CHECK(s.editor.in_hub());
    const auto project_id = [](const fs::path& file) { return "project:" + to_utf8(file); };
    const std::string alpha_id = project_id(alpha);
    const std::string beta_id = project_id(beta);
    const std::string external_id = project_id(external);
    const std::string missing_id = project_id(missing);
    const auto project_name = [](const fs::path& file) {
        std::string name;
        if (const auto text = read_file(file)) {
            if (const auto project = ProjectFile::parse(*text)) name = project->name();
        }
        return name;
    };
    const auto close_panel = [&] {
        s.press("##hub-nav", {"Home"});
        s.frames(40, 0.05f);
    };

    // A project chooses its panel, and choosing it again closes it.
    s.press("##hub-body", {alpha_id.c_str()});
    CHECK(Session::window("##hub-panel"));
    s.press("##hub-body", {alpha_id.c_str()});
    s.frames(40, 0.05f);
    CHECK(!Session::window("##hub-panel"));

    // A right click chooses it, too, and offers what can be done. The first row is the missing one: opened last.
    const auto any_popup = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); };
    const ImGuiWindow* body = Session::window("##hub-body");
    const float em = ImGui::GetFontSize();
    const auto row = [&](float y) { return ImVec2(body->Pos.x + em * 5, y); };
    float y = body->Pos.y + em * 8;  // below the heading of the templates, among their cards: nothing to open there
    s.click(row(y), 1);
    CHECK(!any_popup());
    for (; y < body->Pos.y + body->Size.y && !any_popup(); y += em * 2) s.click(row(y), 1);
    CHECK(any_popup() && Session::window("##hub-panel"));
    s.key(ImGuiKey_Escape);
    CHECK(!any_popup() && Session::window("##hub-panel"));  // of the two the menu closes first
    close_panel();
    CHECK(!Session::window("##hub-panel"));

    // The panel opens the project; closing it returns to an empty home screen.
    s.press("##hub-body", {alpha_id.c_str()});
    s.press("##hub-panel", {"Open Project"});
    CHECK(!s.editor.in_hub() && s.editor.session().path() == alpha);
    s.run("project.close");
    CHECK(s.editor.in_hub() && !s.editor.session().is_open());
    s.frames(40, 0.05f);
    CHECK(!Session::window("##hub-panel"));

    // A search hides the other projects, so their old ids cannot be pressed.
    s.press("##hub-page", {"##search"});
    s.type("lph");
    s.press("##hub-body", {beta_id.c_str()});
    s.frames(40, 0.05f);
    CHECK(!Session::window("##hub-panel"));
    s.press("##hub-page", {"##search"});
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Backspace);

    // Only what was opened once can be renamed: Alpha was, just now, Beta never.
    s.press("##hub-body", {beta_id.c_str()});
    s.press("##hub-panel", {"Rename"});
    CHECK(!Session::popup("Rename Project"));
    s.press("##hub-body", {alpha_id.c_str()});
    s.press("##hub-panel", {"Rename"});
    CHECK(Session::popup("Rename Project"));
    s.key(ImGuiKey_A, true);
    s.type("Renamed");
    s.key(ImGuiKey_Enter);
    const fs::path renamed = alpha.parent_path() / "Renamed.omp";
    CHECK(!fs::exists(alpha) && fs::exists(renamed) && project_name(renamed) == "Renamed");
    close_panel();
    const std::string renamed_id = project_id(renamed);
    s.press("##hub-body", {renamed_id.c_str()});
    CHECK(Session::window("##hub-panel"));
    close_panel();

    // Removing one takes it off the list; its file goes only when that is asked for, and what lies beside it never.
    const auto listed = [&](const fs::path& file) {
        ProjectList now(local.config / "recent-projects.json", projects);
        return std::ranges::any_of(now.entries(), [&](const ProjectEntry& e) { return normalized(e.path) == normalized(file); });
    };
    s.press("##hub-body", {missing_id.c_str()});
    s.press("##hub-panel", {"Remove Project"});
    s.press("Delete Project", {"Delete"});
    CHECK(!listed(missing) && !Session::popup("Delete Project"));
    close_panel();
    s.press("##hub-body", {external_id.c_str()});
    s.press("##hub-panel", {"Remove Project"});
    s.press("Delete Project", {"Delete"});
    CHECK(!listed(external) && fs::exists(external));
    close_panel();
    s.press("##hub-body", {renamed_id.c_str()});
    s.press("##hub-panel", {"Remove Project"});
    s.press("Delete Project", {"Also delete .OMP file from disk"});
    s.press("Delete Project", {"Delete"});
    CHECK(!fs::exists(renamed) && fs::exists(keep));
    close_panel();

    // A new project starts empty; an existing name is refused, and the folder choice is honored.
    const auto project_count = [&] {
        ProjectList list(local.config / "recent-projects.json", projects);
        return list.entries().size();
    };
    const std::size_t before_empty = project_count();
    s.press("##hub-body", {"template:blank-template"});
    s.frames(40, 0.05f);
    CHECK(Session::window("##hub-panel"));
    s.press("##hub-panel", {"##name"});
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Backspace);
    s.press("##hub-panel", {"Create Project"});
    CHECK(s.editor.in_hub() && Session::window("##hub-panel") && project_count() == before_empty);

    const auto beta_bytes = read_file(beta);
    s.press("##hub-panel", {"##name"});
    s.key(ImGuiKey_A, true);
    s.type("Beta");
    s.press("##hub-panel", {"Create Project"});
    CHECK(s.editor.in_hub() && Session::window("##hub-panel"));
    CHECK(read_file(beta) == beta_bytes && fs::exists(beta) && !fs::exists(projects / "Beta.omp"));

    s.press("##hub-panel", {"Create project subfolder"});
    s.press("##hub-panel", {"##name"});
    s.key(ImGuiKey_A, true);
    s.type("Fresh");
    s.press("##hub-panel", {"Create Project"});
    const fs::path fresh = projects / "Fresh.omp";
    CHECK(fs::exists(fresh) && !fs::exists(projects / "Fresh" / "Fresh.omp"));
    CHECK(!s.editor.in_hub() && s.editor.session().path() == fresh && project_name(fresh) == "Fresh");
    s.run("project.close");
    s.frames(40, 0.05f);
    CHECK(s.editor.in_hub() && !Session::window("##hub-panel"));

    s.press("##hub-nav", {"Learn"});
    s.press("##hub-nav", {"Home"});
    s.press("##hub-body", {"Grid"});
    s.press("##hub-body", {"List"});
    CHECK(s.editor.in_hub());
}

// The File menu, as somebody uses it: opened with the mouse, and what is chosen in it.
void file_menu(const AppPaths& paths, Window& window) {
    const AppPaths local{paths.config / "menu", paths.data / "menu"};
    std::error_code ec;
    fs::create_directories(local.projects(), ec);
    Session s(local, window);
    const auto choose = [&](std::initializer_list<const char*> labels) {
        s.click({ImGui::GetFontSize() * 1.5f, ImGui::GetFontSize() * 0.8f});  // the first one
        for (const char* label : labels) {
            s.frames(3);
            const ImGuiWindow* const menu = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
            CHECK(menu != nullptr);
            if (!menu) return;
            ImGui::ActivateItemByID(ImHashStr(label, 0, menu->ID));
        }
        s.frames(4);
    };
    s.run("model.new");
    const auto& models = s.editor.models().documents()->all();
    CHECK(models.size() == 1);
    choose({"New Model"});
    CHECK(models.size() == 2 && s.editor.document() == models.back().get());

    // Saved without having been open, it is the project that is open now.
    choose({"Save Project As..."});
    s.key(ImGuiKey_A, true);
    s.type("Late");
    s.key(ImGuiKey_Enter);
    const fs::path file = local.projects() / "Late.omp";
    CHECK(fs::exists(file) && s.editor.session().path() == file && s.editor.session().target().empty() && !s.editor.targets().active());
    choose({"Game Target", "Stonebreak##target_stonebreak"});
    CHECK(s.editor.session().target() == "stonebreak" && s.editor.session().dirty() && s.editor.targets().active());
    choose({"Save Project"});
    CHECK(!s.editor.session().dirty() && ProjectFile::parse(*read_file(file))->target({}) == "stonebreak");
}

// The other menus are the Java editor's too: nothing of another workspace in them, and the panels of the model editor to switch.
void menus(const AppPaths& paths, Window& window) {
    const AppPaths local{paths.config / "menus", paths.data / "menus"};
    Session s(local, window);
    std::string error;
    ProjectSession fresh;
    const fs::path project = local.projects() / "Menus.omp";
    CHECK(fresh.save_as(project, "Menus", &error) && s.editor.open_project(project));
    s.frames(4);
    for (const MenuEntry* e : s.editor.known().menu_entries.all()) {
        const Command* c = s.editor.known().commands.find(e->command);
        CHECK(e->draw || (c && c->context == kGlobalContext));
    }
    const auto choose = [&](const char* menu, std::initializer_list<const char*> labels) {
        s.press("###shell", {"##MenuBar", menu});
        for (const char* label : labels) {
            const ImGuiWindow* const open = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
            CHECK(open != nullptr);
            if (!open) return;
            ImGui::ActivateItemByID(ImHashStr(label, 0, open->ID));
            s.frames(3);
        }
        s.frames(3);
    };
    constexpr const char *kBrowser = "Project Browser###model.browser", *kProperties = "Model Properties###model.properties", *kRigging = "Rigging###model.rigging";
    const auto shows = [](const char* panel) {
        const ImGuiWindow* w = ImGui::FindWindowByName(panel);
        return w && w->WasActive;
    };
    const ImGuiID home = ImGui::FindWindowByName(kBrowser)->DockId;
    CHECK(shows(kBrowser) && shows(kProperties));
    choose("View", {"Project Browser"});
    CHECK(!shows(kBrowser) && shows(kProperties));
    s.run("project.save");
    CHECK(!ProjectFile::parse(*read_file(project))->panels().browser && ProjectFile::parse(*read_file(project))->panels().properties);
    choose("View", {"Project Browser"});
    CHECK(shows(kBrowser) && ImGui::FindWindowByName(kBrowser)->DockId == home);

    choose("View", {"Layout", "Full Screen Viewport"});
    CHECK(!shows(kBrowser) && !shows(kProperties) && !shows(kRigging) && !s.editor.models().shown().toolbar);
    s.press("###shell", {"##MenuBar", "Show Toolbar"});
    CHECK(s.editor.models().shown().toolbar);
    choose("View", {"Layout", "Reset to Default"});
    CHECK(shows(kBrowser) && shows(kProperties) && shows(kRigging));
    check_docked(s, *s.editor.workspaces().registry().find(MeshWorkspace::kId));

    choose("View", {"Layout", "Texturing Layout"});
    CHECK(!s.editor.models().options().grid && !s.editor.models().options().axes);
    choose("View", {"Show Grid"});
    CHECK(s.editor.models().options().grid);
    choose("Tools", {"Animation Editor###animation.open"});
    CHECK(s.editor.workspaces().active() == AnimationWorkspace::kId);
    s.press("###shell", {"##MenuBar", "About"});
    CHECK(Session::popup("About Model Editor"));
}

void models_and_layout(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path cow = fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs/SB_Cow.sbe";
    CHECK(s.editor.look_at(cow));
    s.frames(3);
    Viewer& v = s.editor.viewer();
    CHECK(v.file() && v.file()->object_id() == "stonebreak:cow" && v.show_state("Walking"));
    s.frames(5);
    const float before = v.camera().distance();
    v.frame_model();
    s.frames(60);
    CHECK(v.camera().distance() < before && v.camera().distance() > 1);
    CHECK(!s.editor.open_path(fs::path(MASON_EDITOR_FIXTURES) / "plugins/hello/hello.lua") && s.editor.status().contains("no plugin"));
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
    CHECK(bar && bar->Tabs.Size == 4);  // Scene, UI, Viewer, Second
    if (bar && bar->Tabs.Size == 4) {
        const ImGuiTabItem& tab = bar->Tabs[3];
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
        s.press("##Popup", {"Open in New Window"});
        const ImGuiWindow* own = ImGui::FindWindowByName("Open Mason Toolset - Second###own-second");
        CHECK(own && own->Active && s.editor.workspaces().active() == Viewer::kId);
        CHECK(ImGui::FindWindowByName("Second") && ImGui::FindWindowByName("Second")->DockNode);

        // Without a desktop the windows lie over the strip.
        const auto aside = [&] {
            for (ImGuiWindow* o : GImGui->Windows) {
                if (!std::string_view(o->Name).starts_with("Open Mason Toolset - ")) continue;
                ImGui::SetWindowPos(o, {300, 300});
                ImGui::SetWindowSize(o, {500, 300});
            }
            s.frames(2);
        };
        aside();
        bar = ImGui::TabBarFindByID(Session::id("##main", {"##workspaces"}));
        // Its button at the right end of the strip: the menu docks it again, and it is in front then.
        const ImGuiTabItem* out = nullptr;
        for (const ImGuiTabItem& t : bar->Tabs) {
            if (t.Flags & ImGuiTabItemFlags_Trailing) out = &t;
        }
        CHECK(out);
        if (out) s.click({bar->BarRect.Min.x + out->Offset + 10, bar->BarRect.GetCenter().y}, 1);
        s.press("##Popup", {"Dock Back into Main Window"});
        CHECK(s.editor.workspaces().active() == "second");

        // Dragged off the strip, a tab gets a window too. The last one stays.
        const auto strip = [] { return ImGui::TabBarFindByID(Session::id("##main", {"##workspaces"})); };  // it moves when there are more
        const auto tear = [&](int which) {
            const ImGuiTabBar* const tabs = strip();
            const ImVec2 at{tabs->BarRect.Min.x + tabs->Tabs[which].Offset + 10, tabs->BarRect.GetCenter().y};
            s.click(at);  // chosen first: its panels take the focus when they appear, and with it the drag
            s.button(0, true);
            for (int i = 1; i <= 3; ++i) s.move({at.x, at.y + static_cast<float>(i) * 15});
            s.button(0, false);
            s.frames(3);
            aside();
        };
        tear(3);
        CHECK(ImGui::FindWindowByName("Open Mason Toolset - Second###own-second")->Active && s.editor.workspaces().active() != "second");
        const auto attached = [&] { return std::ranges::count_if(strip()->Tabs, [](const ImGuiTabItem& t) { return !(t.Flags & ImGuiTabItemFlags_Trailing); }); };
        while (attached() > 1) {
            const auto then = attached();
            tear(0);
            CHECK(attached() == then - 1);
            if (attached() == then) break;
        }
        tear(0);
        CHECK(attached() == 1);
    }
}

// A small editing workspace on everything the shell has for one: several documents, a model in a 3D view with a gizmo, undo.
struct Spot final : Document {
    Transform at;
    explicit Spot(const fs::path& file) : Document("") {
        const auto json = parse_json(read(file));
        if (!json || !json->array() || json->array()->size() != 3) throw std::runtime_error("no spot");
        for (std::size_t i = 0; i < 3; ++i) at.position[i] = static_cast<float>(json->array()->at(i).as_number(0));
    }
    std::string_view type() const override { return "spot"; }
    std::string bytes() const override { return write_json(Array{at.position[0], at.position[1], at.position[2]}); }
    void moved_from(const Transform& before) {
        static_cast<StepHistory&>(history()).push({"Move", [this, before] { at = before; }, [this, now = at] { at = now; }, {}});
    }
};

class Placer final : public Workspace {
public:
    explicit Placer(Editor& editor) : editor_(editor) { camera.set(6, 20, 30, 50); }
    bool open_file(const fs::path& file, std::string* error) override {
        if (Document* d = set.find(file)) return set.activate(d), true;
        try {
            set.add(std::make_shared<Spot>(file));
            return true;
        } catch (const std::exception& e) {
            *error = e.what();
            return false;
        }
    }
    DocumentSet* documents() override { return &set; }
    void build_layout(ImGuiID dock, ImVec2) override { ImGui::DockBuilderDockWindow("Place###placer.view", dock); }
    std::vector<std::string> panels() const override { return {"Place###placer.view"}; }
    void draw_toolbar() override { draw_document_tabs(set, editor_.saving()); }
    void draw_panels(float, bool shown) override {
        if (!shown) return;
        ImGui::Begin("Place###placer.view");
        Spot* spot = static_cast<Spot*>(set.active());
        if (spot) {
            const ViewportPanel::Hold hold{gizmo, [spot] { return spot->at; }, [spot](const Transform& t) { spot->at = t; },
                                           [spot](const Transform& before) { spot->moved_from(before); }};
            gizmo.place(spot->at.position, 1);
            last = panel.draw(camera, [&](int w, int h) {
                gizmo.place(spot->at.position, 1);
                draw_gizmo(gizmo, panel.viewport().shapes());
                panel.viewport().render(w, h, camera, {}, {});
            }, &hold);
        }
        ImGui::End();
    }
    Vec3 where() const { return static_cast<const Spot*>(set.active())->at.position; }
    // Where a point of the world is on screen.
    ImVec2 on_screen(const Vec3& p) const {
        const Mat4 v = camera.view(), m = camera.projection(last.size.x / last.size.y);
        Vec3 e{};
        for (std::size_t r = 0; r < 3; ++r) e[r] = v[r] * p[0] + v[r + 4] * p[1] + v[r + 8] * p[2] + v[r + 12];
        return {last.at.x + last.size.x * (m[0] * e[0] / -e[2] + 1) / 2, last.at.y + last.size.y * (1 - m[5] * e[1] / -e[2]) / 2};
    }

    DocumentSet set;
    Camera camera;
    Gizmo gizmo;
    ViewportPanel panel;
    ViewportPanel::Result last;

private:
    Editor& editor_;
};

std::shared_ptr<Placer> add_placer(Session& s) {
    s.editor.contributions().file_types.add("test", {"spot", "Spot", ".spot"});
    const auto placer = std::make_shared<Placer>(s.editor);
    s.editor.workspaces().registry().add("test", {"placer", "Placer", true, 1, placer, "", "PLACER"});
    s.editor.workspaces().openers().add("test", {"spot", "placer"});
    return placer;
}

void documents(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const auto placer = add_placer(s);
    Placer& p = *placer;
    const fs::path root = paths.projects() / "Spots", a = root / "a.spot", b = root / "b.spot";
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(root / "Spots.omp", "Spots", &error));
    // What the Java editor had in front and in a window of its own, and this one does not have.
    fresh.file().set_session({"SCRIPTING", {"UI/a.omui"}, "UI/a.omui", {"SCRIPTING"}, {}});
    CHECK(fresh.save(false, &error) == SaveResult::saved);
    CHECK(write_file(a, "[0, 0, 0]") && write_file(b, "[1, 2, 3]") && write_file(root / "broken.spot", "{}"));
    CHECK(s.editor.open_project(root / "Spots.omp"));
    s.frames(3);

    // By type, to the workspace registered for it; a file that is open comes to the front.
    CHECK(s.editor.workspaces().active() == MeshWorkspace::kId);
    CHECK(s.editor.open_path(a) && s.editor.open_path(b) && p.set.all().size() == 2 && s.editor.workspaces().active() == "placer");
    s.frames(4);
    CHECK(s.editor.open_path(root / "x" / ".." / "a.spot") && p.set.all().size() == 2 && s.editor.document()->path() == a);
    s.frames(4);
    CHECK(s.editor.document()->path() == a);  // the tabs follow
    CHECK(!s.editor.open_path(root / "broken.spot") && s.editor.status().contains("no spot") && p.set.all().size() == 2);
    s.editor.contributions().file_types.add("test", {"mute", "Mute", ".mute"});
    CHECK(!s.editor.open_path(root / "t.mute") && s.editor.status().contains("nothing opens .mute"));
    check_docked(s, *s.editor.workspaces().registry().find("placer"));

    // Another workspace in front belongs to the project; the others it names stay.
    CHECK(s.editor.session().dirty());
    s.run("project.save");
    const SessionState now = *ProjectFile::parse(*read_file(root / "Spots.omp"))->session();
    CHECK(now.workspace == "PLACER" && now.detached == std::vector<std::string>{"SCRIPTING"} && now.documents.empty());  // that one is not there

    // The gizmo: a drag moves along its axis, is one step to undo, and Escape takes it back.
    const auto drag = [&](bool escape) {
        s.move(p.on_screen({1.2f, 0, 0}));
        s.frames(1);
        CHECK(p.gizmo.hovered() == Gizmo::Handle::x);
        s.button(0, true);
        CHECK(p.gizmo.dragging());
        for (const float x : {1.5f, 2.f, 2.5f}) s.move(p.on_screen({x, 0, 0}));
        CHECK(p.where()[0] > 0.3f && p.where()[1] == 0 && p.where()[2] == 0);
        if (escape) s.key(ImGuiKey_Escape);
        s.button(0, false);
        s.frames(1);
        CHECK(!p.gizmo.dragging());
    };
    const Vec3 zero{};
    drag(true);
    CHECK(p.where() == zero && !p.set.active()->unsaved());
    const float yaw = p.camera.yaw();
    drag(false);
    const Vec3 moved = p.where();
    CHECK(moved[0] > 0.3f && p.set.active()->history().undo_label() == "Move" && p.camera.yaw() == yaw);
    s.key(ImGuiKey_Z, true);
    CHECK(p.where() == zero && !p.set.active()->unsaved());
    s.key(ImGuiKey_Y, true);
    CHECK(p.where() == moved && p.set.active()->unsaved());
    // Beside it the mouse turns the camera.
    s.move({p.last.at.x + 20, p.last.at.y + 20});
    s.button(0, true);
    s.move({p.last.at.x + 90, p.last.at.y + 20});
    s.button(0, false);
    CHECK(p.camera.yaw() != yaw && p.where() == moved);

    // Save goes to the document in front, not to the project, and not over somebody else's work.
    s.editor.workspaces().open("placer");
    s.key(ImGuiKey_S, true);
    CHECK(!p.set.active()->unsaved() && read_file(a) == p.set.active()->bytes());
    s.key(ImGuiKey_Z, true);
    CHECK(p.set.active()->unsaved() && write_file(a, "[7, 7, 7]"));
    s.key(ImGuiKey_S, true);
    CHECK(Session::popup("Not Saved") && read_file(a) == "[7, 7, 7]");
    s.answer("Not Saved", "Cancel");
    CHECK(p.set.active()->unsaved() && read_file(a) == "[7, 7, 7]");
    s.key(ImGuiKey_S, true);
    s.answer("Not Saved", "Save As...");
    CHECK(Session::popup("Save a As###file-dialog"));
    s.key(ImGuiKey_A, true);
    s.type("c");
    s.key(ImGuiKey_Enter);
    CHECK(!Session::popup("Save a As###file-dialog") && p.set.active()->path() == root / "c.spot" && !p.set.active()->unsaved());
    CHECK(read_file(a) == "[7, 7, 7]" && fs::exists(root / "c.spot"));

    // Save As onto a file that is there: Enter is not enough.
    s.run("file.save_as");
    s.key(ImGuiKey_A, true);
    s.type("b");
    s.key(ImGuiKey_Enter);
    CHECK(Session::popup("Save c As###file-dialog") && read_file(b) == "[1, 2, 3]");
    s.key(ImGuiKey_Escape);
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("Save c As###file-dialog"));

    // Every way out asks about every document that is unsaved.
    const auto change = [&](const fs::path& file) {
        CHECK(s.editor.open_path(file));
        Spot& spot = static_cast<Spot&>(*p.set.active());
        const Transform before = spot.at;
        spot.at.position[1] += 1;
        spot.moved_from(before);
        s.frames(3);
    };
    change(root / "c.spot");
    change(b);
    s.editor.ask_to_quit();
    s.frames(3);
    CHECK(Session::popup("Unsaved Changes"));
    s.answer("Unsaved Changes", "Cancel");
    CHECK(!s.editor.wants_to_quit() && p.set.unsaved().size() == 2);
    s.editor.workspaces().ask_to_close("placer");
    s.frames(3);
    s.answer("Unsaved Changes", "Cancel");
    CHECK(s.editor.workspaces().is_open("placer") && p.set.all().size() == 2);
    // A tab: only its own document.
    s.editor.saving().before_closing({p.set.all()[1]}, [&] { p.set.close(p.set.all()[1].get()); });
    s.frames(3);
    s.answer("Unsaved Spot", "Don't Save");
    CHECK(p.set.all().size() == 1 && read_file(b) == "[1, 2, 3]");
    // The project: Save, also what changed on disk, and only then does it close.
    change(b);
    CHECK(write_file(b, "[9]"));
    s.run("project.close");
    s.answer("Return to Home Screen", "Save");
    CHECK(Session::popup("Not Saved") && s.editor.session().is_open());
    s.answer("Not Saved", "Overwrite");
    CHECK(s.editor.in_hub() && !s.editor.session().is_open() && p.set.all().empty());
    CHECK((*parse_json(*read_file(b))).array()->at(1).as_number(0) == 3);
}

void browser(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const auto placer = add_placer(s);
    const fs::path root = paths.projects() / "Browse";
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(root / "Browse.omp", "Browse", &error) && write_file(root / "deep/one.spot", "[1, 1, 1]"));
    ProjectTemplate shapes;
    shapes.models = {{"Block", "cube", ""}, {"Roof", "pyramid", ""}};
    shapes.open = "Block";
    CHECK(!scaffold(shapes, root, s.editor.targets(), s.editor.known()).empty() && write_file(root / "broken.omo", "x"));
    CHECK(s.editor.open_project(root / "Browse.omp"));
    s.frames(4);
    ProjectBrowser& b = s.editor.browser();
    CHECK(b.project().size() == 4);

    // Pictures come by themselves; a file that cannot be read has none.
    const auto asset = [&](const char* name) {
        for (const Asset& a : b.project()) {
            if (a.name == name) return a;
        }
        throw std::logic_error(name);
    };
    for (int i = 0; i < 400 && !(b.thumbnails().of(asset("Roof")) && b.thumbnails().of(asset("Block")) && b.thumbnails().of(asset("broken"))); ++i) {
        s.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const Thumbnails::Picture* roof = b.thumbnails().of(asset("Roof"));
    CHECK(roof && b.thumbnails().of(asset("Block")) && !b.thumbnails().of(asset("broken"))->textures[0]);

    // A click opens it, in every view.
    const std::string roof_id = to_utf8(root / "Roof.omo"), one = to_utf8(root / "deep/one.spot");
    for (const auto view : {ProjectBrowser::View::grid, ProjectBrowser::View::compact}) {
        s.editor.workspaces().open(Viewer::kId);
        b.set_view(view);
        s.frames(3);
        s.press("##project", {roof_id.c_str(), view == ProjectBrowser::View::grid ? "##file" : "###file"});
        CHECK(s.editor.workspaces().active() == MeshWorkspace::kId && s.editor.models().active()->title() == "Roof");
    }
    b.set_view(ProjectBrowser::View::list);
    s.frames(3);
    // The list shows few rows there, so it is looked for.
    constexpr const char* kPanel = "Project Browser###model.browser";
    s.press(kPanel, {"##search"});
    s.type("ONE");
    s.key(ImGuiKey_Enter);
    s.press("##project", {"##list", one.c_str(), "###file"});
    CHECK(s.editor.workspaces().active() == "placer" && placer->set.all().size() == 1);
    CHECK(s.editor.preferences().text("ui.shell.browser.view") == "1");

    s.editor.workspaces().open(MeshWorkspace::kId);
    s.frames(3);
    s.press(kPanel, {"Clear"});

    // Reading the folder again by its button, in every view, with what is new in it.
    CHECK(write_file(root / "late.spot", "[2, 2, 2]"));
    for (const auto view : {ProjectBrowser::View::grid, ProjectBrowser::View::list, ProjectBrowser::View::compact}) {
        b.set_view(view);
        s.frames(2);
        s.press(kPanel, {"Refresh"});
        CHECK(b.project().size() == 5);
    }
    std::error_code gone;
    CHECK(fs::remove(root / "late.spot", gone));
    s.press(kPanel, {"Refresh"});
    CHECK(b.project().size() == 4);

    // Deleting a file that is open leaves its document, which then is the only copy.
    s.editor.workspaces().open(Viewer::kId);
    b.set_view(ProjectBrowser::View::grid);
    s.frames(3);
    const ImGuiWindow* files = Session::window("##project");
    CHECK(files);
    if (files) {
        // "one" is the third of Block, broken, one, Roof.
        const float tile = 108;
        s.click({files->Pos.x + 40, files->Pos.y + 40}, 1);
        s.press("##Popup", {"Refresh Thumbnail"});
        s.click({files->Pos.x + tile * 2 + 40, files->Pos.y + 40}, 1);
        s.press("##Popup", {"Delete..."});
        CHECK(Session::popup("Delete Asset") && fs::exists(root / "deep/one.spot"));
        s.press("Delete Asset", {"Delete"});
        CHECK(!fs::exists(root / "deep/one.spot") && b.project().size() == 3);
        CHECK(placer->set.active()->unsaved() && placer->set.active()->path().empty() && placer->set.active()->title() == "one");

        // Dragged onto the view.
        s.move({files->Pos.x + 40, files->Pos.y + 40});
        s.button(0, true);
        for (int i = 1; i <= 4; ++i) s.move({files->Pos.x + 40, files->Pos.y - static_cast<float>(i) * 40});
        CHECK(ImGui::GetDragDropPayload());
        s.button(0, false);
        s.frames(3);
        CHECK(s.editor.workspaces().active() == MeshWorkspace::kId && s.editor.models().active()->title() == "Block");
    }
}

// Of a cube seen from its corner: the faces in front, their edges and corners, nothing behind them.
void picking(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    ProjectTemplate shapes;
    shapes.models = {{"Block", "cube", ""}};
    shapes.open = "Block";
    const fs::path cube = scaffold(shapes, paths.projects() / "Pick", s.editor.targets(), s.editor.known());
    Viewer& v = s.editor.viewer();
    CHECK(s.editor.open_path(cube));  // out of the hub, into the Model workspace
    s.editor.workspaces().open(Viewer::kId);
    CHECK(v.open_file(cube, nullptr));
    s.frames(3);
    v.camera().set(4, 35.264389f, 45, 45);  // along the diagonal

    const ModelAsset asset = v.file()->model({}, {});
    const PickTable numbers = pick_table(asset);
    const GpuModel gpu(asset);
    const GpuPickTable table(numbers);
    Viewport view;
    const Vec3 half{asset.high[0], asset.high[1], asset.high[2]};
    const auto pixel = [&](const Vec3& p) {
        const Mat4 m = v.camera().view(), q = v.camera().projection(1);
        Vec3 e{};
        for (std::size_t r = 0; r < 3; ++r) e[r] = m[r] * p[0] + m[r + 4] * p[1] + m[r + 8] * p[2] + m[r + 12];
        return ImVec2{200 * (q[0] * e[0] / -e[2] + 1), 200 * (1 - q[5] * e[1] / -e[2])};
    };
    const auto ask = [&](const Vec3& at) {
        const ImVec2 p = pixel(at);
        return PickQuery{p.x, p.y, kPickFaces | kPickEdges | kPickVertices, 6, 7};
    };
    // So many pixels beside the edge between two corners, on its middle.
    const auto beside = [&](const Vec3& a, const Vec3& b, float away) {
        const ImVec2 p = pixel(a), q = pixel(b);
        const float x = q.x - p.x, y = q.y - p.y, length = std::hypot(x, y);
        return PickQuery{(p.x + q.x) / 2 - y / length * away, (p.y + q.y) / 2 + x / length * away, kPickEdges, 6, 7};
    };
    Scene block{&asset, &gpu, nullptr, nullptr, 0, identity(), &table};
    view.render(400, 400, v.camera(), {&block, 1}, {});
    const Picked top = view.pick(ask({0, half[1], 0}));
    CHECK(top.face && top.point && std::abs((*top.point)[1] - half[1]) < 0.01f && std::abs((*top.point)[0]) < 0.02f && !top.edge && !top.vertex);
    const Picked corner = view.pick(ask(half));
    CHECK(corner.vertex && corner.edge && corner.face);
    // The vertex is that corner.
    if (corner.vertex) {
        for (std::size_t i = 0; i < numbers.vertices.size(); ++i) {
            if (numbers.vertices[i] != corner.vertex.id) continue;
            for (std::size_t c = 0; c < 3; ++c) CHECK(std::abs(asset.positions[i * 3 + c] - half[c]) < 1e-5f);
        }
    }
    const Vec3 back{half[0], half[1], -half[2]};
    for (const float away : {-9.f, -4.f, 0.f, 4.f, 9.f}) CHECK(static_cast<bool>(view.pick(beside(half, back, away)).edge) == (std::abs(away) < 6));
    CHECK(glGetError() == GL_NO_ERROR);
    const Picked hidden = view.pick(ask({-half[0], -half[1], -half[2]}));  // the far corner lies behind the near one
    CHECK(hidden.vertex == corner.vertex);
    CHECK(!view.pick({3, 3}).face && !view.pick({-50, 9000}).face);

    // Two models: the one in front, wherever it was moved.
    Scene both[] = {block, block};
    both[1].placed = matrix_of({{1.2f, 0, -1.2f}, {}, {1, 1, 1}});
    view.render(400, 400, v.camera(), both, {});
    CHECK(view.pick(ask({1.2f, half[1], -1.2f})).face.scene == 1 && view.pick(ask({0, half[1], 0})).face.scene == 0);
    const std::vector<bool> none{false};
    both[1].parts = &none;
    view.render(400, 400, v.camera(), both, {});
    CHECK(!view.pick(ask({1.2f, half[1], -1.2f})).face);
    view.outline(block, {true}, {{1, 1, 1, 1}, 1, 0, 0, 0});
    view.render(400, 400, v.camera(), both, {});
    CHECK(glGetError() == GL_NO_ERROR);

    // Hovering answers the same, a little later.
    std::optional<Picked> seen;
    for (int i = 0; i < 200 && !(seen && seen->vertex); ++i) {
        seen = view.hover(ask(half));
        glFlush();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(seen && seen->vertex == corner.vertex && seen->face == corner.face);
    CHECK(glGetError() == GL_NO_ERROR);

    // In the viewer a click chooses a part, and one beside the model none.
    const ImGuiWindow* panel = Session::window("Model###viewer.view");
    CHECK(panel && v.selected_part() == -1);
    if (panel) {
        s.click(panel->InnerRect.GetCenter());
        CHECK(v.selected_part() == 0);
        s.click({panel->InnerRect.Min.x + 5, panel->InnerRect.Min.y + 5});
        CHECK(v.selected_part() == -1);
    }
}

void first_person_camera(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path root = paths.projects() / "FirstPerson";
    ProjectSession fresh;
    std::string error;
    CHECK(fresh.save_as(root / "FirstPerson.omp", "FirstPerson", &error));
    ProjectTemplate shapes;
    shapes.models = {{"Block", "cube", ""}};
    shapes.open = "Block";
    const fs::path cube = scaffold(shapes, root, s.editor.targets(), s.editor.known());
    CHECK(s.editor.open_project(root / "FirstPerson.omp"));
    Viewer& v = s.editor.viewer();
    s.editor.workspaces().open(Viewer::kId);
    CHECK(v.open_file(cube, nullptr));
    s.frames(3);

    s.run("viewer.walk");
    CHECK(v.camera().mode() == Camera::Mode::walk && s.editor.session().dirty());

    const ImGuiWindow* panel = Session::window("Model###viewer.view");
    CHECK(panel);
    if (panel) s.move(panel->InnerRect.GetCenter());
    s.frames(2);
    const Vec3 before_w = v.camera().position();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_W, true);
    s.frames(6, 0.016f);
    CHECK(v.camera().position()[2] < before_w[2] - 0.01f);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_W, false);
    s.frames(2);

    Command* play = s.editor.contributions().commands.find("viewer.play");
    CHECK(play && play->run);
    int plays = 0;
    if (play) {
        const auto original = play->run;
        play->run = [&plays, original] {
            ++plays;
            original();
        };
    }
    const float before_space = v.camera().position()[1];
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Space, true);
    s.frames(4, 0.016f);
    CHECK(v.camera().position()[1] > before_space + 0.01f && plays == 0);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Space, false);
    s.frames(2);

    s.run("project.save");
    const auto saved = ProjectFile::parse(*read_file(root / "FirstPerson.omp"));
    CHECK(saved && saved->camera().mode == "FIRST_PERSON");
    s.run("project.close");
    CHECK(s.editor.in_hub());
    CHECK(s.editor.open_project(root / "FirstPerson.omp"));
    s.frames(3);
    CHECK(v.camera().mode() == Camera::Mode::walk);
}

// A character from a model to a saved file, by hand: the buttons, the picture of the body, the view and the keys.
void characters(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path root = paths.projects() / "Heroes";
    std::string error;
    ProjectSession fresh;
    CHECK(fresh.save_as(root / "Heroes.omp", "Heroes", &error));
    const auto player = open_archive(fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs/SB_Player.sbe", &error);
    CHECK(player && write_file(root / "Player.omo", *player->read("model.omo")));
    CHECK(s.editor.open_project(root / "Heroes.omp"));
    s.frames(3);

    // The menu asks for a model, and makes a character of it.
    CharacterWorkspace& w = s.editor.characters();
    s.run("character.new");
    CHECK(Session::popup("New Character from Model###file-dialog"));
    s.key(ImGuiKey_Escape);
    CHECK(!w.create(root / "none.omo", &error) && !w.active());
    s.editor.workspaces().open(CharacterWorkspace::kId);
    s.frames(3);  // without a character it draws too: why there is none, and a button for one
    const char *mapping = "Characterization###character.mapping", *hierarchy = "Character Hierarchy###character.hierarchy", *view = "Character Viewport###character.view",
               *pose = "Reference Pose###character.pose", *chains = "Chains and Goals###character.chains", *sockets = "Character Sockets###character.sockets",
               *metrics = "Character Metrics###character.metrics", *checks = "Character Validation###character.checks";
    const auto without = [&](const char* label) {
        const ImGuiWindow* p = Session::window(mapping);
        CHECK(p);
        if (p) ImGui::ActivateItemByID(ImHashStr(label, 0, p->ID));
        s.frames(3);
    };
    without("ok##err");
    without("New from Model...##empty");
    CHECK(Session::popup("New Character from Model###file-dialog"));
    s.key(ImGuiKey_Escape);
    CHECK(w.create(root / "Player.omo", &error) && w.create(root / "Player.omo", &error) && w.documents()->all().size() == 2);
    s.frames(4);
    OpenCharacter& c = *w.active();
    check_docked(s, *s.editor.workspaces().registry().find(CharacterWorkspace::kId));
    const auto selected = [](const char* panel) {
        const ImGuiWindow* p = ImGui::FindWindowByName(panel);
        return p && p->DockNode && p->DockNode->VisibleWindow == p;
    };
    CHECK(selected(pose));

    const auto in = [&](const char* panel, std::initializer_list<const char*> labels) {
        ImGui::SetWindowFocus(panel);
        s.frames(3);
        const ImGuiWindow* p = Session::window(panel);
        CHECK(p);
        if (!p) return;
        const void* const own = &c;
        ImGuiID at = ImHashData(&own, sizeof own, p->ID);
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        ImGui::ActivateItemByID(at);
        s.frames(3);
    };
    in(mapping, {"Auto-Map"});
    CHECK(c.state()->roles.size() == 33 && c.unsaved() && c.history().undo_label() == "auto-map" && c.note == "Auto-map: 33 role(s), facing -z" && c.error.empty());
    CHECK(!w.documents()->all()[0]->unsaved());  // the other one of the same model
    s.key(ImGuiKey_Z, true);
    CHECK(c.state()->roles.empty() && !c.unsaved());
    s.key(ImGuiKey_Y, true);
    CHECK(c.state()->roles.size() == 33);
    // The row above the panels does the same.
    s.press("##main", {"Undo"});
    CHECK(c.state()->roles.empty() && !c.unsaved());
    s.press("##main", {"Redo"});
    CHECK(c.state()->roles.size() == 33);
    for (const auto& [button, asks] : {std::pair{"New from Model...", "New Character from Model###file-dialog"}, std::pair{"Open...", "Open Character###file-dialog"},
                                       std::pair{"Save", "Save Player As###file-dialog"}, std::pair{"Save As...", "Save Player As###file-dialog"}}) {
        s.press("##main", {button});
        CHECK(Session::popup(asks));
        s.key(ImGuiKey_Escape);
    }
    s.press("##main", {"Reset Layout"});
    s.frames(3);
    check_docked(s, *s.editor.workspaces().registry().find(CharacterWorkspace::kId));
    CHECK(selected(pose));

    // A joint in the view: its point shows, a click chooses it and its role.
    const auto point = [&](const std::string& id) {
        return w.on_screen(std::to_array(cc_overlay_joints(c.state()->overlay.get())[c.joint_index(id)].point));
    };
    const std::string head = *c.state()->joint_of("head"), hand = *c.state()->joint_of("hand_l"), foot = *c.state()->joint_of("foot_l");
    s.click(point(foot));
    CHECK(c.joint == c.joint_index(foot) && c.role >= 0 && c.state()->profile->roles[static_cast<std::size_t>(c.role)].name == "foot_l");
    // The role is taken from it and given to another, then to itself again.
    in(mapping, {"Clear##role"});
    CHECK(!c.state()->joint_of("foot_l") && c.state()->count(CC_SEVERITY_ERROR) > 0);
    in(mapping, {"###lock"});
    CHECK(!c.state()->locked && !c.error.empty());
    ImGui::ActivateItemByID(ImHashStr("ok##err", 0, Session::window(mapping)->ID));
    s.frames(3);
    CHECK(c.error.empty());
    in(mapping, {"###assign"});
    CHECK(c.assigning);
    s.click(point(foot));
    CHECK(!c.assigning && c.state()->joint_of("foot_l") && *c.state()->joint_of("foot_l") == foot && c.state()->count(CC_SEVERITY_ERROR) == 0);

    // The picture of the body: a role there chooses its joint.
    const ImGuiWindow* body = Session::window(mapping);
    CHECK(body);
    if (body) {
        const ImGuiID item = ImHashStr("##diagram", 0, [&] {
            const void* const own = &c;
            return ImHashData(&own, sizeof own, body->ID);
        }());
        bool found = false;
        // Steps that no role fits between: the mouse finds the smallest one from 7.4 away. Each is a frame.
        for (float y = body->InnerRect.Max.y - 3; y > body->InnerRect.Min.y && !found; y -= 8) {
            for (float x = body->InnerRect.Min.x + 4; x < body->InnerRect.Max.x && !found; x += 12) {
                s.move({x, y});
                const ImGuiWindow* tip = ImGui::FindWindowByName("##Tooltip_00");
                if (GImGui->HoveredId != item || !tip || !tip->Active) continue;
                c.role = -1;
                s.click({x, y});
                found = c.role >= 0;
            }
        }
        CHECK(found && c.assigning);
        c.assigning = false;
    }

    // Pose, sockets, chains, metrics, each by its panel.
    in(pose, {"Fit T-pose"});
    CHECK(c.state()->pose.size() > 10);
    s.click(point(head));
    CHECK(c.joint == c.joint_index(head));
    const std::size_t standard = c.state()->sockets.size();
    ImGui::SetWindowFocus(sockets);
    s.frames(3);
    in(sockets, {"grip_l"});
    in(sockets, {"Mirror L>R##sockets"});
    CHECK(c.state()->sockets.size() == standard + 2);
    c.joint = c.joint_index(hand);
    in(sockets, {"##newSocket"});
    s.type("strap");
    s.key(ImGuiKey_Enter);
    in(sockets, {"Add on joint##socket"});
    CHECK(c.state()->sockets.size() == standard + 3 && c.state()->sockets.back().name == "strap" && c.state()->sockets.back().joint == hand);
    // It is drawn where a click finds it.
    const auto o = c.state();
    const cc_overlay_socket& grip = cc_overlay_sockets(o->overlay.get())[0];
    s.click(w.on_screen({grip.matrix[12], grip.matrix[13], grip.matrix[14]}));
    CHECK(c.socket == grip.index || c.joint >= 0);
    c.joint = c.joint_index(head);
    in(chains, {"##newGoal"});
    s.type("look");
    s.key(ImGuiKey_Enter);
    in(chains, {"Add on joint##goal"});
    CHECK(c.state()->goals.back().name == "look" && c.state()->goals.back().joint == head);
    in(metrics, {"Compute"});
    CHECK(c.state()->metrics.height > 1.6f && c.state()->metrics.height < 2.2f && c.state()->metrics.overridden == 0);
    in(metrics, {"##ovHeight"});
    CHECK(c.state()->metrics.overridden == CC_METRIC_HEIGHT);

    // Dragging a value is one step.
    ImGui::SetWindowFocus(pose);
    s.frames(3);
    const std::string now = c.history().undo_label();
    const auto turned = [&] {
        const auto state = c.state();
        for (const auto& t : state->pose) {
            if (t.joint == head) return t.rotation[0];
        }
        return 0.f;
    };
    const float at_first = turned();
    const ImGuiWindow* p = Session::window(pose);
    CHECK(p);
    if (p) {
        // Below the buttons and the title: found by what it does.
        for (float y = p->InnerRect.Min.y + 5; y < p->InnerRect.Max.y && turned() == at_first; y += 8) {
            const ImVec2 at{p->InnerRect.Min.x + 30, y};
            s.move(at);
            if (GImGui->HoveredId == 0 || c.joint != c.joint_index(head)) continue;
            const void* const own = &c;
            ImGuiID field = ImHashData(&own, sizeof own, p->ID);
            const int zero = 0;
            field = ImHashData(&zero, sizeof zero, ImHashStr("Rotation##pose", 0, field));
            if (GImGui->HoveredId != field) continue;
            s.button(0, true);
            for (int i = 1; i <= 5; ++i) s.move({at.x + static_cast<float>(i) * 12, at.y});
            s.button(0, false);
        }
        CHECK(turned() != at_first && c.history().undo_label().starts_with("rotate"));
        s.key(ImGuiKey_Z, true);
        CHECK(turned() == at_first && c.history().undo_label() == now);
    }

    // The other buttons, each once. What needs a joint cannot be pressed without one.
    in(pose, {"Reset joint"});
    CHECK(turned() == 0 && c.history().undo_label().starts_with("reset"));
    in(pose, {"Fit A-pose"});
    CHECK(c.note.starts_with("Fit A: ") && c.state()->pose.size() > 10);
    in(pose, {"Clear"});
    CHECK(c.state()->pose.empty() && c.history().undo_label() == "clear reference pose");
    in(chains, {"##newChain"});
    s.type("nod");
    s.key(ImGuiKey_Enter);
    c.joint = -1;
    s.frames(3);
    const std::size_t chain_count = c.state()->chains.size();
    in(chains, {"Add on joint##chain"});
    CHECK(c.state()->chains.size() == chain_count);
    c.joint = c.joint_index(head);
    in(chains, {"Add on joint##chain"});
    CHECK(c.state()->chains.size() == chain_count + 1 && c.state()->chains.back().name == "nod" && c.state()->chains.back().start == head);
    c.chain = static_cast<int>(chain_count);
    c.joint = c.joint_index(hand);
    in(chains, {"Start <- joint"});
    in(chains, {"End <- joint"});
    CHECK(c.state()->chains.back().start == hand && c.state()->chains.back().end == hand);
    in(chains, {"Remove##chain"});
    CHECK(c.state()->chains.size() == chain_count && c.chain == -1);
    c.goal = static_cast<int>(c.state()->goals.size()) - 1;
    in(chains, {"Joint <- selected##goal"});
    CHECK(c.state()->goals.back().joint == hand);
    in(chains, {"Remove##goal"});
    CHECK((c.state()->goals.empty() || c.state()->goals.back().name != "look") && c.goal == -1);
    c.socket = static_cast<int>(c.state()->sockets.size()) - 1;
    c.joint = c.joint_index(head);
    in(sockets, {"Joint <- selected##socket"});
    CHECK(c.state()->sockets.back().joint == head);
    in(sockets, {"Remove##socket"});
    CHECK(c.state()->sockets.size() == standard + 2 && c.socket == -1);
    in(sockets, {"Mirror R>L##sockets"});
    in(mapping, {"Mirror L>R"});
    CHECK(c.note.starts_with("Mirror: "));
    in(mapping, {"Mirror R>L"});
    CHECK(c.note.starts_with("Mirror: "));
    ImGui::ActivateItemByID(ImHashStr("ok##note", 0, Session::window(mapping)->ID));
    s.frames(3);
    CHECK(c.note.empty());
    s.click(point(foot));
    c.joint = -1;
    in(mapping, {"Select joint##role"});
    CHECK(c.joint == c.joint_index(foot));
    in(hierarchy, {"Bones only"});
    in(hierarchy, {"Bones only"});
    in(checks, {});

    // What shows is chosen under the picture, and twice in the metrics.
    const auto shown = [&] {
        s.frames(2);
        return ImGui::FindWindowByName(view)->DrawList->VtxBuffer.Size;
    };
    for (const char* toggle : {"Mesh", "Bones", "Chains", "Sockets", "Capsule", "Lines", "X-ray", "Floor"}) {
        const int with = shown();
        in(view, {toggle});
        CHECK(shown() < with);  // without its mark
        in(view, {toggle});
        CHECK(shown() == with);
    }
    const int with = shown();
    in(metrics, {"Capsule"});
    in(metrics, {"Eye / hip lines"});
    CHECK(shown() < with);
    in(metrics, {"Capsule"});
    in(metrics, {"Eye / hip lines"});

    // The mouse in the picture: the left button turns, the right one pans, the wheel moves closer when it is turned up.
    const ImVec2 middle = ImGui::FindWindowByName(view)->Rect().GetCenter();
    const float yaw = c.camera.yaw(), away = c.camera.distance();
    const Vec3 target = c.camera.target();
    s.move(middle);
    s.button(0, true);
    for (int i = 1; i <= 5; ++i) s.move({middle.x + static_cast<float>(i) * 10, middle.y});
    s.button(0, false);
    CHECK(c.camera.yaw() < yaw - 10 && c.camera.target() == target);
    s.move(middle);
    s.button(1, true);
    for (int i = 1; i <= 5; ++i) s.move({middle.x, middle.y + static_cast<float>(i) * 10});
    s.button(1, false);
    CHECK(c.camera.target()[1] > target[1]);
    ImGui::GetIO().AddMouseWheelEvent(0, 1);
    s.frames(3);
    CHECK(c.camera.distance() < away);
    s.key(ImGuiKey_F);
    CHECK(c.camera.target() == target && c.camera.distance() == away);

    // Locked, it refuses; saved, it opens again from the browser's list, and the project knows the workspace.
    in(mapping, {"###lock"});
    CHECK(c.state()->locked && c.error.empty());
    s.click(point(foot));
    in(mapping, {"Clear##role"});
    CHECK(c.state()->joint_of("foot_l") && c.error == "setRole: cc_char_role_set: the role mapping is locked (cc_char_unlock first)");
    s.key(ImGuiKey_S, true);
    CHECK(Session::popup("Save Player As###file-dialog"));
    s.key(ImGuiKey_Enter);
    CHECK(!c.unsaved() && c.path() == root / "Player.omchar" && fs::exists(root / "Player.omchar"));
    s.run("project.save");
    CHECK(ProjectFile::parse(*read_file(root / "Heroes.omp"))->session()->workspace == "CHARACTER");
    const auto& listed = s.editor.browser().project();
    CHECK(std::ranges::any_of(listed, [](const Asset& a) { return a.type == "omchar"; }));
    CHECK(s.editor.open_path(root / "Player.omchar") && w.documents()->all().size() == 2 && w.active() == &c);
    s.run("project.close");
    CHECK(w.documents()->all().empty() && s.editor.in_hub());
    CHECK(s.editor.open_path(root / "Player.omchar") && w.active() && w.active()->state()->locked);
    s.frames(3);
}

// The Animation Graph workspace, worked with the mouse: a graph from nothing, its machine, its blend space, played on the goblin.
void graphs(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const fs::path root = paths.projects() / "Moves";
    ProjectSession made;
    std::string error;
    CHECK(made.save_as(root / "Moves.omp", "Moves", &error) && s.editor.open_project(root / "Moves.omp"));
    GraphWorkspace& w = s.editor.graphs();
    s.editor.workspaces().open(GraphWorkspace::kId);
    s.frames(3);  // without a graph it draws too
    s.run("graph.new");
    CHECK(w.active() && w.active()->title() == "New graph");
    OpenGraph& g = *w.active();
    check_docked(s, *s.editor.workspaces().registry().find(GraphWorkspace::kId));
    const auto front = [](const char* panel) {
        const ImGuiWindow* p = ImGui::FindWindowByName(panel);
        return p && p->DockNode && p->DockNode->VisibleWindow == p;
    };
    const char *canvas = "Anim Graph###graph.canvas", *machine = "State Machine###graph.machine", *blend = "Blend Space###graph.blend",
               *parameters = "Graph Parameters###graph.parameters", *inspector = "Graph Inspector###graph.inspector", *debugger = "Graph Debugger###graph.debugger",
               *problems = "Graph Problems###graph.problems", *preview = "Graph Preview###graph.preview";
    CHECK(front(machine) && front(debugger));

    const auto id_in = [&](const char* panel, std::initializer_list<const char*> labels) {
        const ImGuiWindow* p = Session::window(panel);
        CHECK(p);
        const void* const own = &g;
        ImGuiID at = p ? ImHashData(&own, sizeof own, p->ID) : 0;
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        return at;
    };
    const auto in = [&](const char* panel, std::initializer_list<const char*> labels) {
        ImGui::SetWindowFocus(panel);
        s.frames(3);
        ImGui::ActivateItemByID(id_in(panel, labels));
        s.frames(3);
    };
    const auto menu = [&](const char* item) {
        CHECK(GImGui->OpenPopupStack.Size > 0);
        if (GImGui->OpenPopupStack.Size == 0) return;
        const ImGuiWindow* p = GImGui->OpenPopupStack.back().Window;
        ImGui::ActivateItemByID(p ? ImHashStr(item, 0, p->ID) : 0);
        s.frames(3);
        CHECK(GImGui->OpenPopupStack.Size == 0);
    };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        s.move(from);
        s.frames(1);
        s.button(0, true);
        for (int i = 1; i <= 4; ++i) s.move({from.x + (to.x - from.x) * static_cast<float>(i) / 4, from.y + (to.y - from.y) * static_cast<float>(i) / 4});
        s.button(0, false);
        s.frames(2);
    };
    const auto pin = [&](const char* node, bool output, int index) { return g.canvas.place_of_pin(node, output, index); };
    const auto steps = [&] {
        int n = 0;
        while (g.history().undo()) ++n;
        for (int i = 0; i < n; ++i) g.history().redo();
        return n;
    };

    // Parameters and slots by their panel.
    for (const char* slot : {"idle", "walk", "spare"}) {
        in(parameters, {"##newSlot"});
        s.type(slot);
        in(parameters, {"Add slot"});
    }
    in(parameters, {"Add slot"});  // without a name there is none
    for (const char* type : {"float", "int", "bool", "trigger", "vec2"}) {
        in(parameters, {"##newParam"});
        s.type(type == std::string_view("float") ? "speed" : (std::string("a_") + type).c_str());
        in(parameters, {(std::string(type) + "##add").c_str()});
    }
    CHECK(g.state()->member("parameters", "speed")["type"].as_string() == "float" && g.state()->file["slots"].array()->size() == 3);
    CHECK(g.state()->member("parameters", "a_vec2")["type"].as_string() == "vec2" && g.state()->file["parameters"].array()->size() == 5);
    // Their rows: a value, another name, away with it.
    in(parameters, {"pa_bool", "a_bool"});
    CHECK(g.preview.value("a_bool")[0] == 1);
    in(parameters, {"pa_trigger", "Fire a_trigger"});
    in(parameters, {"pa_int", "rename"});
    in(parameters, {"pa_int", "##rename"});
    s.key(ImGuiKey_A, true);
    s.type("kind");
    in(parameters, {"pa_int", "OK"});
    CHECK(g.state()->member("parameters", "kind")["type"].as_string() == "int" && g.history().undo_label() == "rename a_int");
    in(parameters, {"sspare", "rename"});
    in(parameters, {"sspare", "Cancel"});
    in(parameters, {"sspare", "x"});
    for (const char* row : {"pa_bool", "pa_trigger", "pa_vec2", "pkind"}) in(parameters, {row, "x"});
    CHECK(g.state()->file["slots"].array()->size() == 2 && g.state()->file["parameters"].array()->size() == 1);

    // Masks, and what is said of the graph itself while nothing is chosen.
    in(parameters, {"##newMask"});
    s.type("arms");
    in(parameters, {"Add mask"});
    in(parameters, {"marms", "##entries"});
    for (const char* kind : {"+ role", "+ joint", "+ morph"}) in(parameters, {"marms", "##entries", kind});
    const auto entries = [&] { return *g.state()->member("masks", "arms")["entries"].array(); };
    CHECK(entries().size() == 3 && entries()[0]["role"].as_string() == "spine" && entries()[2]["morph"].as_string() == "*" && g.history().undo_label() == "edit mask arms");
    const auto of_entry = [&](int entry, const char* label) {
        const ImGuiID row = ImHashData(&entry, sizeof entry, id_in(parameters, {"marms", "##entries"}));
        ImGui::ActivateItemByID(ImHashStr(label, 0, row));
        s.frames(3);
    };
    of_entry(0, "branch");
    CHECK(!entries()[0]["branch"].as_bool(true));
    of_entry(0, "##of");
    s.key(ImGuiKey_A, true);
    s.type("chest");
    s.key(ImGuiKey_Enter);
    CHECK(entries()[0]["role"].as_string() == "chest");
    of_entry(1, "x");
    CHECK(entries().size() == 2);
    in(parameters, {"marms", "rename"});
    in(parameters, {"marms", "##rename"});
    s.key(ImGuiKey_A, true);
    s.type("upper");
    in(parameters, {"marms", "OK"});
    CHECK(g.state()->file["masks"].array()->size() == 1 && !g.state()->member("masks", "upper").is_null());
    in(parameters, {"mupper", "x"});
    CHECK(!g.state()->file["masks"].array() || g.state()->file["masks"].array()->empty());
    in(inspector, {"Profile"});
    s.type("bird");
    s.key(ImGuiKey_Enter);
    CHECK(g.state()->file["profile"].as_string() == "bird");
    in(inspector, {"Profile"});
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Backspace);
    s.key(ImGuiKey_Enter);
    CHECK(g.state()->file["profile"].is_null());

    // Nodes by the canvas's menu, where it was asked for.
    const ImGuiWindow* const area = ImGui::FindWindowByName(canvas);
    const auto on_canvas = [&](float x, float y) { return ImVec2{area->InnerRect.Min.x + x * area->InnerRect.GetWidth(), area->InnerRect.Min.y + y * area->InnerRect.GetHeight()}; };
    s.click(on_canvas(0.05f, 0.1f), 1);
    menu("clip");
    CHECK(g.state()->nodes.size() == 1 && g.state()->root() == "clip1" && g.canvas.chosen_node() == "clip1");
    // The first node is brought into view, large. The wheel makes room for more.
    s.move(on_canvas(0.05f, 0.1f));
    ImGui::GetIO().AddMouseWheelEvent(0, -5);
    s.frames(2);
    drag(g.canvas.place_of("clip1"), on_canvas(0.15f, 0.15f));
    s.click(on_canvas(0.05f, 0.5f), 1);
    menu("clip");
    s.click(on_canvas(0.4f, 0.1f), 1);
    menu("blend1d");
    s.click(on_canvas(0.7f, 0.1f), 1);
    menu("stateMachine");
    CHECK(g.state()->nodes.size() == 4 && g.machine == "stateMachine1" && g.canvas.chosen_node() == "stateMachine1");
    // Its name in the inspector, once somebody says so. One that is taken is refused, and it says why until that was read.
    s.click(g.canvas.place_of("clip2"));
    CHECK(g.canvas.chosen_node() == "clip2");
    const auto rename = [&](const char* to) {
        in(inspector, {"rename##node"});
        in(inspector, {"##rename"});
        s.key(ImGuiKey_A, true);
        s.type(to);
        CHECK(g.state()->node("clip2"));
        in(inspector, {"OK"});
    };
    rename("clip1");
    CHECK(g.state()->node("clip2") && g.error.contains("clip1"));
    in(canvas, {"ok##err"});
    CHECK(g.error.empty());
    rename("stroll");
    CHECK(g.state()->node("stroll") && g.canvas.chosen_node() == "stroll" && g.error.empty());
    g.edit("Slots", {}, {operation("node", {{"id", "clip1"}, {"slot", "idle"}}), operation("node", {{"id", "stroll"}, {"slot", "walk"}}), operation("node", {{"id", "blend1d1"}, {"param", "speed"}})});
    s.frames(2);

    // Links from pin to pin; with Shift the other way too.
    drag(pin("clip1", true, 0), pin("blend1d1", false, 0));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    drag(pin("blend1d1", false, 1), pin("stroll", true, 0));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    s.frames(1);
    drag(pin("blend1d1", true, 0), pin("stateMachine1", false, 0));
    CHECK(g.state()->node("blend1d1")->inputs.size() == 2 && g.state()->node("blend1d1")->inputs[1].child == "stroll");
    CHECK(g.state()->machine("stateMachine1")->states.size() == 1 && g.history().undo_label() == "link blend1d1");
    // Taken away: a link that was clicked, then given back. A link to nowhere is none.
    const int linked = steps();
    drag(pin("clip1", true, 0), on_canvas(0.5f, 0.9f));
    CHECK(steps() == linked);
    const ImVec2 a = pin("clip1", true, 0), b = pin("blend1d1", false, 0);
    s.click({(a.x + b.x) / 2, (a.y + b.y) / 2});
    CHECK(g.canvas.chosen_link() == "blend1d1|sample:0" && g.canvas.chosen().empty());
    s.key(ImGuiKey_Delete);
    CHECK(g.state()->node("blend1d1")->inputs.size() == 1 && g.canvas.chosen_link().empty());
    s.key(ImGuiKey_Z, true);
    CHECK(g.state()->node("blend1d1")->inputs.size() == 2);

    // A drag is one step, of all that is chosen; the canvas moves and zooms without any.
    s.click(g.canvas.place_of("clip1"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    s.click(g.canvas.place_of("stroll"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    s.frames(1);
    CHECK(g.canvas.chosen().size() == 2);
    const auto were = g.state();
    const ImVec2 held = g.canvas.place_of("clip1");
    drag(held, {held.x + 40, held.y + 20});
    const double by = g.state()->node("clip1")->x - were->node("clip1")->x;
    CHECK(by > 20 && std::abs(g.state()->node("stroll")->x - were->node("stroll")->x - by) < 0.2 && g.state()->node("blend1d1")->x == were->node("blend1d1")->x);
    CHECK(steps() == linked + 1 && g.history().undo_label() == "move 2 nodes");
    s.key(ImGuiKey_Z, true);
    CHECK(g.state()->node("clip1")->x == were->node("clip1")->x);
    s.click(g.canvas.place_of("clip1"));
    CHECK(g.canvas.chosen_node() == "clip1");
    const auto apart = [&] { return g.canvas.place_of("blend1d1").x - g.canvas.place_of("clip1").x; };
    const float distance = apart();
    s.move(g.canvas.place_of("clip1"));
    ImGui::GetIO().AddMouseWheelEvent(0, 2);
    s.frames(2);
    CHECK(apart() > distance * 1.2f);
    s.run("graph.frame");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    drag(on_canvas(0.02f, 0.03f), on_canvas(0.98f, 0.97f));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    s.frames(1);
    CHECK(g.canvas.chosen().size() == 4);
    // The rest of its menu.
    s.click(on_canvas(0.5f, 0.95f));
    s.click(g.canvas.place_of("clip1"));
    s.click(on_canvas(0.5f, 0.95f), 1);
    menu("Make output: clip1");
    CHECK(g.state()->root() == "clip1");
    s.click(on_canvas(0.5f, 0.95f), 1);
    menu("Auto layout");
    CHECK(g.history().undo_label() == "layout");
    s.click(on_canvas(0.5f, 0.95f), 1);
    menu("Frame all");
    s.click(on_canvas(0.5f, 0.95f));  // nothing: a node that is chosen comes before a state in the inspector

    // The machine: states by its menu, a transition by Shift and a drag, its condition in the inspector.
    ImGui::SetWindowFocus(machine);
    s.frames(3);
    const ImGuiWindow* const field = ImGui::FindWindowByName(machine);
    const ImVec2 corner{field->InnerRect.Max.x - 90, field->InnerRect.Max.y - 60};
    s.click(corner, 1);
    menu("Add state");
    CHECK(g.state()->machine("stateMachine1")->state("state1") && g.states.chosen_node() == "state1" && g.canvas.chosen().empty());
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    drag(g.states.place_of("blend1d1"), g.states.place_of("state1"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    s.frames(2);
    const auto between = [&](const char* one, const char* other) {
        const ImVec2 p = g.states.place_of(one), q = g.states.place_of(other);
        const float x = q.x - p.x, y = q.y - p.y, off = 6 / std::hypot(x, y);  // its line is a little to its right
        return ImVec2{(p.x + q.x) / 2 - y * off, (p.y + q.y) / 2 + x * off};
    };
    s.click(between("blend1d1", "state1"));
    CHECK(g.state()->machine("stateMachine1")->transitions.size() == 1 && g.states.chosen_link() == "0");
    in(inspector, {"+ condition"});
    CHECK(g.state()->machine("stateMachine1")->transitions[0].label == "speed");
    CHECK(!g.state()->valid && !g.preview.running());

    // A problem that is clicked shows its node.
    const auto& all = g.state()->problems;
    const auto empty = std::ranges::find(all, "state:state1", &GraphState::Problem::subject);
    CHECK(empty != all.end());
    const std::string line = "###problem-" + std::to_string(empty - all.begin());
    in(problems, {line.c_str()});
    CHECK(g.canvas.chosen_node() == "stateMachine1" && g.states.chosen_node().empty());
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);  // with Ctrl its state too
    in(problems, {line.c_str()});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    s.frames(1);
    CHECK(g.canvas.chosen_node() == "stateMachine1" && g.states.chosen_node() == "state1");

    g.edit("Finish", {}, {operation("state", {{"machine", "stateMachine1"}, {"name", "state1"}, {"node", "clip1"}}), operation("graph", {{"root", "stateMachine1"}}),
                          operation("transition", {{"machine", "stateMachine1"}, {"index", 0}, {"conditions", Array{Object{{"param", "speed"}, {"op", ">"}, {"value", 4}}}}})});
    s.frames(2);
    CHECK(g.state()->valid && g.preview.problem().contains("no preview character"));
    g.set_character(to_utf8(fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs/SB_Goblin.sbe"));
    g.set_clip("idle", "model:Idle");
    g.set_clip("walk", "model:Walking");
    s.frames(20);
    CHECK(g.preview.running() && g.debug.time > 0.2f && g.debug.node("stateMachine1")->state == "blend1d1" && g.gpu);

    // The blend space: a sample is dragged in one step, Ctrl moves the input.
    s.click(g.canvas.place_of("blend1d1"));
    ImGui::SetWindowFocus(blend);
    s.frames(3);
    const ImGuiWindow* const space = ImGui::FindWindowByName(blend);
    const auto sample = [&](int i) { return g.state()->member("nodes", "blend1d1")["samples"].at_pointer("/" + std::to_string(i) + "/value").as_number(-1); };
    const auto across = [&](double v) {
        return ImVec2{space->InnerRect.Min.x + ImGui::GetStyle().WindowPadding.x + static_cast<float>((v - g.range[0]) / (g.range[2] - g.range[0])) * (space->InnerRect.GetWidth() - 2 * ImGui::GetStyle().WindowPadding.x),
                      space->InnerRect.Min.y + 45};
    };
    const int until = steps();
    CHECK(sample(1) == 1);
    drag(across(1), across(1.4));
    CHECK(sample(1) > 1.2 && sample(1) < 1.6 && sample(0) == 0 && steps() == until + 1);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    drag(across(0.1), across(0.7));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    s.frames(3);
    const auto speed = g.preview.value("speed")[0];
    CHECK(speed > 0.5f && speed < 0.9f && g.debug.node("stroll")->influence > 0.3f && steps() == until + 1);

    // The debugger: it stands still, goes one step, begins again.
    in(debugger, {"###play"});
    const float stood = g.debug.time;
    s.frames(5);
    CHECK(!g.playing && g.debug.time == stood);
    in(debugger, {"Step"});
    CHECK(std::abs(g.debug.time - stood - 1.f / 60) < 1e-4f);
    in(debugger, {"Restart"});
    s.key(ImGuiKey_Space);
    s.frames(3);
    CHECK(g.playing && g.debug.time > 0 && g.debug.time < stood);
    in(preview, {"Eyes"});
    s.frames(3);
    CHECK(g.first_person && !g.eyes.problem().empty());  // this model has no roles
    // Something that cannot be held: the view says why.
    w.held().hold("stonebreak.held:SB_Sword");
    s.frames(2);
    CHECK(!w.held().problem().empty());
    w.held().hold({});
    in(preview, {"Browse..."});
    CHECK(Session::popup("Character or Model###file-dialog"));
    s.key(ImGuiKey_Escape);
    in(preview, {"slotidle", "file..."});
    CHECK(Session::popup("Animation###file-dialog"));
    s.key(ImGuiKey_Escape);
    // A path that is typed counts when somebody says so. Without one there is no character.
    const std::string character = g.state()->character;
    in(preview, {"##character"});
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Delete);
    in(preview, {"Set"});
    CHECK(g.state()->character.empty() && !g.preview.running() && g.history().undo_label() == "preview setup");
    s.key(ImGuiKey_Z, true);
    CHECK(g.state()->character == character);
    s.frames(3);

    // The buttons of the inspector, for a node, a state and a transition.
    s.click(g.canvas.place_of("stroll"));
    in(inspector, {"Make output"});
    CHECK(g.state()->root() == "stroll");
    in(inspector, {"Delete node"});
    CHECK(!g.state()->node("stroll") && g.canvas.chosen().empty());
    s.key(ImGuiKey_Z, true);
    s.key(ImGuiKey_Z, true);
    CHECK(g.state()->node("stroll") && g.state()->root() == "stateMachine1");
    ImGui::SetWindowFocus(machine);
    s.frames(3);
    s.click(g.states.place_of("state1"));
    in(inspector, {"Conduit"});
    CHECK(g.state()->machine("stateMachine1")->state("state1")->conduit);
    s.key(ImGuiKey_Z, true);
    in(inspector, {"Rename state"});
    in(inspector, {"##renameState"});
    s.key(ImGuiKey_A, true);
    s.type("other");
    in(inspector, {"OK"});
    CHECK(g.state()->machine("stateMachine1")->state("other") && g.states.chosen_node() == "other");
    s.click(corner, 1);
    menu("Travel preview to other");
    s.click(corner, 1);
    menu("Make entry: other");
    CHECK(g.state()->machine("stateMachine1")->entry == "other");
    s.click(corner, 1);
    menu("Add transition from any state to other");
    CHECK(g.state()->machine("stateMachine1")->transitions.size() == 2 && g.state()->machine("stateMachine1")->transitions[1].from == "*");
    s.click(corner, 1);
    menu("Add conduit");
    CHECK(g.state()->machine("stateMachine1")->state("conduit1") && g.states.chosen_node() == "other");
    s.click(between("blend1d1", "other"));
    CHECK(g.states.chosen_link() == "0");
    in(inspector, {"Exit time"});
    in(inspector, {"Can interrupt"});
    const auto way = [&](const char* member) { return g.state()->member("nodes", "stateMachine1").at_pointer("/transitions/0/" + std::string(member)); };
    CHECK(way("exitTime").as_number(0) == 1 && !way("canInterrupt").as_bool(true));
    const int zero = 0;
    ImGui::ActivateItemByID(ImHashStr("x", 0, ImHashData(&zero, sizeof zero, id_in(inspector, {}))));
    s.frames(3);
    CHECK(way("conditions").array() == nullptr || way("conditions").array()->empty());
    in(inspector, {"Delete transition"});
    CHECK(g.state()->machine("stateMachine1")->transitions.size() == 1 && g.states.chosen_link().empty());

    // A plane by two parameters, a layer of the model's own space, a clip that begins later: each a step, taken back afterwards.
    const int before_extras = steps();
    g.edit("Extras", {}, {operation("node", {{"id", "plane"}, {"type", "blend2d"}}),
                          operation("node", {{"id", "lay"}, {"type", "layer"}, {"base", "clip1"}, {"layers", Array{Object{{"node", "stroll"}, {"mode", "additive"}}}}})});
    const auto of = [&](const char* node, const char* member) { return g.state()->member("nodes", node)[member]; };
    g.choose_node("plane");
    in(inspector, {"Separate X and Y"});
    CHECK(of("plane", "paramX").as_string() == "speed" && of("plane", "paramY").as_string() == "speed" && of("plane", "param").is_null());
    in(inspector, {"Separate X and Y"});
    CHECK(of("plane", "paramX").is_null() && of("plane", "paramY").is_null());
    g.choose_node("lay");
    for (const char* label : {"Mesh space", "First person"}) {
        in(inspector, {});
        ImGui::ActivateItemByID(ImHashStr(label, 0, ImHashData(&zero, sizeof zero, id_in(inspector, {}))));
        s.frames(3);
    }
    CHECK(of("lay", "layers").array() && (*of("lay", "layers").array())[0]["meshSpace"].as_bool(false) && (*of("lay", "layers").array())[0]["view"].as_string() == "firstPerson");
    g.choose_node("clip1");
    in(inspector, {"Start"});
    s.key(ImGuiKey_RightArrow);
    s.key(ImGuiKey_Enter);
    CHECK(of("clip1", "start").as_number(0) > 0 && of("clip1", "start").as_number(0) < 0.2);
    while (steps() > before_extras) g.history().undo();
    s.frames(2);

    // The row above the panels.
    s.press("##main", {"Undo"});
    CHECK(g.state()->machine("stateMachine1")->transitions.size() == 2);
    s.press("##main", {"Redo"});
    CHECK(g.state()->machine("stateMachine1")->transitions.size() == 1);
    s.press("##main", {"Auto Layout"});
    CHECK(g.history().undo_label() == "layout");
    s.press("##main", {"Open..."});
    CHECK(Session::popup("Open Animation Graph###file-dialog"));
    s.key(ImGuiKey_Escape);
    s.press("##main", {"Save As..."});
    CHECK(Session::popup("Save New graph As###file-dialog"));
    s.key(ImGuiKey_Escape);
    s.press("##main", {"Reset Layout"});
    check_docked(s, *s.editor.workspaces().registry().find(GraphWorkspace::kId));

    // Saved, and found again; the project knows the workspace.
    s.press("##main", {"Save"});
    CHECK(Session::popup("Save New graph As###file-dialog"));
    s.key(ImGuiKey_Enter);
    const fs::path file = root / "New graph.omanimgraph";
    CHECK(!g.unsaved() && read_file(file) == g.bytes());
    s.run("project.save");
    CHECK(ProjectFile::parse(*read_file(root / "Moves.omp"))->session()->workspace == "ANIMGRAPH");
    CHECK(std::ranges::any_of(s.editor.browser().project(), [](const Asset& x) { return x.type == "omanimgraph"; }));
    s.press("##main", {"New"});
    CHECK(w.active() != &g && w.active()->title() == "New graph" && w.active()->first_person);  // Eyes stays as it was
    CHECK(s.editor.open_path(file) && w.active() == &g && w.documents()->all().size() == 2);
    s.run("project.close");
    CHECK(w.documents()->all().empty());
    s.frames(3);
}

// The Animation workspace, worked with the mouse: a clip that asks for its model, a new one keyed joint by joint and by a limb's
// end, its timeline, its layers, what a game hears of it, and a clip of another character.
void animations(const AppPaths& paths, Window& window) {
    // A game with things to hold.
    CHECK(write_file(paths.plugin_settings() / "stonebreak.properties", write_properties({{"resources", to_utf8(fs::path(MASON_EDITOR_FIXTURES) / "held_items")}}, "")));
    Session s(paths, window);
    const fs::path root = paths.projects() / "Walks", game = fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs";
    ProjectSession made;
    std::string error;
    made.set_target("stonebreak");
    CHECK(made.save_as(root / "Walks.omp", "Walks", &error) && s.editor.open_project(root / "Walks.omp"));
    const auto archive = open_archive(game / "SB_Goblin.sbe", &error);
    CHECK(write_file(root / "Models/goblin.omo", *archive->read("model.omo")) && write_file(root / "Clips/Walking.omanim", *archive->read("states/Walking/clip.omanim")));
    CharacterDocument c(root / "Models/goblin.omo", root, s.editor.known());
    c.auto_map();
    for (const char* socket : {"grip_r", "eyes"}) {
        c.edit("Place", {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), socket); });
    }
    CHECK(c.save_as(root / "Characters/goblin.omchar", &error) == SaveResult::saved);
    AnimationWorkspace& w = s.editor.animations();
    s.editor.workspaces().open(AnimationWorkspace::kId);
    s.frames(3);  // without an animation it draws too

    // A clip whose model is not there: somebody says which it is.
    CHECK(!s.editor.open_path(root / "Clips/Walking.omanim") && !w.active());
    s.frames(3);
    CHECK(GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);
    CHECK(GImGui->OpenPopupStack.Size == 0 && !w.active());
    s.run("animation.new");
    CHECK(Session::popup("New Animation for a Model or Character###file-dialog"));
    s.key(ImGuiKey_Escape);

    CHECK(w.create(root / "Characters/goblin.omchar", &error));
    s.frames(3);
    OpenAnimation& a = *w.active();
    check_docked(s, *s.editor.workspaces().registry().find(AnimationWorkspace::kId));
    const char *timeline = "Animation Timeline###animation.timeline", *layers = "Animation Layers###animation.layers",
               *inspector = "Key Inspector###animation.inspector", *rig = "Control Rig###animation.rig", *clip = "Animation Clip###animation.clip",
               *events = "Animation Events###animation.events", *retarget = "Retarget###animation.retarget", *view = "Animation Viewport###animation.view",
               *joints = "Animation Joints###animation.joints";
    const ImGuiWindow* const shown = ImGui::FindWindowByName(inspector);
    CHECK(shown && shown->DockNode && shown->DockNode->VisibleWindow == shown);
    const auto in = [&](const char* panel, std::initializer_list<const char*> labels) {
        ImGui::SetWindowFocus(panel);
        s.frames(3);
        const ImGuiWindow* p = Session::window(panel);
        CHECK(p);
        const void* const own = &a;
        ImGuiID at = p ? ImHashData(&own, sizeof own, p->ID) : 0;
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        ImGui::ActivateItemByID(at);
        s.frames(3);
    };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        s.move(from);
        s.frames(1);
        s.button(0, true);
        for (int i = 1; i <= 4; ++i) s.move({from.x + (to.x - from.x) * static_cast<float>(i) / 4, from.y + (to.y - from.y) * static_cast<float>(i) / 4});
        s.button(0, false);
        s.frames(2);
    };
    const auto steps = [&] {
        int n = 0;
        while (a.history().undo()) ++n;
        for (int i = 0; i < n; ++i) a.history().redo();
        return n;
    };
    const auto point = [&](int joint) {
        const float* const p = cc_overlay_joints(a.player.overlay())[joint].point;
        return w.on_screen({p[0], p[1], p[2]});
    };

    // A joint that is clicked is chosen, also in the pose. K keys it where the playhead is.
    const int wrist = a.model().joint_index("wrist_l");
    s.click(point(wrist));
    CHECK(a.joint >= 0);
    a.choose_joint(wrist);
    s.frames(2);
    s.key(ImGuiKey_K);
    CHECK(a.error.empty() && a.state()->layers[0].tracks.size() == 1 && a.state()->layers[0].tracks[0].joint == wrist && a.unsaved());
    s.key(ImGuiKey_RightArrow);
    CHECK(std::abs(a.player.time() - 1.f / 30) < 1e-5f);
    s.key(ImGuiKey_LeftArrow);
    // One that stays down steps on.
    ImGuiIO& io = ImGui::GetIO();
    const float delay = std::exchange(io.KeyRepeatDelay, 1e-4f), rate = std::exchange(io.KeyRepeatRate, 1e-4f);
    io.AddKeyEvent(ImGuiKey_RightArrow, true);
    s.frames(10);
    io.AddKeyEvent(ImGuiKey_RightArrow, false);
    s.frames(2);
    io.KeyRepeatDelay = delay;
    io.KeyRepeatRate = rate;
    CHECK(a.player.time() > 3.f / 30);
    a.player.seek(0);
    s.key(ImGuiKey_Space);
    s.frames(5);
    CHECK(a.player.playing && a.player.time() > 0.05f);
    s.key(ImGuiKey_Space);

    // The timeline: a drag on empty ground moves the playhead, one on a key the key, in one step and by whole frames.
    const auto row = [&](KeyRow::Kind kind) {
        const auto rows = key_rows(*a.state(), a.layer);
        return static_cast<std::size_t>(std::ranges::find(rows, kind, &KeyRow::kind) - rows.begin());
    };
    drag(w.place_of(row(KeyRow::Kind::joint), 0.3f), w.place_of(row(KeyRow::Kind::joint), 0.504f));
    CHECK(!a.player.playing && std::abs(a.player.time() - 0.5f) < 1e-5f && a.keys.times.empty());
    in(inspector, {"Key"});
    CHECK(a.state()->layers[0].tracks[0].keys.size() == 2);
    const int before = steps();
    drag(w.place_of(row(KeyRow::Kind::joint), 0.5f), w.place_of(row(KeyRow::Kind::joint), 0.8f));
    CHECK(std::abs(a.state()->layers[0].tracks[0].keys[1] - 0.8f) < 1e-4f && steps() == before + 1 && a.history().undo_label() == "move keys");
    CHECK(a.keys.times.size() == 1 && std::abs(*a.keys.times.begin() - 0.8f) < 1e-4f);
    s.key(ImGuiKey_Z, true);
    CHECK(std::abs(a.state()->layers[0].tracks[0].keys[1] - 0.5f) < 1e-5f);
    // Its menu is for the keys that are chosen; the right button chooses none.
    s.click(w.place_of(row(KeyRow::Kind::joint), 0.5f));
    s.click(w.place_of(row(KeyRow::Kind::joint), 0.5f), 1);
    CHECK(GImGui->OpenPopupStack.Size == 1 && a.keys.times.size() == 1);
    if (GImGui->OpenPopupStack.Size == 1) {
        ImGui::ActivateItemByID(ImHashStr("Easing EASE_IN_OUT", 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
        CHECK(a.history().undo_label() == "easing EASE_IN_OUT" && a.error.empty());
    }
    s.click(w.place_of(row(KeyRow::Kind::joint), 0));
    CHECK(a.keys.times == std::set<float>{0});
    s.key(ImGuiKey_Delete);
    CHECK(a.state()->layers[0].tracks[0].keys.size() == 1 && a.keys.times.empty());

    // Layers.
    in(layers, {"Add Additive"});
    CHECK(a.state()->layers.size() == 2 && a.state()->layers[1].additive && a.layer == 1);
    in(layers, {"Add selected joint (branch)"});
    CHECK(a.state()->layers[1].mask.size() == 1 && a.state()->layers[1].mask[0].joint == a.model().joints()[static_cast<std::size_t>(wrist)].id);
    in(layers, {"Mesh space"});
    CHECK(a.state()->layers[1].mesh_space);
    in(layers, {"Add Override"});
    in(layers, {"Move down"});
    CHECK(a.layer == 1 && !a.state()->layers[1].additive && a.state()->layers[2].additive);
    in(layers, {"Delete layer"});
    CHECK(a.layer == 0 && a.state()->layers.size() == 2 && a.error.empty());

    // The control rig: a limb's target is dragged in the view, its end goes there, in one step.
    in(rig, {"Add limb IK ending at wrist_l"});
    CHECK(a.state()->effectors.size() == 1 && a.effector == a.state()->effectors[0].name && a.error.empty());
    in(rig, {"Match to IK"});
    CHECK(a.player.handle(a.effector) && a.player.handle(a.effector)->weight == 1);
    const auto target = [&] { return a.player.handle(a.effector)->target; };
    const auto was = target();
    const int until = steps();
    s.frames(2);
    const ImVec2 held = w.on_screen(was);
    // A click only chooses it, and what plays goes on.
    const auto playhead = a.player.time();
    a.effector.clear();
    s.click(held);
    CHECK(!a.effector.empty() && steps() == until && target() == was);
    a.player.playing = true;
    s.click(held);
    CHECK(a.player.playing && steps() == until);
    a.player.playing = false;
    a.player.seek(playhead);
    s.frames(2);
    drag(held, {held.x + 14, held.y - 18});
    const ImVec2 there = w.on_screen(target());
    CHECK(target() != was && std::abs(there.x - held.x - 14) < 1.5f && std::abs(there.y - held.y + 18) < 1.5f);
    CHECK(steps() == until + 1 && a.history().undo_label().starts_with("move"));
    const auto end = point(wrist);
    CHECK(std::hypot(end.x - there.x, end.y - there.y) < 3);
    // Taken beside its middle it does not jump to the mouse.
    drag({there.x + 4, there.y + 4}, {there.x + 14, there.y + 4});
    CHECK(std::abs(w.on_screen(target()).x - there.x - 10) < 1.5f && std::abs(w.on_screen(target()).y - there.y) < 1.5f);
    s.run("edit.undo");
    // The pole, too.
    a.edit("Pole", {}, {operation("effector_key", {{"effector", a.effector}, {"time", a.player.time()}, {"pole", Array{0.5, 0.9, 0.5}}})});
    s.frames(3);
    const ImVec2 pole = w.on_screen(*a.player.handle(a.effector)->pole);
    drag(pole, {pole.x - 12, pole.y - 10});
    CHECK((*a.player.handle(a.effector)->pole)[1] > 0.9f && target() != was);
    in(timeline, {"FK only"});
    CHECK(a.player.joints_only);
    in(timeline, {"FK only"});

    // What a game hears and reads, and how it plays the clip.
    in(events, {"##evName"});
    s.type("step");
    in(events, {"##evPayload"});
    s.type("{\"foot\":");
    in(events, {"Add notify at playhead"});
    CHECK(a.state()->notifies.empty() && a.error.contains("JSON"));
    in(view, {"ok##animErr"});  // it stays until somebody has read it
    CHECK(a.error.empty());
    in(events, {"##evPayload"});
    s.key(ImGuiKey_A, true);
    s.type("{\"foot\": 1}");
    in(events, {"Add notify at playhead"});
    CHECK(a.state()->notifies.size() == 1 && a.state()->notifies[0].name == "step" && a.state()->notifies[0].payload == "{\"foot\":1}" && a.error.empty());
    in(events, {"Add range (to end)"});
    CHECK(a.state()->notifies.size() == 2 && std::ranges::all_of(a.state()->notifies, [](const auto& n) { return n.payload == "{\"foot\":1}"; }));
    s.run("edit.undo");
    CHECK(a.state()->notifies.size() == 1);
    in(events, {"Add marker at playhead"});
    in(events, {"New curve"});
    CHECK(a.state()->markers.size() == 1 && a.state()->curves.size() == 1);
    in(events, {"New curve"});  // that name is taken
    CHECK(a.state()->curves.size() == 1 && a.error.contains("already a curve named step"));
    in(view, {"ok##animErr"});
    in(events, {"key##cstep"});
    if (GImGui->OpenPopupStack.Size == 1) {
        ImGui::ActivateItemByID(ImHashStr("Key at playhead", 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
    }
    CHECK(a.state()->curves[0].keys.size() == 2);
    in(clip, {"Overlay"});
    in(clip, {"Extract from selected joint (x, z, yaw)"});
    CHECK(a.state()->overlay && a.state()->root_axes.size() == 3 && a.error.empty());
    in(timeline, {"In place"});
    CHECK(a.player.in_place);
    in(timeline, {"In place"});
    in(clip, {"Loop##clip"});
    CHECK(a.state()->loop);

    // From its eyes, and with something in its hand.
    in(view, {"Held##animation"});
    CHECK(GImGui->OpenPopupStack.Size == 1);
    if (GImGui->OpenPopupStack.Size == 1) {
        ImGui::ActivateItemByID(ImHashStr("Sword##stonebreak.held:SB_Sword", 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
    }
    CHECK(w.held().holding() == "stonebreak.held:SB_Sword" && w.held().problem().empty());
    in(view, {"Eyes"});
    s.frames(2);
    CHECK(a.first_person && a.eyes.problem().empty() && w.held().problem().empty());
    in(view, {"Eyes"});
    w.held().hold({});

    // Every other button, as somebody would who tries them all; what they did is undone afterwards.
    const int so_far = steps();
    const auto has = [&](const char* panel, std::initializer_list<const char*> labels, const char* label) {
        in(panel, labels);
        CHECK(a.error.empty() && a.history().undo_label() == label);
    };
    const auto in_key_menu = [&](const char* item, const char* label) {
        s.click(w.place_of(row(KeyRow::Kind::joint), a.state()->layers[0].tracks[0].keys[0]));
        s.click(w.place_of(row(KeyRow::Kind::joint), 0.5f), 1);
        CHECK(GImGui->OpenPopupStack.Size == 1);
        if (GImGui->OpenPopupStack.Size != 1) return;
        ImGui::ActivateItemByID(ImHashStr(item, 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
        CHECK(a.history().undo_label() == label && a.error.empty());
    };
    a.choose_joint(-1);
    s.frames(2);
    in(timeline, {"Key (K)"});
    CHECK(a.error == "select a joint to key");
    in(view, {"ok##animErr"});
    const auto& known = a.model().joints();
    std::string indent;  // as far as every joint stands behind the one above it, as in the Java editor
    for (int j = wrist, up = 0; (up = known[static_cast<std::size_t>(j)].parent) >= 0 && up < j; j = up) indent += "  ";
    in(joints, {(indent + "[b] wrist_l  *##j" + std::to_string(wrist)).c_str()});
    CHECK(a.joint == wrist);
    in(timeline, {">|"});
    CHECK(a.player.time() == a.state()->duration);
    in(timeline, {"<"});
    CHECK(std::abs(a.player.time() - a.state()->duration + 1 / a.state()->fps) < 1e-5f);
    in(timeline, {">"});
    in(timeline, {"|<"});
    CHECK(a.player.time() == 0);
    in(timeline, {"###play"});
    CHECK(a.player.playing);
    in(timeline, {"###play"});
    a.player.seek(0.3f);
    has(timeline, {"Key (K)"}, "key wrist_l");
    drag({w.place_of(0, 0).x, w.place_of(0, 0).y - 20}, {w.place_of(0, 0.2f).x, w.place_of(0, 0).y - 20});  // the ruler
    CHECK(std::abs(a.player.time() - 0.2f) < 1e-5f);
    has(inspector, {"Reset to rest"}, "rest key");
    has(inspector, {"Delete key"}, "delete key");
    in_key_menu("Delete selected keys", "delete keys");
    in(inspector, {"Key"});
    in_key_menu("Remove track", "remove track");
    in(inspector, {"Key"});
    has(layers, {"Add Override"}, "add layer Layer 2");
    has(layers, {"##animLayers", "##mute2"}, "mute Layer 2");
    has(layers, {"##animLayers", "##solo2"}, "solo Layer 2");
    has(layers, {"Additive"}, "mode");
    has(layers, {"Override"}, "mode");
    has(layers, {"Passthrough"}, "passthrough");
    // Another weight than the layer's own: a click into the slider. It is looked for with the mouse, the arrows step the playhead.
    ImGui::SetWindowFocus(layers);
    s.frames(3);
    if (const ImGuiWindow* const list = ImGui::FindWindowByName(layers)) {
        const void* const own = &a;
        const ImGuiID slider = ImHashStr("##wkv", 0, ImHashData(&own, sizeof own, list->ID));
        for (float y = list->InnerRect.Min.y; y < list->InnerRect.Max.y; y += 6) {
            s.move({list->InnerRect.Min.x + 40, y});
            if (GImGui->HoveredId != slider) continue;
            s.click({list->InnerRect.Min.x + 40, y});
            break;
        }
    }
    has(layers, {"Key weight"}, "weight key");
    CHECK(a.state()->layers[2].weight == 1 && a.state()->layers[2].weights.size() == 1 && a.state()->layers[2].weights[0].value < 0.95f);
    has(layers, {"Add selected joint (branch)"}, "mask");
    has(layers, {"x##mask0"}, "mask");
    CHECK(a.state()->layers[2].mask.empty() && a.state()->layers[2].weights.size() == 1 && !a.state()->layers[2].passthrough);
    has(layers, {"Move down"}, "reorder");
    has(layers, {"Move up"}, "reorder");
    CHECK(a.layer == 2);
    has(layers, {"Delete layer"}, "delete layer Layer 2");
    has(rig, {"Add look-at on wrist_l"}, "add look-at");
    CHECK(a.effector == "Aim wrist_l" && a.state()->effectors.size() == 2);
    has(rig, {"Delete effector"}, "delete effector Aim wrist_l");
    in(rig, {"IK wrist_l  (twoBone, 1 keys)##effIK wrist_l"});
    CHECK(a.effector == "IK wrist_l");
    a.player.seek(a.state()->effectors[0].keys[0].time);
    has(rig, {"Match to FK"}, "match IK wrist_l to FK");
    has(rig, {"Delete key at playhead"}, "delete IK key");
    has(clip, {"Add selected joint to mask"}, "overlay mask");
    CHECK(a.state()->mask.size() == 1);
    has(clip, {"Clear mask"}, "overlay mask");
    CHECK(a.state()->mask.empty());
    has(clip, {"Base clip"}, "clip layer");
    has(clip, {"Off##rm"}, "root motion off");
    has(clip, {"frame##addref"}, "additive frame");
    has(clip, {"Use playhead as reference"}, "additive frame");
    has(clip, {"character##addref"}, "additive character");
    has(clip, {"none##addref"}, "additive none");
    in(clip, {"Name##clip"});
    s.key(ImGuiKey_A, true);
    s.type("Waving");
    s.key(ImGuiKey_Enter);
    CHECK(a.state()->name == "Waving");
    has(events, {"Add range (to end)"}, "add notify");
    CHECK(a.state()->notifies.back().duration > 0 && !a.state()->notifies.back().payload.empty());
    a.player.seek(0);
    in(events, {"go##n0"});
    CHECK(a.player.time() == a.state()->notifies[0].time);
    has(events, {"x##n1"}, "remove notify");
    has(events, {"x##m0"}, "remove marker");
    has(events, {"x##cstep"}, "remove curve");
    for (const char* toggle : {"Mesh", "Skeleton", "X-ray"}) {
        in(view, {toggle});
        in(view, {toggle});
    }
    // The row above the panels.
    const auto top = [&](const char* label) { s.press("##main", {label}); };
    top("Undo");
    const int undone = steps();
    top("Redo");
    CHECK(steps() == undone + 1 && !a.history().can_redo());
    for (const auto& [button, dialog] : {std::pair{"New for Model...", "New Animation for a Model###file-dialog"}, std::pair{"New for Character...", "New Animation for a Character###file-dialog"},
                                         std::pair{"Open...", "Open Animation###file-dialog"}, std::pair{"Save As...", "Save New Clip As###file-dialog"}}) {
        top(button);
        CHECK(Session::popup(dialog));
        s.key(ImGuiKey_Escape);
    }
    top("Reset Layout");
    while (steps() > so_far) a.history().undo();
    a.layer = 0;
    a.choose_joint(wrist);

    // Another character's clip.
    in(retarget, {"Source character..."});
    CHECK(Session::popup("Source Character###file-dialog"));
    s.key(ImGuiKey_Escape);
    a.source_character = root / "Characters/goblin.omchar";
    a.source = std::make_unique<RetargetSource>(a.source_character, root / "Clips/Walking.omanim", root, s.editor.known());
    s.frames(3);
    CHECK(a.source_gpu);
    in(retarget, {"Bake onto this character"});
    CHECK(a.state()->layers.back().name == "Retarget" && a.state()->layers.back().tracks.size() > 5 && a.error.empty());

    // Saved, and found again; the project knows the workspace.
    s.key(ImGuiKey_S, true);
    CHECK(Session::popup("Save New Clip As###file-dialog"));
    s.key(ImGuiKey_Enter);
    const fs::path file = root / "New Clip.omanim";
    CHECK(!a.unsaved() && read_file(file) == a.bytes());
    s.run("project.save");
    CHECK(ProjectFile::parse(*read_file(root / "Walks.omp"))->session()->workspace == "ANIMATION");
    // A clip of an asset (#211) goes in, is edited, and comes out.
    CHECK(w.open_clip(*archive->read("states/Idle/clip.omanim"), "Idle", root / "Models/goblin.omo", &error) && w.active() != &a && w.active()->clip() == *archive->read("states/Idle/clip.omanim"));
    s.frames(3);
    CHECK(s.editor.open_path(file) && w.active() == &a && w.documents()->all().size() == 2);
    s.run("project.close");
    CHECK(w.documents()->all().empty());
    CHECK(s.editor.open_path(file) && w.active()->state()->layers.size() == 3 && w.active()->model().joints().size() == c.joints().size());
    s.frames(3);
}

#include "editor_ui_mesh.inc"
#include "editor_ui_rig.inc"
#include "editor_ui_scene.inc"
#include "editor_ui_assistant.inc"
#include "editor_ui_texture.inc"
#include "editor_ui_fx.inc"
#include "editor_ui_uidoc_tree.inc"
#include "editor_ui_uidoc_surface.inc"
#include "editor_ui_uidoc_texts.inc"
#include "editor_ui_uidoc_canvas.inc"
#include "editor_ui_uidoc_details.inc"
#include "editor_ui_uidoc_shell.inc"
#include "editor_ui_uidoc_graphs.inc"
#include "editor_ui_assets.inc"
#include "editor_ui_assets_forms.inc"

// Somebody's panels from the Java editor: its own imgui.ini, as it was on 2026-12-28.
void java_layout(const AppPaths& paths, Window& window) {
    AppPaths local{paths.config / "java", paths.data / "java", {paths.data / "none.ini", fs::path(MASON_EDITOR_FIXTURES) / "java-layout.ini"}};
    const auto panel = [](const char* name) {
        const ImGuiWindow* w = ImGui::FindWindowByName(name);
        if (!w || !w->DockNode) throw std::logic_error(name);
        return w;
    };
    const auto close_to = [](float a, float b) { return std::abs(a - b) <= 2; };
    const auto show = [](Session& s, const char* workspace) {
        s.editor.workspaces().open(workspace);
        s.frames(4);
        check_docked(s, *s.editor.workspaces().registry().find(workspace));
    };
    constexpr const char *kView = "Model Editor###model.view", *kProperties = "Model Properties###model.properties", *kFiles = "Project Browser###model.browser",
                         *kRigging = "Rigging###model.rigging";
    const auto java_model = [&] {
        const ImGuiWindow *view = panel(kView), *left = panel(kProperties), *files = panel(kFiles), *rigging = panel(kRigging);
        const ImVec2 all = ImGui::DockBuilderGetNode(Workspaces::dock_space_id(MeshWorkspace::kId))->Size;
        // It was 3432 x 1274 there; the side and the project's files keep their share. The panels at the right have no part here yet.
        CHECK(close_to(left->DockNode->Size.x, 455 * all.x / 3432) && rigging->DockNode == left->DockNode);
        CHECK(close_to(files->DockNode->Size.y, 394 * all.y / 1274) && close_to(files->DockNode->Size.x, all.x));
        CHECK(left->Pos.x < view->Pos.x && view->Pos.y < files->Pos.y && view->DockNode->IsCentralNode());
    };
    {
        Session s(local, window);
        std::string error;
        ProjectSession fresh;
        CHECK(fresh.save_as(local.projects() / "Layout.omp", "Layout", &error) && s.editor.open_project(local.projects() / "Layout.omp"));
        s.frames(3);
        show(s, MeshWorkspace::kId);
        java_model();

        show(s, AnimationWorkspace::kId);
        const ImGuiDockNode* tabs = panel("Key Inspector###animation.inspector")->DockNode;
        CHECK(tabs->Windows.Size == 5 && tabs->SelectedTabId == panel("Key Inspector###animation.inspector")->TabId);
        CHECK(panel("Retarget###animation.retarget")->DockNode == tabs && panel("Animation Viewport###animation.view")->DockNode->IsCentralNode());
        CHECK(panel("Animation Joints###animation.joints")->Pos.y < panel("Animation Layers###animation.layers")->Pos.y);
        show(s, CharacterWorkspace::kId);
        CHECK(panel("Character###character.view")->DockNode->IsCentralNode() && panel("Pose###character.pose")->DockNode->Windows.Size == 4);
        show(s, GraphWorkspace::kId);
        CHECK(panel("State Machine###graph.machine")->DockNode == panel("Blend Space###graph.blend")->DockNode);

        // Reset gives the editor's own, the command the other one again.
        show(s, MeshWorkspace::kId);
        s.run("layout.reset");
        const float total = ImGui::DockBuilderGetNode(Workspaces::dock_space_id(MeshWorkspace::kId))->Size.x;
        CHECK(close_to(panel(kProperties)->DockNode->Size.x, total * 0.19f));
        s.run("layout.java");
        java_model();
        ImGui::DockBuilderSetNodeSize(panel(kProperties)->DockNode->ID, {300, 300});
    }
    // Once: what somebody arranged here afterwards stays.
    CHECK(Preferences(local.config / "config.properties").integer("ui.shell.layout.model", 0) == MeshWorkspace::kLayoutVersion);

    // Without one, it says so.
    const AppPaths none{paths.config / "no-java", paths.data / "no-java"};
    Session s(none, window);
    s.run("model.new");
    s.run("layout.java");
    CHECK(s.editor.status().contains("has no layout"));

    // Panels that floated, a file cut off, and one of another program.
    const JavaPanel panels[] = {{"Model Editor", "A"}, {"Project Browser", "B"}, {"Scene Outliner", "C"}};
    const std::string ini = "[Window][Model Editor]\r\nDockId=0x00000001\r\n\r\n[Window][Project Browser]\r\nPos=3,4\r\n\r\n[Docking][Data]\r\n"
                            "DockSpace ID=0x0000000A Pos=0,0 Size=800,600 Split=X\r\n  DockNode ID=0x00000001 Parent=0x0000000A SizeRef=500,600\r\n"
                            "  DockNode ID=0x00000002 Parent=0x0000000A SizeRef=300,600 CentralNode=1\r\n";
    CHECK(JavaLayout::parse(ini, panels));
    CHECK(!JavaLayout::parse(ini.substr(0, ini.rfind("  DockNode")), panels) && !JavaLayout::parse("[Window][Model Editor]\nDockId=0x00000001\n", panels));
    CHECK(!JavaLayout::parse("", panels) && !JavaLayout::parse(ini, std::span(panels).subspan(1)));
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
    s.run("model.new");  // out of the hub
    s.editor.workspaces().open(Viewer::kId);
    s.frames(4);
    check_docked(s, *s.editor.workspaces().registry().find(Viewer::kId));
    CHECK(s.editor.preferences().integer(std::string(pref::kLayoutPrefix) + Viewer::kId, 0) == Viewer::kLayoutVersion);

    s.key(ImGuiKey_Comma, true);
    CHECK(Session::popup("Preferences"));
    // What is changed on a page counts once it is applied.
    const Preferences& kept = s.editor.preferences();
    const auto page = [&](const char* id) { s.press("##Sidebar", {id}); };
    const auto pick = [&](std::initializer_list<const char*> list, int item, const char* name) {
        s.press("##Content", list);
        popup_press(s, name, item);
    };
    page("Common##common");
    const auto light = [] { return ImGui::GetStyle().Colors[ImGuiCol_WindowBg].x > 0.5f; };
    pick({"common", "##Theme"}, 1, "Mason Spectrum Light");
    CHECK(!light());
    s.press("Preferences", {"Cancel"});
    CHECK(!Session::popup("Preferences") && !light());
    s.key(ImGuiKey_Comma, true);
    pick({"common", "##Theme"}, 1, "Mason Spectrum Light");
    pick({"common", "##UI Density"}, 2, "Comfortable");
    s.press("Preferences", {"Apply"});
    CHECK(Session::popup("Preferences") && light() && kept.text(pref::kDensity) == "comfortable" && ImGui::GetStyle().FontScaleMain == 1.2f);
    s.press("##Content", {"common", "##VSync"});
    s.press("##Content", {"common", "##Follow Display Scaling"});
    s.press("##Content", {"common", "Reset to Defaults"});
    s.press("Preferences", {"Apply"});
    CHECK(!light() && kept.text(pref::kDensity) == "normal" && kept.flag(pref::kVsync, false) && !kept.flag(pref::kDisplayScale, true));

    page("Model Editor##model_editor");
    pick({"model_editor", "##Grid Snapping Increment"}, 2, "1/4 Block (0.25)");
    pick({"model_editor", "##Display Mode"}, 0, "Manual Toggle");
    s.press("Preferences", {"OK"});
    CHECK(!Session::popup("Preferences") && kept.text(pref::kSnapStep) == "0.25" && kept.text(pref::kGizmoDisplay) == "MANUAL_TOGGLE");
    // As the Java editor writes and reads them.
    CHECK(kept.text(pref::kMouseSensitivity) == "3.0" && kept.text(pref::kPanSensitivity) == "1.0" && kept.text(pref::kVertexSize) == "5.0");
    s.key(ImGuiKey_Comma, true);
    s.press("##Content", {"model_editor", "Reset to Defaults"});
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("Preferences") && kept.text(pref::kSnapStep) == "0.25");
    s.key(ImGuiKey_Comma, true);
    s.press("##Content", {"model_editor", "Reset to Defaults"});
    s.press("Preferences", {"Apply"});
    CHECK(kept.text(pref::kSnapStep) == "0.0625" && kept.text(pref::kGizmoDisplay) == "AUTO_SHOW_ON_SELECT");

    page("Folders##folders");
    s.press("##Content", {"folders", "##projectsFolder"});
    s.key(ImGuiKey_A, true);
    const fs::path elsewhere = paths.projects() / "Elsewhere";
    s.type(to_utf8(elsewhere).c_str());
    s.key(ImGuiKey_Escape);  // out of the field, not out of the window
    CHECK(Session::popup("Preferences"));
    s.press("##Content", {"folders", "Browse..."});
    CHECK(Session::popup("Projects Folder###file-dialog"));
    s.key(ImGuiKey_Escape);
    CHECK(Session::popup("Preferences"));
    s.press("##Content", {"folders", "Reset to Defaults"});
    s.press("Preferences", {"Apply"});
    CHECK(kept.text(pref::kProjectsFolder) == to_utf8(paths.projects()));

    // Keys change at once; until they are applied, Cancel takes them back.
    page("Keybinds##keybinds");
    const auto key_of = [&](const char* command) { return kept.text(std::string(pref::kKeybindPrefix) + command); };
    // Filtered by name or key; what is left can be bound as ever.
    s.press("##Content", {"keybinds", "##searchKeybinds"});
    s.type("grab");
    s.key(ImGuiKey_Enter);
    s.press("##Content", {"keybinds", "model.grab", "Rebind"});
    CHECK(Session::popup("Capture Keybind##keyCapture"));
    s.key(ImGuiKey_F11);  // nobody may have it
    CHECK(Session::popup("Capture Keybind##keyCapture"));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("Capture Keybind##keyCapture") && Session::popup("Preferences") && key_of("model.grab").empty());
    s.press("##Content", {"keybinds", "##searchKeybinds"});
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Backspace);
    s.key(ImGuiKey_Enter);
    s.press("##Content", {"keybinds", "model.grab", "Rebind"});
    s.key(ImGuiKey_Q);
    CHECK(key_of("model.grab").empty());
    s.answer("Capture Keybind##keyCapture", "Assign");
    CHECK(key_of("model.grab") == "Q");
    s.press("##Content", {"keybinds", "model.scale", "Rebind"});
    s.key(ImGuiKey_Q);
    s.key(ImGuiKey_Enter);
    s.answer("Keybind Conflict##keybindConflict", "Cancel");
    CHECK(key_of("model.scale").empty() && key_of("model.grab") == "Q");
    s.press("##Content", {"keybinds", "model.scale", "Rebind"});
    s.key(ImGuiKey_Q);
    s.key(ImGuiKey_Enter);
    s.answer("Keybind Conflict##keybindConflict", "Reassign");
    CHECK(key_of("model.scale") == "Q" && key_of("model.grab") == "None");
    s.press("##Content", {"keybinds", "model.grab", "Reset"});
    CHECK(key_of("model.grab").empty());
    s.press("Preferences", {"Cancel"});
    CHECK(key_of("model.scale").empty() && key_of("model.grab").empty());
    s.key(ImGuiKey_Comma, true);
    s.press("##Content", {"keybinds", "model.grab", "Rebind"});
    s.key(ImGuiKey_Q);
    s.key(ImGuiKey_Enter);
    s.press("Preferences", {"Apply"});
    s.press("##Content", {"keybinds", "Reset to Defaults"});
    CHECK(key_of("model.grab").empty());
    s.press("Preferences", {"##TBClose"});
    CHECK(!Session::popup("Preferences") && key_of("model.grab") == "Q");

    s.run("editor.plugins");
    CHECK(Session::window("##Content"));
    // A game's folder: only one that is a checkout of it.
    page("Stonebreak##page:stonebreak");
    s.press("##Content", {"page:stonebreak", "resources", "##v"});
    s.type("/nowhere");
    s.press("Preferences", {"Apply"});
    CHECK(s.editor.plugins().setting("stonebreak", "resources").empty());
    s.press("##Content", {"page:stonebreak", "resources", "Clear"});
    s.press("##Content", {"page:stonebreak", "resources", "Browse..."});
    CHECK(Session::popup("Choose a Folder###file-dialog"));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("Choose a Folder###file-dialog"));

    // A page a plugin describes: typed into, applied, kept.
    page("Hello##page:hello");
    s.press("##Content", {"page:hello", "name", "##v"});
    s.key(ImGuiKey_A, true);
    s.type("you");
    s.key(ImGuiKey_Enter);
    s.press("Preferences", {"OK"});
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

// A panel dragged out of a maximized editor gets a window of its own size, not a maximized one that is black around it.
void maximized_window() {
    Window::Options o;
    o.headless = o.maximized = true;
    const Window window(o);
    CHECK(glfwGetWindowAttrib(window.handle(), GLFW_MAXIMIZED));
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* panel = glfwCreateWindow(320, 200, "panel", nullptr, window.handle());
    CHECK(panel && !glfwGetWindowAttrib(panel, GLFW_MAXIMIZED));
    if (panel) glfwDestroyWindow(panel);
}

}  // namespace

// All of it, or the parts that are named, which may run side by side.
// The items of a game in the hand of its character: the same list above both previews of one, and what it shows, also from the eyes.
void held(const AppPaths& paths, Window& window) {
    CHECK(write_file(paths.plugin_settings() / "stonebreak.properties", write_properties({{"resources", to_utf8(fs::path(MASON_EDITOR_FIXTURES) / "held_items")}}, "")));
    Session s(paths, window);
    const fs::path root = paths.projects() / "Holds";
    ProjectSession made;
    std::string error;
    made.set_target("stonebreak");
    CHECK(made.save_as(root / "Holds.omp", "Holds", &error) && s.editor.open_project(root / "Holds.omp"));
    const auto archive = open_archive(fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs/SB_Player.sbe", &error);
    CHECK(write_file(root / "Models/player.omo", *archive->read("model.omo")) && write_file(root / "Clips/strike.omanim", *archive->read("states/strike/clip.omanim")));
    CharacterDocument c(root / "Models/player.omo", root, s.editor.known());
    c.auto_map();
    for (const char* socket : {"grip_r", "eyes"}) {
        c.edit("Place", {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), socket); });
    }
    CHECK(c.save_as(root / "Characters/player.omchar", &error) == SaveResult::saved);

    const auto works = [&](const char* panel, const void* document, HeldView& view, const char* list) {
        const auto press = [&](std::initializer_list<const char*> labels) {
            ImGui::SetWindowFocus(panel);
            s.frames(2);
            const ImGuiWindow* const p = Session::window(panel);
            ImGuiID at = p ? ImHashData(&document, sizeof document, p->ID) : 0;
            for (const char* l : labels) at = ImHashStr(l, 0, at);
            ImGui::ActivateItemByID(at);
            s.frames(3);
        };
        const auto choose = [&](const char* item) {
            press({list});
            CHECK(GImGui->OpenPopupStack.Size == 1);
            if (GImGui->OpenPopupStack.Size != 1) return;
            ImGui::ActivateItemByID(ImHashStr(item, 0, GImGui->OpenPopupStack.back().Window->ID));
            s.frames(3);
            CHECK(GImGui->OpenPopupStack.Size == 0);
        };
        choose("Sword##stonebreak.held:SB_Sword");
        CHECK(view.holding() == "stonebreak.held:SB_Sword" && view.problem().empty());
        press({"Eyes"});
        CHECK(view.problem().empty());
        press({"Eyes"});
        choose("Sand##stonebreak.held-blocks:SB_Sand");
        CHECK(view.holding() == "stonebreak.held-blocks:SB_Sand" && view.problem().empty());
        choose("Bow##stonebreak.held:SB_Bow");
        CHECK(view.problem().contains("grip_l"));  // this character has no such socket
        choose("(empty hands)");
        CHECK(view.holding().empty() && view.problem().empty());
    };
    AnimationWorkspace& animations = s.editor.animations();
    s.editor.workspaces().open(AnimationWorkspace::kId);
    CHECK(animations.create(root / "Characters/player.omchar", &error));
    s.frames(3);
    works("Animation Viewport###animation.view", animations.active(), animations.held(), "Held##animation");

    GraphWorkspace& graphs = s.editor.graphs();
    s.editor.workspaces().open(GraphWorkspace::kId);
    s.run("graph.new");
    OpenGraph& g = *graphs.active();
    g.edit("Make", {}, {operation("slot", {{"name", "strike"}}), operation("node", {{"id", "body"}, {"type", "clip"}, {"slot", "strike"}}), operation("graph", {{"root", "body"}})});
    g.set_character("Characters/player.omchar");
    g.set_clip("strike", "file:Clips/strike.omanim");
    s.frames(3);
    CHECK(g.preview.running());
    works("Graph Preview###graph.preview", &g, graphs.held(), "Held##animgraph");

    // A clip chosen in the dialog is written from the project's folder.
    CHECK(g.save_as(root / "AnimGraphs/strikes.omanimgraph", &error) == SaveResult::saved);
    g.set_clip("strike", "");
    graphs.pick_clip = [&](const GraphWorkspace::Chosen& chosen) { chosen(root / "Clips/strike.omanim"); };
    const ImGuiWindow* const panel = Session::window("Graph Preview###graph.preview");
    const void* const own = &g;
    ImGuiID button = panel ? ImHashData(&own, sizeof own, panel->ID) : 0;
    for (const char* label : {"slotstrike", "file..."}) button = ImHashStr(label, 0, button);
    ImGui::ActivateItemByID(button);
    s.frames(3);
    CHECK(g.state()->clips.contains("strike") && g.state()->clips.at("strike") == "file:Clips/strike.omanim" && g.preview.running());
}

int main(int argc, char** argv) {
    const auto wanted = [&](std::string_view part) {
        return argc < 2 || std::any_of(argv + 1, argv + argc, [&](const char* a) { return a == part; });
    };
    backends();
    const TempFolder folder;
    const AppPaths paths{folder.path / "config", folder.path / "data"};
    try {
        if (wanted("shell")) maximized_window();
        Window::Options o;
        o.headless = true;
        Window window(o);
        if (wanted("shell")) {
            hub_and_project(paths, window);
            file_menu(paths, window);
            menus(paths, window);
            models_and_layout(paths, window);
            java_layout(paths, window);
            preferences(paths, window);
        }
        if (wanted("hub")) hub(paths, window);
        if (wanted("documents")) documents(paths, window);
        if (wanted("browser")) browser(paths, window);
        if (wanted("picking")) {
            picking(paths, window);
            first_person_camera(paths, window);
        }
        if (wanted("characters")) characters(paths, window);
        if (wanted("graphs")) graphs(paths, window);
        if (wanted("animations")) animations(paths, window);
        if (wanted("held")) held(paths, window);
        if (wanted("models")) models(paths, window);
        if (wanted("rigging")) rigging(paths, window);
        if (wanted("scenes")) scenes(paths, window);
        if (wanted("assistant")) assistant_panel(paths, window);
        if (wanted("textures")) textures(paths, window);
        if (wanted("texture_panels")) texture_panels(paths, window);
        if (wanted("texture_color")) texture_color(paths, window);
        if (wanted("texture_faces")) texture_faces(paths, window);
        if (wanted("particles")) particles(paths, window);
        if (wanted("uidoc_styles")) uidoc_styles(paths, window);
        if (wanted("uidoc_script")) uidoc_script(paths, window);
        if (wanted("uidoc_timeline")) uidoc_timeline(paths, window);
        if (wanted("uidoc_typing")) uidoc_typing(paths, window);
        if (wanted("uidoc_surface")) uidoc_surface();
        if (wanted("uidoc_canvas")) uidoc_canvas(paths, window);
        if (wanted("uidoc_details")) uidoc_details(paths, window);
        if (wanted("uidoc_shell")) uidoc_shell(paths, window);
        if (wanted("uidoc_graphs")) uidoc_graphs(paths, window);
        if (wanted("uidoc_sprites")) uidoc_sprites(paths, window);
        if (wanted("uidoc_tree")) uidoc_tree(paths, window);
        if (wanted("asset_forms")) asset_forms(paths, window);
        if (wanted("asset_editors")) asset_editors(paths, window);
        if (wanted("asset_export")) asset_export(paths, window);
    } catch (const std::runtime_error& e) {
        const std::string_view why = e.what();
        if (!why.contains("OpenGL") && !why.contains("GLFW")) throw;
        std::printf("skipped: %s\n", e.what());
        return failures ? 1 : 77;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    return failures ? 1 : 0;
}
