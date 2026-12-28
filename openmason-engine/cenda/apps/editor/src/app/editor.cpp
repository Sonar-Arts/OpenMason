#include "app/editor.hpp"

#include "app/ui.hpp"
#include "app/window.hpp"
#include "core/embedded.hpp"
#include "core/log.hpp"
#include "model/scaffold.hpp"
#include "view/viewport.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <map>

namespace mason::editor {

namespace {
fs::path projects_folder(const Preferences& p, const AppPaths& paths) {
    const std::string named = p.text(pref::kProjectsFolder);
    return named.empty() ? paths.projects() : from_utf8(named);
}
}  // namespace

Editor::Editor(const AppPaths& paths, const std::vector<fs::path>& plugins, Window* window)
    : paths_(paths), window_(window), preferences_(paths.config / "config.properties"), targets_(known_.targets),
      plugins_(known_, targets_, paths.plugin_settings()), keys_(known_.commands, preferences_),
      projects_(paths.config / "recent-projects.json", projects_folder(preferences_, paths)), workspaces_(preferences_),
      viewer_(std::make_shared<Viewer>(known_, targets_, session_, preferences_)),
      hub_(projects_, known_, dialog_,
           {[this](const fs::path& p) { open_path(p); },
            [this](const std::string& n, const fs::path& f, const ProjectTemplate& t, const std::string& g) { create_project(n, f, t, g); },
            [this] { in_hub_ = false; }}),
      preferences_window_({preferences_, known_, plugins_, keys_, dialog_, [this] { apply_look(); }, [this] { apply_general(); }}) {
    register_core();
    plugins_.set_services({[this](std::string_view text) {
                               status_ = text;
                               status_until_ = ImGui::GetTime() + 8;
                           },
                           [this]() -> Value {
                               if (!session_.is_open()) return {};
                               return Object{{"name", session_.file().name()}, {"path", to_utf8(session_.path())}, {"target", session_.target()}};
                           },
                           [this](std::string_view path) { return open_path(from_utf8(path)); }});
    plugins_.load(plugins);
    targets_.on_change = [this] {
        viewer_->refresh_files();
        const GameTarget* t = targets_.active();
        plugins_.event("targetChanged", Object{{"id", t ? Value(t->id) : Value()}});
    };
    viewer_->on_open = [this](const fs::path& p) { open_path(p); };
}

Editor::~Editor() {
    targets_.on_change = nullptr;
    plugins_.stopping();
    if (window_) {
        const Window::Size size = window_->size();
        preferences_.set(pref::kWindowWidth, size.width);
        preferences_.set(pref::kWindowHeight, size.height);
        preferences_.set(pref::kWindowMaximized, size.maximized);
    }
    preferences_.save();
}

void Editor::register_core() {
    for (const char* id : {"mason-spectrum-dark", "mason-spectrum-light"}) {
        known_.themes.add(kCoreId, Theme::from_json(*parse_json(*embedded_file(std::string("/themes/") + id + ".json"))));
    }
    ProjectTemplate blank;
    blank.id = "blank";
    blank.name = "Blank";
    blank.description = "An empty project.";
    known_.templates.add(kCoreId, std::move(blank));

    workspaces_.registry().add(kCoreId, {Viewer::kId, "Viewer", true, Viewer::kLayoutVersion, viewer_});
    workspaces_.open(Viewer::kId);

    int order = 0;
    const auto command = [&](const char* menu, const char* id, const char* title, const char* key, std::function<void()> run,
                             std::function<bool()> enabled = {}, bool separator = false, std::string_view context = kGlobalContext) {
        const KeyChord chord = *key ? *KeyChord::parse(key) : KeyChord{};
        known_.commands.add(kCoreId, {id, title, menu, std::string(context), chord, std::move(run), std::move(enabled)});
        known_.menu_entries.add(kCoreId, {id, menu, id, order += 10, separator});
    };
    const auto project = [this] { return session_.is_open(); };
    command("File", "project.new", "New Project...", "Ctrl+N", [this] {
        after_saving([this] {
            close_project();
            hub_.new_project();
        });
    });
    command("File", "project.open", "Open Project...", "Ctrl+Shift+O", [this] {
        dialog_.open_file("Open Project", projects_.base(), {std::string(kProjectExtension)}, [this](const fs::path& p) { open_path(p); });
    });
    command("File", "file.open", "Open File...", "Ctrl+O", [this] {
        std::vector<std::string> extensions{".omo", std::string(kProjectExtension)};
        for (const ModelContainer* c : std::as_const(known_.containers).all()) extensions.push_back(known_.file_types.find(c->id)->extension);
        dialog_.open_file("Open File", session_.is_open() ? session_.root() : projects_.base(), extensions, [this](const fs::path& p) { open_path(p); });
    });
    command("File", "project.save", "Save Project", "Ctrl+S", [this] { save_project(); }, project, true);
    command("File", "project.close", "Close Project", "", [this] { after_saving([this] { close_project(); }); }, {}, false);
    command("File", "editor.preferences", "Preferences...", "Ctrl+,", [this] { preferences_window_.open(); }, {}, true);
    command("File", "editor.quit", "Quit", "Ctrl+Q", [this] { ask_to_quit(); }, {}, true);
    const auto model = [this] { return viewer_->file().has_value(); };
    command("View", "viewer.frame", "Frame Model", "F", [this] { viewer_->frame_model(); }, model, false, Viewer::kId);
    command("View", "viewer.reset", "Reset View", "Key 268", [this] { viewer_->camera().reset(); }, {}, false, Viewer::kId);
    command("View", "viewer.grid", "Toggle Grid", "Ctrl+G", [this] { viewer_->options().grid ^= true; }, {}, false, Viewer::kId);
    command("View", "viewer.play", "Play / Pause", "Space", [this] { viewer_->toggle_play(); }, model, false, Viewer::kId);
    command("View", "layout.reset", "Reset Layout", "", [this] { workspaces_.reset_layout(workspaces_.active()); },
            [this] { return !in_hub_ && !workspaces_.active().empty(); }, true);
    command("Help", "editor.plugins", "Plugins...", "", [this] { preferences_window_.open("plugins"); });
    command("Help", "editor.about", "About Open Mason", "", [this] { about_ = true; });
}

void Editor::start() {
    apply_look();
    plugins_.event("started");
}

void Editor::apply_look() {
    const Theme* theme = known_.themes.find(preferences_.text(pref::kTheme));
    apply_theme(theme ? *theme : *known_.themes.all().front(), density_from(preferences_.text(pref::kDensity)));
}

void Editor::apply_general() {
    projects_.set_base(projects_folder(preferences_, paths_));
    if (window_) window_->set_vsync(preferences_.flag(pref::kVsync, true));
}

bool Editor::open_path(const fs::path& file) {
    if (lower(to_utf8(file.extension())) == kProjectExtension) {
        after_saving([this, file] { open_project(file); });
        return true;
    }
    in_hub_ = false;
    workspaces_.open(Viewer::kId);
    if (!viewer_->open(file)) return false;
    // The project remembers a model of its own; a game's container is only looked at.
    if (session_.is_open() && viewer_->file()->type() == "omo") session_.mark_dirty();
    plugins_.event("fileOpened", Object{{"path", to_utf8(file)}, {"type", viewer_->file()->type()}});
    return true;
}

bool Editor::open_project(const fs::path& file) {
    std::string error;
    if (!session_.open(file, targets_.legacy_id(), &error)) {
        log_error("Project {} not opened: {}", to_utf8(file), error);
        hub_.set_error(to_utf8(file.filename()) + ": " + error);
        return false;
    }
    hub_.set_error({});
    targets_.project_opened(session_.target());
    if (targets_.missing()) log_warning("The project is for \"{}\", a game no installed plugin brings", session_.target());
    projects_.opened(session_.path(), session_.file().name());
    const CameraState camera = session_.file().camera();
    viewer_->camera().set(camera.distance, camera.pitch, camera.yaw, camera.fov);
    viewer_->camera().set_target({});
    const ViewportState view = session_.file().viewport();
    viewer_->options().grid = view.grid;
    viewer_->options().unrendered = view.unrendered;
    viewer_->close();
    viewer_->refresh_files();
    in_hub_ = false;
    workspaces_.open(Viewer::kId);
    log_info("Opened project {}", session_.file().name());
    if (const fs::path model = session_.resolve(session_.file().model()); !model.empty()) viewer_->open(model);
    plugins_.event("projectOpened", Object{{"name", session_.file().name()}, {"path", to_utf8(session_.path())}, {"target", session_.target()}});
    return true;
}

void Editor::create_project(const std::string& name, const fs::path& folder, const ProjectTemplate& t, const std::string& target) {
    ProjectSession fresh;
    fresh.set_target(target);
    std::string error;
    const fs::path file = folder / from_utf8(safe_file_name(name) + std::string(kProjectExtension));
    if (!fresh.save_as(file, name, &error)) {
        hub_.set_error("Project not created: " + error);
        return;
    }
    const fs::path model = scaffold(t, folder, targets_, known_);
    if (!model.empty()) {
        fresh.file().set_model(fresh.relative(model), to_utf8(model.stem()));
        fresh.save(&error);
    }
    open_project(file);
}

void Editor::close_project() {
    if (session_.is_open()) plugins_.event("projectClosed", Object{{"path", to_utf8(session_.path())}});
    session_.close();
    viewer_->close();
    targets_.project_closed();
    projects_.refresh();
    in_hub_ = true;
}

void Editor::capture() {
    const Camera& c = viewer_->camera();
    session_.file().set_camera({session_.file().camera().mode, c.distance(), c.pitch(), c.yaw(), c.fov()});
    ViewportState view = session_.file().viewport();
    view.grid = viewer_->options().grid;
    view.unrendered = viewer_->options().unrendered;
    session_.file().set_viewport(view);
    if (const auto& file = viewer_->file(); file && file->type() == "omo") {
        session_.file().set_model(session_.relative(file->path()), to_utf8(file->path().stem()));
    }
}

bool Editor::save_project() {
    if (!session_.is_open()) return false;
    capture();
    std::string error;
    if (!session_.save(&error)) {
        log_error("Project not saved: {}", error);
        save_error_ = error;
        return false;
    }
    save_error_.clear();
    status_ = "Saved " + session_.file().name();
    status_until_ = ImGui::GetCurrentContext() ? ImGui::GetTime() + 4 : 0;
    return true;
}

void Editor::after_saving(std::function<void()> then) {
    if (!session_.dirty()) return then();
    then_ = std::move(then);
    save_error_.clear();
    ask_save_ = true;
}

void Editor::ask_to_quit() {
    after_saving([this] { quit_ = true; });
}

void Editor::title() {
    std::string t = "Open Mason";
    if (session_.is_open()) t = session_.file().name() + (session_.dirty() ? "* - " : " - ") + t;
    if (t == title_) return;
    title_ = t;
    if (window_) window_->set_title(t);
}

void Editor::draw(float seconds) {
    title();
    const std::string context = in_hub_ ? "" : workspaces_.active();
    if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) keys_.dispatch(pressed_key(), context);

