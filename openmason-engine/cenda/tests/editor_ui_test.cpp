// The C++ editor with its windows (apps/editor, OpenMason #7), worked like somebody would, without a desktop: GLFW's null
// platform. Exit code 77 (skipped) where the machine has no OpenGL 3.3 to offer there.

#include "app/document_tabs.hpp"
#include "app/editor.hpp"
#include "app/java_layout.hpp"
#include "app/mesh_workspace.hpp"
#include "app/ui.hpp"
#include "app/window.hpp"
#include "model/scaffold.hpp"
#include "view/gl.hpp"
#include "view/viewport.hpp"

#include <imgui_impl_glfw.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <thread>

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
        : window_(window.handle()), ui_(window.handle(), paths.config / "layout.ini"), editor(paths, {fs::path(MASON_EDITOR_FIXTURES) / "plugins"}, &window) {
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
    s.press("##hub-body", {"template:blank"});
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
    constexpr const char *kBrowser = "Project Browser###model.browser", *kProperties = "Model Properties###model.properties", *kParts = "Parts###model.parts";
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
    CHECK(!shows(kBrowser) && !shows(kProperties) && !shows(kParts) && !s.editor.models().shown().toolbar);
    s.press("###shell", {"##MenuBar", "Show Toolbar"});
    CHECK(s.editor.models().shown().toolbar);
    choose("View", {"Layout", "Reset to Default"});
    CHECK(shows(kBrowser) && shows(kProperties) && shows(kParts));
    check_docked(s, *s.editor.workspaces().registry().find(MeshWorkspace::kId));

    choose("View", {"Layout", "Texturing Layout"});
    CHECK(!s.editor.models().options().grid && !s.editor.models().options().axes);
    choose("View", {"Show Grid"});
    CHECK(s.editor.models().options().grid);
    choose("Tools", {"Animation Editor###animation.open"});
    CHECK(s.editor.workspaces().active() == AnimationWorkspace::kId);
    s.press("###shell", {"##MenuBar", "About"});
    CHECK(Session::popup("About Open Mason"));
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
    CHECK(bar && bar->Tabs.Size == 3);  // Viewer, Model, Second
    if (bar && bar->Tabs.Size == 3) {
        const ImGuiTabItem& tab = bar->Tabs[2];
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
    s.editor.workspaces().registry().add("test", {"placer", "Placer", true, 1, placer, "PLACER"});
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
    fresh.file().set_session({"UI", {"UI/a.omui"}, "UI/a.omui", {"TEXTURE"}, {}});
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
    CHECK(!s.editor.open_path(root / "t.omt") && s.editor.status().contains("nothing opens .omt"));
    check_docked(s, *s.editor.workspaces().registry().find("placer"));

    // Another workspace in front belongs to the project; the others it names stay.
    CHECK(s.editor.session().dirty());
    s.run("project.save");
    const SessionState now = *ProjectFile::parse(*read_file(root / "Spots.omp"))->session();
    CHECK(now.workspace == "PLACER" && now.detached == std::vector<std::string>{"TEXTURE"} && now.documents.size() == 1);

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
    s.answer("Unsaved Changes", "Don't Save");
    CHECK(p.set.all().size() == 1 && read_file(b) == "[1, 2, 3]");
    // The project: Save, also what changed on disk, and only then does it close.
    change(b);
    CHECK(write_file(b, "[9]"));
    s.run("project.close");
    s.answer("Unsaved Changes", "###save");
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
    s.frames(3);  // without a character it draws too
    CHECK(w.create(root / "Player.omo", &error) && w.create(root / "Player.omo", &error) && w.documents()->all().size() == 2);
    s.frames(4);
    OpenCharacter& c = *w.active();
    check_docked(s, *s.editor.workspaces().registry().find(CharacterWorkspace::kId));
    const auto selected = [](const char* panel) {
        const ImGuiWindow* p = ImGui::FindWindowByName(panel);
        return p && p->DockNode && p->DockNode->VisibleWindow == p;
    };
    CHECK(selected("Pose###character.pose"));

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
    const char *mapping = "Characterization###character.mapping", *pose = "Pose###character.pose", *chains = "Chains###character.chains",
               *sockets = "Sockets###character.sockets", *metrics = "Metrics###character.metrics";
    in(mapping, {"Auto-Map"});
    CHECK(c.state()->roles.size() == 33 && c.unsaved() && c.history().undo_label() == "Auto-Map" && c.note.contains("33") && c.error.empty());
    CHECK(!w.documents()->all()[0]->unsaved());  // the other one of the same model
    s.key(ImGuiKey_Z, true);
    CHECK(c.state()->roles.empty() && !c.unsaved());
    s.key(ImGuiKey_Y, true);
    CHECK(c.state()->roles.size() == 33);

    // A joint in the view: its point shows, a click chooses it and its role.
    const auto point = [&](const std::string& id) {
        return w.on_screen(std::to_array(cc_overlay_joints(c.state()->overlay.get())[c.joint_index(id)].point));
    };
    const std::string head = *c.state()->joint_of("head"), hand = *c.state()->joint_of("hand_l"), foot = *c.state()->joint_of("foot_l");
    s.click(point(foot));
    CHECK(c.joint == c.joint_index(foot) && c.role >= 0 && c.state()->profile->roles[static_cast<std::size_t>(c.role)].name == "foot_l");
    // The role is taken from it and given to another, then to itself again.
    in(mapping, {"Clear"});
    CHECK(!c.state()->joint_of("foot_l") && c.state()->count(CC_SEVERITY_ERROR) > 0);
    in(mapping, {"###lock"});
    CHECK(!c.state()->locked && !c.error.empty());
    in(mapping, {"###assign"});
    CHECK(c.assigning);
    s.click(point(foot));
    CHECK(!c.assigning && c.state()->joint_of("foot_l") && *c.state()->joint_of("foot_l") == foot && c.state()->count(CC_SEVERITY_ERROR) == 0);

    // The picture of the body: a role there chooses its joint.
    const ImGuiWindow* body = Session::window(mapping);
    CHECK(body);
    if (body) {
        const ImGuiID item = ImHashStr("##body", 0, [&] {
            const void* const own = &c;
            return ImHashData(&own, sizeof own, body->ID);
        }());
        bool found = false;
        for (float y = body->InnerRect.Max.y - 3; y > body->InnerRect.Min.y && !found; y -= 3) {
            for (float x = body->InnerRect.Min.x + 4; x < body->InnerRect.Max.x && !found; x += 6) {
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
    in(pose, {"Fit T-Pose"});
    CHECK(c.state()->pose.size() > 10);
    s.click(point(head));
    CHECK(c.joint == c.joint_index(head));
    const std::size_t standard = c.state()->sockets.size();
    ImGui::SetWindowFocus(sockets);
    s.frames(3);
    in(sockets, {"grip_l"});
    in(sockets, {"Mirror L>R"});
    CHECK(c.state()->sockets.size() == standard + 2);
    c.joint = c.joint_index(hand);
    in(sockets, {"##socket"});
    s.type("strap");
    s.key(ImGuiKey_Enter);
    in(sockets, {"Add Socket"});
    CHECK(c.state()->sockets.size() == standard + 3 && c.state()->sockets.back().name == "strap" && c.state()->sockets.back().joint == hand);
    // It is drawn where a click finds it.
    const auto o = c.state();
    const cc_overlay_socket& grip = cc_overlay_sockets(o->overlay.get())[0];
    s.click(w.on_screen({grip.matrix[12], grip.matrix[13], grip.matrix[14]}));
    CHECK(c.socket == grip.index || c.joint >= 0);
    c.joint = c.joint_index(head);
    in(chains, {"##goal"});
    s.type("look");
    s.key(ImGuiKey_Enter);
    in(chains, {"Add Goal"});
    CHECK(c.state()->goals.back().name == "look" && c.state()->goals.back().joint == head);
    in(metrics, {"Compute"});
    CHECK(c.state()->metrics.height > 1.6f && c.state()->metrics.height < 2.2f && c.state()->metrics.overridden == 0);
    in(metrics, {"Height", "##own"});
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
            field = ImHashData(&zero, sizeof zero, ImHashStr("Rotation", 0, field));
            if (GImGui->HoveredId != field) continue;
            s.button(0, true);
            for (int i = 1; i <= 5; ++i) s.move({at.x + static_cast<float>(i) * 12, at.y});
            s.button(0, false);
        }
        CHECK(turned() != at_first && c.history().undo_label().starts_with("Turn"));
        s.key(ImGuiKey_Z, true);
        CHECK(turned() == at_first && c.history().undo_label() == now);
    }

    // Locked, it refuses; saved, it opens again from the browser's list, and the project knows the workspace.
    in(mapping, {"###lock"});
    CHECK(c.state()->locked && c.error.empty());
    s.click(point(foot));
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
    const char *canvas = "Graph###graph.canvas", *machine = "State Machine###graph.machine", *blend = "Blend Space###graph.blend",
               *parameters = "Parameters###graph.parameters", *inspector = "Inspector###graph.inspector", *debugger = "Debugger###graph.debugger",
               *problems = "Problems###graph.problems";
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
    for (const char* slot : {"idle", "walk"}) {
        in(parameters, {"##slot"});
        s.type(slot);
        s.key(ImGuiKey_Enter);
    }
    in(parameters, {"##parameter"});
    s.type("speed");
    in(parameters, {"Add###add-parameter"});
    CHECK(g.state()->member("parameters", "speed")["type"].as_string() == "float" && g.state()->file["slots"].array()->size() == 2);

    // Nodes by the canvas's menu, where it was asked for.
    const ImGuiWindow* const area = ImGui::FindWindowByName(canvas);
    const auto on_canvas = [&](float x, float y) { return ImVec2{area->InnerRect.Min.x + x * area->InnerRect.GetWidth(), area->InnerRect.Min.y + y * area->InnerRect.GetHeight()}; };
    s.click(on_canvas(0.05f, 0.1f), 1);
    menu("Clip");
    CHECK(g.state()->nodes.size() == 1 && g.state()->root() == "clip1" && g.canvas.chosen_node() == "clip1");
    s.click(on_canvas(0.05f, 0.5f), 1);
    menu("Clip");
    s.click(on_canvas(0.4f, 0.1f), 1);
    menu("Blend 1D");
    s.click(on_canvas(0.7f, 0.1f), 1);
    menu("State Machine");
    CHECK(g.state()->nodes.size() == 4 && g.machine == "stateMachine1" && g.canvas.chosen_node() == "stateMachine1");
    // Its name in the inspector, once somebody is done typing.
    s.click(g.canvas.place_of("clip2"));
    CHECK(g.canvas.chosen_node() == "clip2");
    in(inspector, {"clip2", "Name"});
    s.key(ImGuiKey_A, true);
    s.type("stroll");
    CHECK(g.state()->node("clip2"));
    s.key(ImGuiKey_Enter);
    CHECK(g.state()->node("stroll") && g.canvas.chosen_node() == "stroll" && g.error.empty());
    g.edit("Slots", {}, {operation("node", {{"id", "clip1"}, {"slot", "idle"}}), operation("node", {{"id", "stroll"}, {"slot", "walk"}}), operation("node", {{"id", "blend1d1"}, {"param", "speed"}})});
    s.frames(2);

    // Links from pin to pin, either way.
    drag(pin("clip1", true, 0), pin("blend1d1", false, 0));
    drag(pin("blend1d1", false, 1), pin("stroll", true, 0));
    drag(pin("blend1d1", true, 0), pin("stateMachine1", false, 0));
    CHECK(g.state()->node("blend1d1")->inputs.size() == 2 && g.state()->node("blend1d1")->inputs[1].child == "stroll");
    CHECK(g.state()->machine("stateMachine1")->states.size() == 1 && g.history().undo_label() == "Link blend1d1");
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
    CHECK(steps() == linked + 1 && g.history().undo_label() == "Move 2 nodes");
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
    drag(on_canvas(0.02f, 0.03f), on_canvas(0.98f, 0.97f));
    CHECK(g.canvas.chosen().size() == 4);

    // The machine: states by its menu, a transition by Shift and a drag, its condition in the inspector.
    ImGui::SetWindowFocus(machine);
    s.frames(3);
    const ImGuiWindow* const field = ImGui::FindWindowByName(machine);
    s.click({field->InnerRect.Max.x - 90, field->InnerRect.Max.y - 40}, 1);
    menu("Add State");
    CHECK(g.state()->machine("stateMachine1")->state("state1") && g.states.chosen_node() == "state1" && g.canvas.chosen().empty());
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    drag(g.states.place_of("blend1d1"), g.states.place_of("state1"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    s.frames(2);
    CHECK(g.state()->machine("stateMachine1")->transitions.size() == 1 && g.states.chosen_link() == "0");
    const int zero = 0;
    ImGui::SetWindowFocus(inspector);
    s.frames(3);
    ImGui::ActivateItemByID(ImHashStr("+ Condition", 0, ImHashData(&zero, sizeof zero, id_in(inspector, {}))));
    s.frames(3);
    CHECK(g.state()->machine("stateMachine1")->transitions[0].label == "speed");
    CHECK(!g.state()->valid && !g.preview.running());

    // A problem that is clicked shows its node.
    const auto& all = g.state()->problems;
    const auto empty = std::ranges::find(all, "state:state1", &GraphState::Problem::subject);
    CHECK(empty != all.end());
    in(problems, {("###problem-" + std::to_string(empty - all.begin())).c_str()});
    CHECK(g.canvas.chosen_node() == "stateMachine1" && g.states.chosen_node() == "state1");

    g.edit("Finish", {}, {operation("state", {{"machine", "stateMachine1"}, {"name", "state1"}, {"node", "clip1"}}), operation("graph", {{"root", "stateMachine1"}}),
                          operation("transition", {{"machine", "stateMachine1"}, {"index", 0}, {"conditions", Array{Object{{"param", "speed"}, {"op", ">"}, {"value", 4}}}}})});
    s.frames(2);
    CHECK(g.state()->valid && g.preview.problem().contains("No character"));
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
                      space->InnerRect.Min.y + 57};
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
    in("Preview###graph.preview", {"Eyes"});
    s.frames(3);
    CHECK(g.first_person && !g.eyes.problem().empty());  // this model has no roles
    // Something that cannot be held: the view says why.
    w.held().hold("stonebreak.held:SB_Sword");
    s.frames(2);
    CHECK(!w.held().problem().empty());
    w.held().hold({});
    in("Preview###graph.preview", {"Character..."});
    CHECK(Session::popup("Character or Model###file-dialog"));
    s.key(ImGuiKey_Escape);

    // Saved, and found again; the project knows the workspace.
    s.key(ImGuiKey_S, true);
    CHECK(Session::popup("Save New graph As###file-dialog"));
    s.key(ImGuiKey_Enter);
    const fs::path file = root / "New graph.omanimgraph";
    CHECK(!g.unsaved() && read_file(file) == g.bytes());
    s.run("project.save");
    CHECK(ProjectFile::parse(*read_file(root / "Moves.omp"))->session()->workspace == "ANIMGRAPH");
    CHECK(std::ranges::any_of(s.editor.browser().project(), [](const Asset& x) { return x.type == "omanimgraph"; }));
    w.create();
    s.frames(2);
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
    const char *timeline = "Timeline###animation.timeline", *layers = "Layers###animation.layers", *inspector = "Inspector###animation.inspector",
               *rig = "Control Rig###animation.rig", *clip = "Clip###animation.clip", *events = "Events###animation.events",
               *retarget = "Retarget###animation.retarget", *view = "Animation###animation.view";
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
    CHECK(std::abs(a.state()->layers[0].tracks[0].keys[1] - 0.8f) < 1e-4f && steps() == before + 1 && a.history().undo_label() == "Move Keys");
    CHECK(a.keys.times.size() == 1 && std::abs(*a.keys.times.begin() - 0.8f) < 1e-4f);
    s.key(ImGuiKey_Z, true);
    CHECK(std::abs(a.state()->layers[0].tracks[0].keys[1] - 0.5f) < 1e-5f);
    // Its menu.
    s.click(w.place_of(row(KeyRow::Kind::joint), 0.5f), 1);
    CHECK(GImGui->OpenPopupStack.Size == 1 && a.keys.times.size() == 1);
    if (GImGui->OpenPopupStack.Size == 1) {
        ImGui::ActivateItemByID(ImHashStr("Ease In Out", 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
        CHECK(a.history().undo_label() == "Easing" && a.error.empty());
    }
    s.click(w.place_of(row(KeyRow::Kind::joint), 0));
    CHECK(a.keys.times == std::set<float>{0});
    s.key(ImGuiKey_Delete);
    CHECK(a.state()->layers[0].tracks[0].keys.size() == 1 && a.keys.times.empty());

    // Layers.
    in(layers, {"Add Additive"});
    CHECK(a.state()->layers.size() == 2 && a.state()->layers[1].additive && a.layer == 1);
    in(layers, {"Add Chosen Joint"});
    CHECK(a.state()->layers[1].mask.size() == 1 && a.state()->layers[1].mask[0].joint == a.model().joints()[static_cast<std::size_t>(wrist)].id);
    in(layers, {"Mesh Space"});
    CHECK(a.state()->layers[1].mesh_space);
    in(layers, {"Add Override"});
    in(layers, {"Down"});
    CHECK(a.layer == 1 && !a.state()->layers[1].additive && a.state()->layers[2].additive);
    in(layers, {"Delete Layer"});
    CHECK(a.layer == 0 && a.state()->layers.size() == 2 && a.error.empty());

    // The control rig: a limb's target is dragged in the view, its end goes there, in one step.
    in(rig, {"Add IK###add-ik"});
    CHECK(a.state()->effectors.size() == 1 && a.effector == a.state()->effectors[0].name && a.error.empty());
    in(rig, {"Match to IK"});
    CHECK(a.player.handle(a.effector) && a.player.handle(a.effector)->weight == 1);
    const auto target = [&] { return a.player.handle(a.effector)->target; };
    const auto was = target();
    const int until = steps();
    s.frames(2);
    const ImVec2 held = w.on_screen(was);
    drag(held, {held.x + 14, held.y - 18});
    const ImVec2 there = w.on_screen(target());
    CHECK(target() != was && std::abs(there.x - held.x - 14) < 1.5f && std::abs(there.y - held.y + 18) < 1.5f);
    CHECK(steps() == until + 1 && a.history().undo_label().starts_with("Move"));
    const auto end = point(wrist);
    CHECK(std::hypot(end.x - there.x, end.y - there.y) < 3);
    // The pole, too.
    a.edit("Pole", {}, {operation("effector_key", {{"effector", a.effector}, {"time", a.player.time()}, {"pole", Array{0.5, 0.9, 0.5}}})});
    s.frames(3);
    const ImVec2 pole = w.on_screen(*a.player.handle(a.effector)->pole);
    drag(pole, {pole.x - 12, pole.y - 10});
    CHECK((*a.player.handle(a.effector)->pole)[1] > 0.9f && target() != was);
    in(timeline, {"FK Only"});
    CHECK(a.player.joints_only);
    in(timeline, {"FK Only"});

    // What a game hears and reads, and how it plays the clip.
    in(events, {"##event"});
    s.type("step");
    in(events, {"##payload"});
    s.type("{\"foot\":");
    in(events, {"Add Notify"});
    CHECK(a.state()->notifies.empty() && a.error.contains("JSON"));
    in(events, {"##payload"});
    s.key(ImGuiKey_A, true);
    s.type("{\"foot\": 1}");
    in(events, {"Add Notify"});
    CHECK(a.state()->notifies.size() == 1 && a.state()->notifies[0].name == "step" && a.state()->notifies[0].payload.contains("foot") && a.error.empty());
    in(events, {"Add Marker"});
    in(events, {"Add Curve"});
    CHECK(a.state()->markers.size() == 1 && a.state()->curves.size() == 1);
    in(events, {"step", "Key"});
    if (GImGui->OpenPopupStack.Size == 1) {
        ImGui::ActivateItemByID(ImHashStr("Set", 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
    }
    CHECK(a.state()->curves[0].keys.size() == 2);
    in(clip, {"Overlay"});
    in(clip, {"Take from Chosen Joint"});
    CHECK(a.state()->overlay && a.state()->root_axes.size() == 3 && a.error.empty());
    in(timeline, {"In Place"});
    CHECK(a.player.in_place);
    in(timeline, {"In Place"});
    in(clip, {"Loop"});
    CHECK(a.state()->loop);

    // From its eyes, and with something in its hand.
    in(view, {"Held"});
    CHECK(GImGui->OpenPopupStack.Size == 1);
    if (GImGui->OpenPopupStack.Size == 1) {
        ImGui::ActivateItemByID(ImHashStr("###stonebreak.held:SB_Sword", 0, GImGui->OpenPopupStack.back().Window->ID));
        s.frames(3);
    }
    CHECK(w.held().holding() == "stonebreak.held:SB_Sword" && w.held().problem().empty());
    in(view, {"Eyes"});
    s.frames(2);
    CHECK(a.first_person && a.eyes.problem().empty() && w.held().problem().empty());
    in(view, {"Eyes"});
    w.held().hold({});

    // Another character's clip.
    in(retarget, {"Source Character..."});
    CHECK(Session::popup("Source Character###file-dialog"));
    s.key(ImGuiKey_Escape);
    a.source_character = root / "Characters/goblin.omchar";
    a.source = std::make_unique<RetargetSource>(a.source_character, root / "Clips/Walking.omanim", root, s.editor.known());
    s.frames(3);
    CHECK(a.source_gpu);
    in(retarget, {"Bake"});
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
    constexpr const char *kView = "Model###model.view", *kProperties = "Model Properties###model.properties", *kFiles = "Project Browser###model.browser",
                         *kParts = "Parts###model.parts";
    const auto java_model = [&] {
        const ImGuiWindow *view = panel(kView), *left = panel(kProperties), *files = panel(kFiles), *right = panel(kParts);
        const ImVec2 all = ImGui::DockBuilderGetNode(Workspaces::dock_space_id(MeshWorkspace::kId))->Size;
        // It was 3432 x 1274 there; the sides and the project's files keep their share.
        CHECK(close_to(left->DockNode->Size.x, 455 * all.x / 3432) && close_to(right->DockNode->Size.x, 428 * all.x / 3432));
        CHECK(close_to(files->DockNode->Size.y, 394 * all.y / 1274) && close_to(files->DockNode->Size.x, all.x));
        CHECK(left->Pos.x < view->Pos.x && view->Pos.x < right->Pos.x && view->Pos.y < files->Pos.y && view->DockNode->IsCentralNode());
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
        const ImGuiDockNode* tabs = panel("Inspector###animation.inspector")->DockNode;
        CHECK(tabs->Windows.Size == 5 && tabs->SelectedTabId == panel("Inspector###animation.inspector")->TabId);
        CHECK(panel("Retarget###animation.retarget")->DockNode == tabs && panel("Animation###animation.view")->DockNode->IsCentralNode());
        CHECK(panel("Joints###animation.joints")->Pos.y < panel("Layers###animation.layers")->Pos.y);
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
        if (wanted("models")) models(paths, window);
    } catch (const std::runtime_error& e) {
        const std::string_view why = e.what();
        if (!why.contains("OpenGL") && !why.contains("GLFW")) throw;
        std::printf("skipped: %s\n", e.what());
        return failures ? 1 : 77;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    return failures ? 1 : 0;
}