    const ImGuiViewport* v = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(v->WorkPos);
    ImGui::SetNextWindowSize(v->WorkSize);
    ImGui::SetNextWindowViewport(v->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("###shell", nullptr,
                 ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    draw_menus();
    if (in_hub_) {
        hub_.draw();
    } else {
        const float status = ImGui::GetTextLineHeightWithSpacing();
        ImGui::BeginChild("##main", {0, -status}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        workspaces_.draw(seconds);
        ImGui::EndChild();
        draw_status();
        dialog_.draw();
    }
    draw_dialogs();
    ImGui::End();
    preferences_window_.draw();
}

void Editor::draw_menus() {
    if (!ImGui::BeginMenuBar()) return;
    // The editor's own menus in their order, then those only plugins fill.
    std::vector<std::string> menus{"File", "View", "Tools", "Help"};
    std::map<std::string, std::vector<const MenuEntry*>> of;
    for (const MenuEntry* e : std::as_const(known_.menu_entries).all()) {
        of[e->menu].push_back(e);
        if (std::ranges::find(menus, e->menu) == menus.end()) menus.insert(menus.end() - 1, e->menu);
    }
    for (const std::string& menu : menus) {
        auto& entries = of[menu];
        if (entries.empty() || !ImGui::BeginMenu(menu.c_str())) continue;
        std::ranges::stable_sort(entries, {}, &MenuEntry::order);
        for (const MenuEntry* e : entries) {
            const Command* c = known_.commands.find(e->command);
            if (!c) continue;
            if (e->separator) ImGui::Separator();
            const bool here = c->context == kGlobalContext || (!in_hub_ && c->context == workspaces_.active());
            if (ImGui::MenuItem(c->title.c_str(), keys_.label_of(c->id).c_str(), false, here && (!c->enabled || c->enabled()))) keys_.run(c->id);
        }
        if (menu == "View") {
            ImGui::Separator();
            for (const WorkspaceInfo* w : workspaces_.registry().all()) {
                if (ImGui::MenuItem(w->title.c_str(), nullptr, workspaces_.is_open(w->id))) {
                    if (workspaces_.is_open(w->id)) workspaces_.close(w->id);
                    else in_hub_ = false, workspaces_.open(w->id);
                }
            }
        }
        ImGui::EndMenu();
    }
    ImGui::EndMenuBar();
}

void Editor::draw_status() {
    const GameTarget* t = targets_.active();
    std::string left = ImGui::GetTime() < status_until_ ? status_ : session_.is_open() ? session_.file().name() : "No project";
    ImGui::TextDisabled("%s", left.c_str());
    std::string right = t ? t->name : targets_.missing() ? "No plugin for " + session_.target() : "No game";
    if (t) {
        using Origin = ResourceRoot::Origin;
        const Origin o = targets_.place(*t).origin;
        if (o == Origin::packaged) right += " (the plugin's copy, read only)";
        if (o == Origin::none) right += " (resources not found)";
    }
    ImGui::SameLine(std::max(0.f, ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(right.c_str()).x));
    if (targets_.missing()) ImGui::TextColored(tone(Tone::warning), "%s", right.c_str());
    else ImGui::TextDisabled("%s", right.c_str());
    if (t) help(to_utf8(targets_.place(*t).tree));
}

void Editor::draw_dialogs() {
    const float em = ImGui::GetFontSize();
    if (std::exchange(ask_save_, false)) ImGui::OpenPopup("Unsaved Changes");
    if (std::exchange(about_, false)) ImGui::OpenPopup("About Open Mason");
    if (begin_dialog("Unsaved Changes", 440)) {
        ImGui::TextWrapped("%s has changes that are not saved.", session_.file().name().c_str());
        if (!save_error_.empty()) toned_text(Tone::error, save_error_);
        ImGui::Spacing();
        const auto go_on = [&] {
            ImGui::CloseCurrentPopup();
            if (const auto then = std::exchange(then_, nullptr)) then();
        };
        if ((primary_button("Save", {em * 7, 0}) || dialog_confirmed()) && save_project()) go_on();
        ImGui::SameLine();
        if (ImGui::Button("Don't Save", {em * 7, 0})) go_on();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em * 7, 0}) || dialog_cancelled()) {
            then_ = nullptr;
            ImGui::CloseCurrentPopup();
        }
        end_dialog();
    }
    if (begin_dialog("About Open Mason", 380)) {
        ImGui::TextUnformatted("Open Mason");
        hint("The C++ editor, on the engine's native core.");
        hint("Plugin API " + kPluginApi.text());
        if (ImGui::Button("Close", {em * 7, 0}) || dialog_cancelled() || dialog_confirmed()) ImGui::CloseCurrentPopup();
        end_dialog();
    }
}

}  // namespace mason::editor
