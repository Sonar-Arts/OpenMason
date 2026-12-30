#include "app/editor.hpp"

#include "app/agent/agents.hpp"
#include "app/cards.hpp"
#include "app/ui.hpp"
#include "app/uidoc/ui_thumbnails.hpp"
#include "app/window.hpp"
#include "core/embedded.hpp"
#include "core/log.hpp"
#include "model/scaffold.hpp"
#include "view/gl.hpp"
#include "view/viewport.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <map>
#include <utility>

namespace mason::editor {

namespace {
fs::path projects_folder(const Preferences& p, const AppPaths& paths) {
    const std::string named = p.text(pref::kProjectsFolder);
    return named.empty() ? paths.projects() : from_utf8(named);
}
}  // namespace

// The session of every workspace goes into the project before it is written.
class Editor::OpenProject final : public Savable {
public:
    explicit OpenProject(Editor& editor) : e_(editor) {}
    std::string title() const override { return e_.session_.file().name(); }
    std::string_view type() const override { return "omp"; }
    fs::path path() const override { return e_.session_.path(); }
    bool unsaved() const override { return e_.session_.dirty(); }
    SaveResult save(bool over, std::string* error) override {
        capture();
        const SaveResult r = e_.session_.save(over, error);
        if (r == SaveResult::saved) e_.recorded_session_ = e_.session_.file().session();
        return r;
    }
    SaveResult save_as(const fs::path& file, std::string* error) override {
        capture();
        const bool fresh = !e_.session_.is_open();
        if (!e_.session_.save_as(file, to_utf8(file.stem()), error)) return SaveResult::failed;
        if (fresh) e_.targets_.project_opened(e_.session_.target());
        e_.recorded_session_ = e_.session_.file().session();
        e_.projects_.opened(e_.session_.path(), title());
        e_.browser_.refresh();
        return SaveResult::saved;
    }

private:
    void capture() {
        e_.save_scenes();
        e_.save_ui_documents();
        for (const WorkspaceInfo* w : e_.workspaces_.registry().all()) w->workspace->save_session(e_.session_);
        e_.workspaces_.save_session(e_.session_.file());
    }
    Editor& e_;
};

Editor::Editor(const AppPaths& paths, const std::vector<fs::path>& plugins, Window* window)
    : paths_(paths), window_(window), preferences_(paths.config / "config.properties"), targets_(known_.targets),
      plugins_(known_, targets_, paths.plugin_settings()), keys_(known_.commands, preferences_),
      projects_(paths.config / "recent-projects.json", projects_folder(preferences_, paths)),
      project_(std::make_shared<OpenProject>(*this)),
      saving_(dialog_, known_, [this](std::string_view type) { return type == "omsc" ? scene_folder() : type == "omui" ? uis_->folder() : folder(); }),
      browser_(known_, targets_, session_, preferences_,
               {[this](const Asset& a) { workspaces_.in_use() == Viewer::kId ? look_at(a.path) : open_path(a.path); }, [this](std::string_view type) { return opens(type); },
                [this](const fs::path& p) {
                    for (const auto& s : assets_->documents()) {
                        if (s->path() == p) static_cast<Document&>(*s).lose_file();
                    }
                    for (const WorkspaceInfo* w : workspaces_.registry().all()) {
                        for (const DocumentSet* d : w->workspace->document_sets()) {
                            if (Document* open = d->find(p)) open->lose_file();
                        }
                    }
                },
                [this] { keys_.run("model.new"); }}),
      workspaces_(preferences_, paths.java_layouts), viewer_(std::make_shared<Viewer>(known_, targets_, session_, preferences_, browser_)),
      models_(std::make_shared<MeshWorkspace>(session_, preferences_, saving_, browser_)),
      import_(dialog_, [this] { return session_.is_open() ? session_.root() : fs::path(); }),
      characters_(std::make_shared<CharacterWorkspace>(known_, session_, saving_)),
      graphs_(std::make_shared<GraphWorkspace>(known_, targets_, session_, preferences_, saving_)),
      animations_(std::make_shared<AnimationWorkspace>(known_, targets_, session_, saving_)),
      textures_(std::make_shared<TextureWorkspace>(preferences_, saving_, dialog_)),
      particles_(std::make_shared<FxWorkspace>(known_, targets_, saving_, dialog_, [this] { return folder(); })),
      uis_(std::make_shared<UiWorkspace>(
          saving_, dialog_,
          uidoc::StageGame{[this] { return game_uis_.now()->look(); }, [this](const uidoc::author::Archive& d) { return game_uis_.now()->fixture(d); }},
          [this] { return session_.is_open() ? session_.root() : fs::path(); }, [this] { return &game_uis_.now()->game(); }, uidoc::Recovery::folder_in(paths_.data))),
      assets_(std::make_unique<AssetEditors>(known_, targets_, saving_, dialog_, around_assets())),
      faces_(*models_, *textures_, saving_, [this] { open_textures(); }),
      hub_(projects_, known_, dialog_,
           {[this](const fs::path& p) { open_path(p); },
            [this](const std::string& n, const fs::path& f, const ProjectTemplate& t, const std::string& g) { create_project(n, f, t, g); },
            [this](const fs::path& f) {
                preferences_.set(pref::kProjectsFolder, to_utf8(f));
                preferences_.save();
                apply_general();
            },
            [this] { preferences_window_.open(); }}),
      preferences_window_({preferences_, known_, plugins_, targets_, workspaces_.registry(), keys_, dialog_, paths.projects(), plugins, [this] { apply_look(); }, [this] { apply_general(); }}) {
    register_core();
    plugins_.set_services({[this](std::string_view text) { say(std::string(text)); },
                           [this]() -> Value {
                               if (!session_.is_open()) return {};
                               return Object{{"name", session_.file().name()}, {"path", to_utf8(session_.path())}, {"target", session_.target()}};
                           },
                           [this](std::string_view path) { return open_path(from_utf8(path)); },
                           [this]() -> Value {
                               const paint::TextureDocument* const t = textures_->active();
                               if (!t) return {};
                               return Object{{"path", to_utf8(t->path())}, {"name", t->title()}, {"width", t->width()}, {"height", t->height()}};
                           }});
    plugins_.load(plugins);
    // A game's containers have models to look at, until a workspace comes that edits them.
    for (const ModelContainer* c : std::as_const(known_.containers).all()) {
        if (!workspaces_.openers().find(c->id)) workspaces_.openers().add(kCoreId, {c->id, Viewer::kId});
    }
    assets_->start();
    register_asset_commands();
    targets_.on_change = [this] {
        browser_.refresh();
        assets_->game_changed();
        game_uis_.forget();
        uis_->game_changed();
        const GameTarget* t = targets_.active();
        plugins_.event("targetChanged", Object{{"id", t ? Value(t->id) : Value()}});
    };
    viewer_->on_drop = [this](const fs::path& p) { look_at(p); };
    viewer_->takes = [this](std::string_view type) { return opens(type); };
    models_->on_drop = [this](const fs::path& p) { open_path(p); };
    models_->takes = viewer_->takes;
    models_->on_open = [this] { keys_.run("file.open"); };
    models_->key_of = [this](const char* command) { return keys_.label_of(command); };
    models_->pick_picture = [this](const std::vector<std::string>& extensions, FileDialog::Chosen chosen) {
        dialog_.open_file("Texture", folder(), extensions, std::move(chosen));
    };
    models_->pick_model = [this](std::function<void(const fs::path&, ModelAsset)> chosen) {
        dialog_.open_file("Attachable Model", folder(), model_extensions(), [this, chosen = std::move(chosen)](const fs::path& p) {
            try {
                const auto bytes = read_file(p);
                if (!bytes) throw std::runtime_error("cannot be read");
                chosen(p, ModelFile::open(p, *bytes, known_).model({}, {}));
            } catch (const std::exception& e) {
                say(to_utf8(p.filename()) + ": " + e.what());
            }
        });
    };
    models_->say = [this](const std::string& text) { say(text); };
    SceneViewer& scenes = models_->scenes();
    scenes.key_of = models_->key_of;
    scenes.say = models_->say;
    scenes.on_edit = [this](const fs::path& omo) { open_path(omo); };
    scenes.on_add = [this] { dialog_.open_file("Add Model", folder(), {std::string(MeshDocument::kExtension)}, [this](const fs::path& p) { models_->scenes().place(p, {}); }); };
    import_.on_done = [this](const Imported& made, const fs::path&, std::string* error) {
        in_hub_ = false;
        workspaces_.open(MeshWorkspace::kId);
        return models_->create(made.name, made.omo, true, error);
    };
    import_.say = [this](const std::string& text) {
        say(text);
        browser_.refresh();  // the clips it wrote
    };
    characters_->on_new = [this] { new_character(); };
    const auto header = [this](const char* title, std::string_view extension) {
        return HeaderActions{[this](const char* command) { keys_.run(command); },
                             [this, title, extension] { dialog_.open_file(title, folder(), {std::string(extension)}, [this](const fs::path& p) { open_path(p); }); }};
    };
    characters_->header_actions = header("Open Character", CharacterDocument::kExtension);
    graphs_->header_actions = header("Open Animation Graph", GraphDocument::kExtension);
    animations_->header_actions = header("Open Animation", AnimationDocument::kExtension);
    particles_->header_actions = header("Open FX", fx::FxDocument::kExtension);
    particles_->open_path = [this](const fs::path& p) { return open_path(p); };
    const auto pick_model = [this](std::string title, std::function<void(const fs::path&)> chosen) {
        auto extensions = model_extensions();
        extensions.emplace_back(CharacterDocument::kExtension);
        dialog_.open_file(std::move(title), folder(), std::move(extensions), std::move(chosen));
    };
    const auto pick_clip = [this](std::function<void(const fs::path&)> chosen) {
        dialog_.open_file("Animation", folder(), {std::string(AnimationDocument::kExtension)}, std::move(chosen));
    };
    graphs_->pick_character = [pick_model](GraphWorkspace::Chosen chosen) { pick_model("Character or Model", std::move(chosen)); };
    graphs_->pick_clip = pick_clip;
    animations_->on_new = [this](AnimationWorkspace::For what) {
        if (what == AnimationWorkspace::For::model) new_animation("New Animation for a Model", model_extensions());
        else new_animation("New Animation for a Character", {std::string(CharacterDocument::kExtension)});
    };
    animations_->pick_model = [pick_model](AnimationWorkspace::Chosen chosen) { pick_model("Choose Its Model", std::move(chosen)); };
    animations_->pick_character = [this](AnimationWorkspace::Chosen chosen) {
        dialog_.open_file("Source Character", folder(), {std::string(CharacterDocument::kExtension)}, std::move(chosen));
    };
    animations_->pick_clip = pick_clip;
    animations_->say = [this](const std::string& text) { say(text); };
    textures_->say = models_->say;
    textures_->key_of = models_->key_of;
    textures_->run = [this](const char* command) { keys_.run(command); };
    textures_->folder = [this] { return folder(); };
    textures_->on_home = [this] { keys_.run("project.close"); };
    textures_->on_quit = [this] { ask_to_quit(); };
    textures_->on_about = [this] { about_ = true, about_what_ = "Texture Creator"; };
    textures_->plugin_entries = [this] { return texture_entries(); };
    wire_ui_documents();
    saving_.on_saved = [this](const Savable& s) {
        std::string left_out;
        if (s.type() == "omp" && !not_saved_.empty()) {
            for (const std::string& line : not_saved_) left_out += (left_out.empty() ? " - but " + std::to_string(not_saved_.size()) + " UI document(s) were NOT saved: " : "; ") + line;
        }
        say("Saved " + s.title() + left_out);
        browser_.refresh();
        if (s.type() == "omt") {
            if (const std::string problem = uis_->shared().texture_saved(s.path()); !problem.empty()) say(problem);
        }
        assets_->saved(s);
        if (s.type() == "omui") uis_->open_documents().project().entries(true);
        if (s.type() == "omo") models_->scenes().model_saved(s.path());
    };
    saving_.hold = [this](const Savable& s, std::function<void()> go_on) { return assets_->hold(s, std::move(go_on)); };
    saving_.on_left_out = [this](const std::string& titles) { say("Not saved: " + titles); };
    saving_.starts_at = [this](const Savable& s) { return assets_->starts_at(s); };
    workspaces_.before_close = [this](const WorkspaceInfo& w, std::function<void()> close) {
        std::vector<std::shared_ptr<Savable>> unsaved;
        for (const DocumentSet* d : w.workspace->document_sets()) std::ranges::copy(d->unsaved(), std::back_inserter(unsaved));
        saving_.before_closing(unsaved, [closing = w.workspace, close = std::move(close)] {
            closing->close_documents();
            close();
        });
    };
    workspaces_.on_change = [this] { session_changed(); };
    agents_ = std::make_unique<Agents>(*this);
}

Editor::~Editor() {
    agents_.reset();
    if (home_icon_) glDeleteTextures(1, &home_icon_);
    if (logo_) glDeleteTextures(1, &logo_);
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
    blank.id = "blank-template";
    blank.name = "Blank Template";
    blank.description = "Start with a blank project. Access all Open Mason tools and create whatever you need.";
    blank.facts = {{"Tools", "All"}};
    known_.templates.add(kCoreId, std::move(blank));
    known_.add_core_file_types();

    // In the order and with the words of the Java editor's tabs. It had no viewer.
    const auto add_workspace = [&](const char* id, const char* title, bool closable, int version, std::shared_ptr<Workspace> what, const char* session,
                               const char* description, const char* file_type) {
        workspaces_.registry().add(kCoreId, {id, title, closable, version, std::move(what), description, session});
        if (*file_type) workspaces_.openers().add(kCoreId, {file_type, id});
    };
    add_workspace(MeshWorkspace::kId, "Scene", false, MeshWorkspace::kLayoutVersion, models_, "MODELING", "Models, textures and scenes", "omo");
    workspaces_.openers().add(kCoreId, {"omsc", MeshWorkspace::kId});
    add_workspace(UiWorkspace::kId, "UI", false, UiWorkspace::kLayoutVersion, uis_, "UI", "Game UI screens and components", "omui");
    workspaces_.openers().add(kCoreId, {"sbui", UiWorkspace::kId});
    add_workspace(TextureWorkspace::kId, "Texture", true, TextureWorkspace::kLayoutVersion, textures_, "TEXTURE",
              "Texture Editor: paint .omt textures and per-face model textures", "omt");
    add_workspace(AnimationWorkspace::kId, "Animation", true, AnimationWorkspace::kLayoutVersion, animations_, "ANIMATION",
              "Animation: author .omanim clips - layers, IK control rig, notifies, curves, retargeting", "omanim");
    add_workspace(CharacterWorkspace::kId, "Character", true, CharacterWorkspace::kLayoutVersion, characters_, "CHARACTER",
              "Character: characterize a model into an .omchar (roles, reference pose, chains, sockets, metrics)", "omchar");
    add_workspace(GraphWorkspace::kId, "Animation Graph", true, GraphWorkspace::kLayoutVersion, graphs_, "ANIMGRAPH",
              "Animation Graph: state machines, blend spaces and layers with a live preview and debugger", "omanimgraph");
    add_workspace(FxWorkspace::kId, "Particles", true, FxWorkspace::kLayoutVersion, particles_, "PARTICLES",
              "FX Editor: author .omfx FX systems (emitters, module stacks, graphs) with a live preview", "omfx");
    add_workspace(Viewer::kId, "Viewer", true, Viewer::kLayoutVersion, viewer_, "", "Viewer: look at the project's models and the game's", "");
    workspaces_.open(Viewer::kId);
    workspaces_.open(UiWorkspace::kId);
    workspaces_.open(MeshWorkspace::kId);

    register_model_commands();
    register_texture_commands();
    register_ui_commands();

    // Commands have keys, and names in the preferences. The menus are pieces of their own, the Java editor's: most commands are in none.
    known_.menu_entries.add(kCoreId, {"core.file", "File", "", 0, false, [this] { draw_file_menu(); }});
    known_.menu_entries.add(kCoreId, {"core.edit", "Edit", "", 0, false, [this] { draw_edit_menu(); }});
    known_.menu_entries.add(kCoreId, {"core.view", "View", "", 0, false, [this] { draw_view_menu(); }});
    const auto command = [&](const char* category, const char* id, const char* title, const char* key, std::function<void()> run,
                             std::function<bool()> enabled = {}, std::string_view context = kGlobalContext) {
        known_.commands.add(kCoreId, {id, title, category, std::string(context), *key ? *KeyChord::parse(key) : KeyChord{}, std::move(run), std::move(enabled)});
    };
    const auto file = [&](const char* id, const char* title, const char* key, std::function<void()> run, std::function<bool()> enabled = {}) {
        command("File", id, title, key, std::move(run), std::move(enabled));
    };
    file("model.new", "New Model", "", [this] {
        in_hub_ = false;
        workspaces_.open(MeshWorkspace::kId);
        models_->create();
    });
    file("project.new", "New Project...", "Ctrl+N", [this] {
        after_saving([this] {
            close_project();
            hub_.new_project();
        }, SaveFlow::Leaving::for_the_hub);
    });
    file("project.open", "Open Project...", "Ctrl+Shift+O", [this] {
        dialog_.open_file("Open Project", projects_.base(), {std::string(kProjectExtension)}, [this](const fs::path& p) { open_path(p); });
    });
    file("file.open", "Open File...", "Ctrl+O", [this] {
        std::vector<std::string> extensions{std::string(kProjectExtension)};
        for (const FileType* t : std::as_const(known_.file_types).all()) {
            if (opens(t->id)) extensions.push_back(t->extension);
        }
        dialog_.open_file("Open File", folder(), extensions, [this](const fs::path& p) { open_path(p); });
    });
    file("model.import", "Import Model...", "", [this] { import_.start(folder()); });
    file("file.save", "Save", "Ctrl+S", [this] {
        // Asked for by itself, a scene without a file is saved where somebody says; only with everything else it finds a place of its own.
        if (document() && document()->type() == "omui") uis_->save_active();
        else if (const auto what = active(); what->path().empty()) saving_.save_as(what);
        else saving_.save({what});
    }, [this] { return active() != nullptr; });
    file("file.save_as", "Save As...", "Ctrl+Shift+S", [this] {
        if (document() && document()->type() == "omui") uis_->save_active_as();
        else saving_.save_as(active());
    }, [this] { return active() != nullptr; });
    file("file.save_all", "Save All", "Ctrl+Alt+S", [this] {
        const std::string refused = uis_->flush();
        auto all = all_open();
        std::erase_if(all, [](const auto& s) { return !s->unsaved(); });
        saving_.save(std::move(all));
        if (!refused.empty()) say("Not saved: " + refused);
    }, [this] { return uis_->any_unsaved() || std::ranges::any_of(all_open(), &Savable::unsaved); });
    file("scene.new", "New Scene", "", [this] {
        in_hub_ = false;
        workspaces_.open(MeshWorkspace::kId);
        models_->scenes().create();
        models_->bring_forward(MeshWorkspace::Center::scene);
    });
    file("scene.open", "Open Scene...", "", [this] {
        dialog_.open_file("Open Scene", scene_folder(), {std::string(SceneDocument::kExtension)}, [this](const fs::path& p) { open_path(p); });
    });
    const auto scene = [this]() -> std::shared_ptr<Savable> {
        const DocumentSet& all = models_->scenes().documents();
        const auto it = std::ranges::find(all.all(), all.active(), &std::shared_ptr<Document>::get);
        return it == all.all().end() ? nullptr : *it;
    };
    file("scene.save", "Save Scene", "", [this, scene] {
        if (const auto s = scene(); s->path().empty()) saving_.save_as(s);
        else saving_.save({s});
    }, [scene] { return scene() && scene()->unsaved(); });
    file("scene.save_as", "Save Scene As...", "", [this, scene] { saving_.save_as(scene()); }, [scene] { return scene() != nullptr; });
    file("project.save", "Save Project", "", [this] { saving_.save({project_}); }, [this] { return session_.is_open(); });
    file("project.save_as", "Save Project As...", "", [this] { saving_.save_as(project_); });
    file("project.close", "Close Project", "", [this] { after_saving([this] { close_project(); }, SaveFlow::Leaving::for_the_hub); });
    file("editor.quit", "Exit", "Ctrl+Q", [this] { ask_to_quit(); });
    const auto can = [this](bool (History::*question)() const) {
        return [this, question] {
            const Document* d = document();
            return d && !(d == uis_->documents()->active() && uis_->previewing()) && !ImGui::IsAnyMouseDown() && !(d == models_->active() && models_->working()) && (d->history().*question)();  // not in the middle of a drag
        };
    };
    command("Edit", "edit.undo", "Undo", "Ctrl+Z", [this] { document()->history().undo(); }, can(&History::can_undo));
    command("Edit", "edit.redo", "Redo", "Ctrl+Y", [this] { document()->history().redo(); }, can(&History::can_redo));
    command("Edit", "editor.preferences", "Preferences...", "Ctrl+,", [this] { preferences_window_.open(); });
    const auto model = [this] { return viewer_->file().has_value(); };
    command("View", "viewer.frame", "Frame Model", "F", [this] { viewer_->frame_model(); }, model, Viewer::kId);
    command("View", "viewer.reset", "Reset View", "Key 268", [this] { viewer_->camera().reset(); }, {}, Viewer::kId);
    command("View", "viewer.walk", "Orbit / First-Person Camera", "Numpad 5", [this] {
        Camera& camera = viewer_->camera();
        camera.set_mode(camera.mode() == Camera::Mode::walk ? Camera::Mode::orbit : Camera::Mode::walk);
        session_.mark_dirty();
    }, {}, Viewer::kId);
    command("View", "viewer.grid", "Toggle Grid", "Ctrl+G", [this] { viewer_->options().grid ^= true; }, {}, Viewer::kId);
    command("View", "viewer.play", "Play / Pause", "Space", [this] { viewer_->toggle_play(); }, model, Viewer::kId);
    command("View", "character.frame", "Frame Character", "F", [this] { characters_->frame(); }, [this] { return characters_->active() != nullptr; },
            CharacterWorkspace::kId);
    const auto graph = [this] { return graphs_->active() != nullptr; };
    command("View", "graph.frame", "Frame Graph", "F", [this] { graphs_->frame(); }, graph, GraphWorkspace::kId);
    command("View", "graph.play", "Play / Pause Preview", "Space", [this] { graphs_->toggle_play(); }, graph, GraphWorkspace::kId);
    const auto animation = [this] { return animations_->active() != nullptr; };
    const auto in_animation = [&](const char* id, const char* title, const char* key, std::function<void()> run) {
        command("View", id, title, key, std::move(run), animation, AnimationWorkspace::kId);
    };
    in_animation("animation.frame", "Frame Animation", "F", [this] { animations_->frame(); });
    in_animation("animation.play", "Play / Pause Animation", "Space", [this] { animations_->toggle_play(); });
    in_animation("animation.back", "One Frame Back", "Key 263", [this] { animations_->step(-1); });
    in_animation("animation.forward", "One Frame Forward", "Key 262", [this] { animations_->step(1); });
    in_animation("animation.key", "Key Chosen Joint", "K", [this] { animations_->key_joint(); });
    in_animation("animation.delete", "Delete Chosen Keys", "Del", [this] { animations_->remove_chosen(); });
    command("View", "layout.reset", "Reset Layout", "", [this] { workspaces_.reset_layout(workspaces_.active()); },
            [this] { return !in_hub_ && !workspaces_.active().empty(); });
    command("View", "layout.java", "Load Layout from Java Editor", "", [this] {
        const WorkspaceInfo* const w = workspaces_.registry().find(workspaces_.active());
        say(workspaces_.load_java_layout(w->id) ? w->title + " arranged as in the Java editor" : "The Java editor has no layout for " + w->title);
    }, [this] {
        const WorkspaceInfo* const w = in_hub_ ? nullptr : workspaces_.registry().find(workspaces_.active());
        return w && !w->workspace->java_panels().empty();
    });
    command("Tools", "character.new", "New Character from Model...", "", [this] { new_character(); });
    command("Tools", "animation.new", "New Animation...", "", [this] {
        auto extensions = model_extensions();
        extensions.emplace_back(CharacterDocument::kExtension);
        new_animation("New Animation for a Model or Character", std::move(extensions));
    });
    command("Tools", "graph.new", "New Animation Graph", "", [this] {
        in_hub_ = false;
        workspaces_.open(GraphWorkspace::kId);
        graphs_->create();
    });
    command("Help", "editor.plugins", "Plugins...", "", [this] { preferences_window_.open("plugins"); });
    command("Help", "editor.about", "About Open Mason", "", [this] { about_ = true, about_what_ = "Model Editor"; });

    // What the Tools menu opens, by the names it had there. The viewer is not in the Java editor, but once closed nothing else brings it back.
    int order = 0;
    for (const auto& [id, title, workspace] : std::initializer_list<std::array<const char*, 3>>{
             {"texture.open", "Texture Editor", TextureWorkspace::kId},
             {"animation.open", "Animation Editor", AnimationWorkspace::kId},
             {"scripting.open", "Scripting Editor", ""},  // a window, not a workspace
             {"ui.open_editor", "UI Editor", UiWorkspace::kId},
             {"particles.open", "Particle Editor", FxWorkspace::kId},
             {"character.open", "Character Editor", CharacterWorkspace::kId},
             {"graph.open", "Animation Graph Editor", GraphWorkspace::kId},
             {"viewer.open", "Viewer", Viewer::kId}}) {
        command("Tools", id, title, "", [this, workspace] {
            if (!*workspace) return agents_->show_scripting();
            in_hub_ = false;
            workspaces_.open(workspace);
            if (workspace == std::string_view(TextureWorkspace::kId)) textures_->ensure();
        });
        known_.menu_entries.add(kCoreId, {id, "Tools", id, order += 10});
    }
}

fs::path Editor::folder() const { return session_.is_open() ? session_.root() : projects_.base(); }

fs::path Editor::scene_folder() const {
    if (!session_.is_open()) return folder();
    const fs::path scenes = session_.root() / "Scenes";
    std::error_code ec;
    fs::create_directories(scenes, ec);
    return ec ? folder() : scenes;
}

void Editor::save_scenes() {
    if (!session_.is_open()) return;
    for (const auto& s : models_->scenes().documents().all()) {
        if (!s->unsaved()) continue;
        std::string error;
        if (s->save(false, &error) == SaveResult::saved) continue;
        say(s->title() + " is not saved: " + error);
        log_warning("{} is not saved with the project: {}", s->title(), error);
    }
}

std::vector<std::string> Editor::model_extensions() const {
    std::vector<std::string> out;
    for (const FileType* t : known_.file_types.all()) {
        if (ModelFile::can_open(from_utf8("model" + t->extension), known_)) out.push_back(t->extension);
    }
    return out;
}

// Groups, names and keys are the Java editor's (ViewportKeybindActions), with what it did not have after them. Only snapping has another
// key: Ctrl+Shift+S saves under another name here.
void Editor::register_model_commands() {
    const auto open = [this] { return !in_hub_ && workspaces_.in_use() == MeshWorkspace::kId && models_->active() != nullptr; };
    const auto add = [&](const char* category, const char* id, const char* title, const char* key, std::function<void()> run) {
        known_.commands.add(kCoreId, {id, title, category, MeshWorkspace::kId, *key ? *KeyChord::parse(key) : KeyChord{}, std::move(run), open});
    };
    MeshWorkspace* const m = models_.get();
    using Tool = MeshWorkspace::Tool;
    add("Display", "model.gizmo", "Toggle Transform Gizmo", "Ctrl+T", [m] { m->toggle_gizmo(); });
    add("Display", "model.grid", "Show Grid", "Ctrl+G", [m] { m->options().grid ^= true; });
    add("Display", "model.axes", "Show Axes", "Ctrl+Shift+A", [m] { m->options().axes ^= true; });
    add("Display", "model.unrendered", "Unrendered Mode", "Ctrl+W", [m] { m->options().unrendered ^= true; });
    add("Navigation", "model.reset", "Reset View", "Ctrl+R", [m] { m->reset_view(); });
    add("Navigation", "model.frame", "Fit to View", "Ctrl+F", [m] { m->fit(); });
    add("Navigation", "model.mode", "Cycle Edit Mode", "Tab", [m] { m->next_mode(); });
    add("Navigation", "model.walk", "Toggle Camera Mode", "Numpad 5", [m] { m->toggle_walk(); });
    add("Editing", "model.grab", "Grab Selection", "G", [m] { m->start(Tool::grab); });
    add("Editing", "model.scale", "Scale Selection", "S", [m] { m->start(Tool::scale); });
    add("Editing", "model.box", "Box Select", "B", [m] { m->start_box(); });
    add("Editing", "model.snap", "Toggle Grid Snapping", "Shift+S", [m] { m->toggle_snap(); });
    add("Editing", "model.all", "Select All", "Ctrl+A", [m] { m->choose_all(); });
    add("Editing", "model.loop", "Select Loop", "L", [m] { m->choose_loop(false); });
    add("Editing", "model.ring", "Select Ring", "Shift+L", [m] { m->choose_loop(true); });
    add("Editing", "model.delete", "Delete Faces or Parts", "X", [m] { m->delete_chosen(); });
    add("Editing", "model.paint", "Weight Paint Mode", "Ctrl+Shift+P", [m] { m->toggle_brush(); });
    add("Mesh Tools", "model.split", "Subdivide Edge", "Ctrl+E", [m] { m->split_chosen_edges(); });
    add("Mesh Tools", "model.knife", "Knife Tool", "K", [m] { m->start(Tool::knife); });
    add("Mesh Tools", "model.inset", "Inset Faces", "I", [m] { m->start(Tool::inset); });
    add("Mesh Tools", "model.extrude", "Extrude Faces", "E", [m] { m->start(Tool::extrude); });
    add("Mesh Tools", "model.join", "Connect Selected Vertices", "J", [m] { m->join_chosen(); });
    add("Mesh Tools", "model.face", "Fill Face from Selection", "F", [m] { m->make_face_of_chosen(); });
    add("Mesh Tools", "model.merge", "Merge Vertices in the Middle", "M", [m] { m->merge_chosen(MergeAt::middle); });
    add("Mesh Tools", "model.merge_last", "Merge Vertices at the Last One", "Shift+M", [m] { m->merge_chosen(MergeAt::last); });
    add("Tools", "model.gizmo_move", "Gizmo: Move", "", [m] { m->gizmo().mode = Gizmo::Mode::move; });
    add("Tools", "model.gizmo_turn", "Gizmo: Rotate", "", [m] { m->gizmo().mode = Gizmo::Mode::turn; });
    add("Tools", "model.gizmo_scale", "Gizmo: Scale", "", [m] { m->gizmo().mode = Gizmo::Mode::scale; });

    // The Java editor's too (SceneKeybindActions). Its Undo and Redo are the ones for everything.
    SceneViewer* const s = &m->scenes();
    const auto works = [this, s] { return !in_hub_ && workspaces_.in_use() == MeshWorkspace::kId && s->active() && !s->dragging(); };
    const auto in_scene = [&](const char* category, const char* id, const char* title, const char* key, std::function<void()> run) {
        known_.commands.add(kCoreId, {id, title, category, SceneViewer::kContext, *KeyChord::parse(key), std::move(run), works});
    };
    in_scene("Editing", "scene.delete", "Delete Selected", "Del", [s] { s->delete_chosen(); });
    in_scene("Editing", "scene.duplicate", "Duplicate Selected", "Ctrl+D", [s] { s->duplicate_chosen(); });
    in_scene("Selection", "scene.select_all", "Select All", "Ctrl+A", [s] { s->choose_all(); });
    in_scene("Selection", "scene.deselect", "Deselect", "Esc", [s] { s->choose_nothing(); });
    in_scene("View", "scene.focus", "Focus Selection", "F", [s] { s->focus(); });
    in_scene("View", "scene.frame_all", "Frame Whole Scene", "Key 268", [s] { s->frame_all(); });
    in_scene("View", "scene.toggle_grid", "Toggle Grid", "Ctrl+G", [s] { s->toggle_grid(); });
    // Not while somebody walks: beside W, A, S and D these keys are pressed by mistake.
    const auto gizmo = [&](const char* id, const char* title, const char* key, Gizmo::Mode mode) {
        in_scene("Tools", id, title, key, [s, mode] {
            if (!s->walking()) s->set_gizmo(mode);
        });
    };
    gizmo("scene.gizmo_move", "Gizmo: Move", "W", Gizmo::Mode::move);
    gizmo("scene.gizmo_rotate", "Gizmo: Rotate", "E", Gizmo::Mode::turn);
    gizmo("scene.gizmo_scale", "Gizmo: Scale", "R", Gizmo::Mode::scale);
}

// Groups, names and keys are the Java editor's (TextureEditorKeybindActions). Its Undo, Redo, Save and Preferences are the ones for everything.
void Editor::register_texture_commands() {
    TextureWorkspace* const t = textures_.get();
    const auto in_front = [this] { return !in_hub_ && workspaces_.in_use() == TextureWorkspace::kId; };
    const auto add = [&](const char* category, const char* id, const char* title, const char* key, std::function<void()> run, bool needs_texture = true) {
        known_.commands.add(kCoreId, {id, title, category, TextureWorkspace::kId, *KeyChord::parse(key), std::move(run),
                                      [in_front, t, needs_texture] { return in_front() && (!needs_texture || t->any()); }});
    };
    const auto view = [t](void (paint::CanvasView::*what)()) { return [t, what] { (t->active()->view.*what)(); }; };
    add("File Operations", "texture.new_texture", "New Texture", "Ctrl+N", [t] { t->ask_for_new(); }, false);
    add("File Operations", "texture.open_project", "Open Project", "Ctrl+O", [t] { t->open_texture(); }, false);
    add("Clipboard", "texture.copy", "Copy Selection", "Ctrl+C", [t] { t->painter().copy(); });
    add("Clipboard", "texture.cut", "Cut Selection", "Ctrl+X", [t] { t->painter().cut(); });
    add("Clipboard", "texture.paste", "Paste", "Ctrl+V", [t] { t->painter().paste(); });
    add("Selection", "texture.delete_selection", "Delete Selection", "Del", [t] { t->painter().erase_selected(); });
    add("Selection", "texture.delete_selection_backspace", "Delete Selection (Backspace)", "Backspace", [t] { t->painter().erase_selected(); });
    add("Selection", "texture.deselect", "Deselect All", "Ctrl+D", [t] { t->painter().deselect(); });
    add("View", "texture.toggle_grid", "Toggle Grid", "Ctrl+Shift+G", [t] { t->shows_grid() ^= true; });
    add("View", "texture.zoom_in", "Zoom In", "=", view(&paint::CanvasView::zoom_in));
    add("View", "texture.zoom_in_numpad", "Zoom In (Numpad)", "Numpad +", view(&paint::CanvasView::zoom_in));
    add("View", "texture.zoom_out", "Zoom Out", "-", view(&paint::CanvasView::zoom_out));
    add("View", "texture.zoom_out_numpad", "Zoom Out (Numpad)", "Numpad -", view(&paint::CanvasView::zoom_out));
    add("View", "texture.reset_view", "Reset View", "0", view(&paint::CanvasView::reset));
    add("View", "texture.reset_view_numpad", "Reset View (Numpad)", "Numpad 0", view(&paint::CanvasView::reset));
    add("Tools", "texture.confirm", "Confirm Tool Action", "Enter", [t] { t->painter().confirm(); });
    add("Tools", "texture.confirm_numpad", "Confirm Tool Action (Numpad)", "Numpad Enter", [t] { t->painter().confirm(); });
    add("Tools", "texture.cancel", "Cancel Tool Action", "Esc", [t] { t->painter().cancel(); });
}

// Groups, names and keys are the Java editor's (UiKeybindActions). Its Undo, Redo, Save and Open are the ones for everything. A key that must not
// do anything now does not fall through to a command for everything either: Ctrl+N would close the project.
void Editor::register_ui_commands() {
    UiWorkspace* const u = uis_.get();
    uiwork::Shared* const s = &u->shared();
    const auto add = [&](const char* category, const char* id, const char* title, const char* key, std::function<void()> run) {
        known_.commands.add(kCoreId, {id, title, category, UiWorkspace::kId, *KeyChord::parse(key), [u, category, run = std::move(run)] {
                                          if (u->takes_keys(category)) run();
                                      }, [this] { return !in_hub_ && workspaces_.in_use() == UiWorkspace::kId; }});
    };
    add("Editing", "ui.delete", "Delete", "Del", [s] { s->delete_selection(); });
    add("Editing", "ui.duplicate", "Duplicate", "Ctrl+D", [s] { s->duplicate_selection(); });
    add("Editing", "ui.copy", "Copy", "Ctrl+C", [s] { s->copy_selection(); });
    add("Editing", "ui.cut", "Cut", "Ctrl+X", [s] { s->cut_selection(); });
    add("Editing", "ui.paste", "Paste", "Ctrl+V", [s] { s->paste(); });
    add("Editing", "ui.rename", "Rename", "Key 291", [u] { u->rename_chosen(); });
    add("Editing", "ui.forward", "Bring Forward", "Ctrl+Key 93", [s] { s->reorder_selection(1); });
    add("Editing", "ui.backward", "Send Backward", "Ctrl+Key 91", [s] { s->reorder_selection(-1); });
    add("Selection", "ui.select_all", "Select Siblings", "Ctrl+A", [s] { s->select_siblings(); });
    add("Selection", "ui.deselect", "Deselect", "Esc", [s] { s->select("", false); });
    add("Selection", "ui.select_parent", "Select Parent", "Shift+Enter", [s] { s->select_parent(); });
    add("View", "ui.frame", "Frame Selection", "F", [u] { u->frame_chosen(); });
    add("View", "ui.fit", "Fit Frame", "Key 268", [u] { u->fit_frame(); });
    add("View", "ui.zoom100", "Zoom 100%", "Ctrl+1", [u] { u->zoom_actual(); });
    add("View", "ui.preview", "Toggle Preview", "Key 294", [u] { u->toggle_preview(); });
    add("File", "ui.new", "New Document", "Ctrl+N", [u] { u->create(); });
    add("File", "ui.close", "Close Document", "Ctrl+W", [u] { u->close_active(); });
}

void Editor::wire_ui_documents() {
    uis_->key_of = models_->key_of;
    uis_->show = [this] {
        in_hub_ = false;
        workspaces_.open(UiWorkspace::kId);
    };
    uis_->home = [this] { return folder(); };
    uis_->on_files = [this] { browser_.refresh(); };
    uis_->on_session_change = [this] { session_changed(); };
    uis_->reset_layout = [this] { workspaces_.reset_layout(UiWorkspace::kId); };
    uis_->own_window = {[this] { return workspaces_.is_detached(UiWorkspace::kId); }, [this] { return workspaces_.can_detach(UiWorkspace::kId); }, [this] {
                            if (workspaces_.is_detached(UiWorkspace::kId)) workspaces_.dock_back(UiWorkspace::kId);
                            else workspaces_.detach(UiWorkspace::kId);
                        }};
    uiwork::Shared& shared = uis_->shared();
    shared.open_texture = [this](const fs::path& omt) { return open_path(omt) ? std::string() : "Could not open " + to_utf8(omt.filename()); };
    shared.theme_names = [this](std::string_view property) { return game_uis_.now()->theme_names(property); };
    shared.shortcut = [this](std::string_view command) {
        constexpr std::pair<std::string_view, std::string_view> kEverywhere[]{{"ui.undo", "edit.undo"}, {"ui.redo", "edit.redo"}, {"ui.save", "file.save"}, {"ui.open", "file.open"}};
        const auto it = std::ranges::find(kEverywhere, command, &std::pair<std::string_view, std::string_view>::first);
        return keys_.label_of(it == std::end(kEverywhere) ? command : it->second);
    };
    browser_.thumbnails().set_maker_source("omui", [this] { return uiwork::ui_thumbnails(game_uis_.now()); });
}

void Editor::save_ui_documents() {
    not_saved_ = session_.is_open() ? uis_->save_with_project() : std::vector<std::string>();
    for (const std::string& line : not_saved_) log_warning("Not saved with the project: {}", line);
}

std::optional<SessionState> Editor::session_now() const {
    ProjectSession now = session_;
    uis_->save_session(now);
    workspaces_.save_session(now.file());
    return now.file().session();
}

void Editor::session_changed() {
    if (session_.is_open() && !session_.dirty() && session_now() != recorded_session_) session_.mark_dirty();
}

void Editor::open_textures() {
    in_hub_ = false;
    workspaces_.open(TextureWorkspace::kId);
}

void Editor::drop(const std::vector<fs::path>& files) {
    if (!in_hub_ && workspaces_.active() == TextureWorkspace::kId) return textures_->drop(files);
    if (!in_hub_ && workspaces_.active() == FxWorkspace::kId) return particles_->drop(files);
    for (const fs::path& f : files) open_path(f);
}

void Editor::new_character() {
    dialog_.open_file("New Character from Model", folder(), model_extensions(), [this](const fs::path& p) {
        in_hub_ = false;
        workspaces_.open(CharacterWorkspace::kId);
        if (std::string error; !characters_->create(p, &error)) {
            say(to_utf8(p.filename()) + ": " + error);
            log_warning("No character for {}: {}", to_utf8(p), error);
        }
    });
}

void Editor::new_animation(std::string title, std::vector<std::string> extensions) {
    dialog_.open_file(std::move(title), folder(), std::move(extensions), [this](const fs::path& p) {
        in_hub_ = false;
        workspaces_.open(AnimationWorkspace::kId);
        if (std::string error; !animations_->create(p, &error)) {
            say(to_utf8(p.filename()) + ": " + error);
            log_warning("No animation for {}: {}", to_utf8(p), error);
        }
    });
}

void Editor::start() {
    apply_look();
    models_->create_default();
    models_->scenes().create_default();
    plugins_.event("started");
}

void Editor::apply_look() {
    const Theme* theme = known_.themes.find(preferences_.text(pref::kTheme));
    follow_display_scale(preferences_.flag(pref::kDisplayScale, false));
    apply_theme(theme ? *theme : *known_.themes.all().front(), density_from(preferences_.text(pref::kDensity)));
}

void Editor::apply_general() {
    projects_.set_base(projects_folder(preferences_, paths_));
    if (window_) window_->set_vsync(preferences_.flag(pref::kVsync, true));
    textures_->read_preferences();
}

bool Editor::open_path(const fs::path& file) {
    if (lower(to_utf8(file.extension())) == kProjectExtension) {
        after_saving([this, file] { open_project(file); });
        return true;
    }
    in_hub_ = false;
    const FileType* const type = known_.type_of(file);
    const auto opened = [&] { plugins_.event("fileOpened", Object{{"path", to_utf8(file)}, {"type", type->id}}); };
    const auto failed = [&](const std::string& why) {
        say(to_utf8(file.filename()) + ": " + why);
        log_warning("{} not opened: {}", to_utf8(file), why);
        return false;
    };
    if (type && assets_->opens(type->id)) {
        std::string error;
        return assets_->open(file, &error) ? opened(), true : failed(error);
    }
    // A game's texture is edited through the one in it.
    if (type && is_texture_container(type->extension)) {
        const std::string why = uis_->shared().edit_container(file);
        return why.empty() ? opened(), true : failed(why);
    }
    return look_at(file);
}

bool Editor::is_texture_container(std::string_view extension) const {
    return std::ranges::contains(std::as_const(known_.texture_containers).all(), extension, [](const TextureContainer* c) { return std::string_view(c->extension); });
}

bool Editor::opens(std::string_view type) const {
    const FileType* const t = known_.file_types.find(type);
    return t && (const_cast<Workspaces&>(workspaces_).opener_of(type) || assets_->opens(type) || is_texture_container(t->extension));
}

bool Editor::look_at(const fs::path& file) {
    in_hub_ = false;
    const FileType* type = known_.type_of(file);
    const WorkspaceInfo* w = type ? workspaces_.opener_of(type->id) : nullptr;
    if (!w && type && (assets_->opens(type->id) || is_texture_container(type->extension))) return open_path(file);  // nothing to look at in it
    std::string error = type ? "nothing opens " + type->extension + " files yet" : "no plugin knows " + to_utf8(file.extension()) + " files";
    if (w) {
        workspaces_.open(w->id);
        error.clear();
        if (w->workspace->open_file(file, &error)) {
            plugins_.event("fileOpened", Object{{"path", to_utf8(file)}, {"type", type->id}});
            return true;
        }
    }
    say(to_utf8(file.filename()) + ": " + error);
    log_warning("{} not opened: {}", to_utf8(file), error);
    return false;
}

void Editor::say(std::string text) {
    status_ = std::move(text);
    status_until_ = ImGui::GetCurrentContext() ? ImGui::GetTime() + 8 : 0;
}

Document* Editor::document() {
    if (in_hub_) return nullptr;
    if (assets_->in_front()) return assets_->in_use();
    const WorkspaceInfo* w = workspaces_.registry().find(workspaces_.in_use());
    const DocumentSet* d = w ? w->workspace->documents() : nullptr;
    return d ? d->active() : nullptr;
}

std::vector<std::shared_ptr<Savable>> Editor::all_open() const {
    std::vector<std::shared_ptr<Savable>> out;
    for (const WorkspaceInfo* w : const_cast<Workspaces&>(workspaces_).registry().all()) {
        for (const DocumentSet* d : w->workspace->document_sets()) out.insert(out.end(), d->all().begin(), d->all().end());
    }
    std::ranges::copy(assets_->documents(), std::back_inserter(out));
    if (session_.is_open()) out.push_back(project_);  // last: it records what the others are called now
    return out;
}

std::shared_ptr<Savable> Editor::active() {
    if (const Document* d = document()) {
        for (const auto& s : all_open()) {
            if (s.get() == d) return s;
        }
    }
    if (assets_->in_front()) return nullptr;  // a window with nothing in it that can be saved
    return session_.is_open() ? project_ : nullptr;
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
    browser_.refresh();
    in_hub_ = false;
    log_info("Opened project {}", session_.file().name());
    assets_->close_documents();
    for (const WorkspaceInfo* w : workspaces_.registry().all()) {
        w->workspace->close_documents();
        w->workspace->restore_session(session_);
    }
    workspaces_.restore_session(session_.file());
    if (workspaces_.active().empty()) workspaces_.open(Viewer::kId);
    recorded_session_ = session_now();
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
        fresh.save(false, &error);
    }
    open_project(file);
}

void Editor::close_project() {
    if (session_.is_open()) plugins_.event("projectClosed", Object{{"path", to_utf8(session_.path())}});
    session_.close();
    assets_->close_documents();
    for (const WorkspaceInfo* w : workspaces_.registry().all()) {
        w->workspace->close_documents();
        w->workspace->restore_session(session_);
    }
    browser_.refresh();
    targets_.project_closed();
    projects_.refresh();
    hub_.appear();
    in_hub_ = true;
}

void Editor::after_saving(std::function<void()> then, SaveFlow::Leaving leaving) {
    // Graphs their document does not take would be lost without a word.
    if (const std::string left = uis_->flush(); !left.empty()) return say("Not saved: " + left);
    saving_.before_closing(all_open(), std::move(then), leaving);
}

void Editor::ask_to_quit() {
    after_saving([this] {
        uis_->close_documents();  // what was let go is not offered again
        quit_ = true;
    });
}

void Editor::title() {
    std::string t = "Open Mason";
    if (session_.is_open()) t = session_.file().name() + (session_.dirty() ? "* - " : " - ") + t;
    if (const Document* d = document()) t = d->title() + (d->unsaved() ? "* - " : " - ") + t;
    if (t == title_) return;
    title_ = t;
    if (window_) window_->set_title(t);
}

void Editor::draw(float seconds) {
    agents_->begin_frame();
    title();
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const WorkspaceInfo* const in_use = in_hub_ || assets_->in_front() ? nullptr : workspaces_.registry().find(workspaces_.in_use());
    const bool later = in_use && in_use->workspace->panels_first();
    if (!later) run_keys(!popup);

    const ImGuiViewport* v = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(v->WorkPos);
    ImGui::SetNextWindowSize(v->WorkSize);
    ImGui::SetNextWindowViewport(v->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    // The hub is the whole window: it has what one needs there, and the commands keep their keys.
    const ImGuiWindowFlags menus = in_hub_ ? ImGuiWindowFlags_None : ImGuiWindowFlags_MenuBar;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, in_hub_ ? ImVec2(0, 0) : ImVec2(4, 2));
    ImGui::Begin("###shell", nullptr,
                 menus | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(3);
    if (menus) draw_menus();
    if (!menus) {
        hub_.draw();
    } else {
        const float status = ImGui::GetTextLineHeightWithSpacing();
        ImGui::BeginChild("##main", {0, -status}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        workspaces_.draw(seconds);
        faces_.follow();
        ImGui::EndChild();
        assets_->draw();
        draw_status();
        dialog_.draw();
    }
    draw_dialogs();
    ImGui::End();
    preferences_window_.draw();
    if (later) run_keys(!popup);
}

void Editor::run_keys(bool allowed) {
    if (!allowed || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    const bool elsewhere = in_hub_ || preferences_window_.in_front() || assets_->in_front();
    std::string context = elsewhere ? "" : workspaces_.in_use();
    const KeyChord key = pressed_key();
    const WorkspaceInfo* const w = elsewhere ? nullptr : workspaces_.registry().find(context);
    if (w && !w->workspace->command_context().empty()) context = w->workspace->command_context();
    if (w && w->workspace->keeps(key)) return;
    if (!keys_.dispatch(key, context) && w) w->workspace->keys_left();
}

// The Java editor's menus, entry for entry. What belongs to parts that are not here yet comes with them; nothing stands there greyed out
// for another workspace.
void Editor::draw_menus() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8, 4});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6, 4});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6, 4});
    if (ImGui::BeginMenuBar()) {
        // The editor's own menus in their order, then those only plugins fill.
        std::vector<std::string> menus{"File", "Edit", "View", "Tools"};
        std::map<std::string, std::vector<const MenuEntry*>> of;
        for (const MenuEntry* e : std::as_const(known_.menu_entries).all()) {
            of[e->menu].push_back(e);
            if (std::ranges::find(menus, e->menu) == menus.end()) menus.push_back(e->menu);
        }
        for (const std::string& menu : menus) {
            auto& entries = of[menu];
            if (entries.empty() || !ImGui::BeginMenu(menu.c_str())) continue;
            std::ranges::stable_sort(entries, {}, &MenuEntry::order);
            for (const MenuEntry* e : entries) {
                if (e->draw) {
                    e->draw();
                    continue;
                }
                const Command* c = known_.commands.find(e->command);
                if (!c || (c->context != kGlobalContext && c->context != workspaces_.active())) continue;
                if (e->separator) ImGui::Separator();
                if (ImGui::MenuItem((c->title + "###" + c->id).c_str(), keys_.label_of(c->id).c_str(), false, !c->enabled || c->enabled())) keys_.run(c->id);
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("About")) keys_.run("editor.about");
        draw_home_button();
        ImGui::EndMenuBar();
    }
    ImGui::PopStyleVar(3);
}

void Editor::draw_edit_menu() {
    for (const char* id : {"edit.undo", "edit.redo"}) {
        const Command& c = *known_.commands.find(id);
        if (ImGui::MenuItem(c.title.c_str(), keys_.label_of(id).c_str(), false, c.enabled())) keys_.run(id);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Preferences...")) keys_.run("editor.preferences");
}

// Of the model editor, whatever is in front, but of the viewer when that is.
void Editor::draw_view_menu() {
    const bool viewer = workspaces_.active() == Viewer::kId;
    ViewOptions& options = viewer ? viewer_->options() : models_->options();
    const auto item = [this](const char* title, const char* command, bool checked = false) {
        return ImGui::MenuItem(title, command ? keys_.label_of(command).c_str() : "", checked);
    };
    if (item("Reset View", viewer ? "viewer.reset" : "model.reset")) viewer ? viewer_->camera().reset() : models_->reset_view();
    if (item("Fit to View", viewer ? "viewer.frame" : "model.frame")) viewer ? viewer_->frame_model() : models_->fit();
    ImGui::Separator();
    if (item("Show Grid", viewer ? "viewer.grid" : "model.grid", options.grid)) options.grid ^= true;
    if (item("Show Axes", viewer ? nullptr : "model.axes", options.axes)) options.axes ^= true;
    if (item("Show Bones", nullptr, models_->shows_bones())) models_->shows_bones() ^= true;
    if (item("Unrendered Mode", viewer ? nullptr : "model.unrendered", options.unrendered)) options.unrendered ^= true;
    ImGui::Separator();
    PanelState& shown = models_->shown();
    if (item("Project Browser", nullptr, shown.browser)) shown.browser ^= true;
    if (item("Model Properties", nullptr, shown.properties)) shown.properties ^= true;
    if (item("Assistant", nullptr, models_->shows_assistant())) models_->shows_assistant() ^= true;
    if (item("Rigging", nullptr, models_->shows_rigging())) models_->shows_rigging() ^= true;
    SceneViewer::Shown& scene = models_->scenes().shown();
    if (item("Scene Viewer", nullptr, scene.viewer)) scene.viewer ^= true;
    if (item("Scene Outliner", nullptr, scene.outliner)) scene.outliner ^= true;
    if (item("Scene Inspector", nullptr, scene.inspector)) scene.inspector ^= true;
    if (item("Toolbar", nullptr, shown.toolbar)) shown.toolbar ^= true;
    ImGui::Separator();
    draw_layout_menu();
}

void Editor::draw_layout_menu() {
    if (!ImGui::BeginMenu("Layout")) return;
    const auto arrange = [this](bool lines, const char* done) {
        models_->shown() = {};
        models_->options().grid = models_->options().axes = lines;
        models_->options().unrendered = false;
        say(done);
    };
    if (ImGui::MenuItem("Modeling Layout")) arrange(true, "Modeling layout applied");
    if (ImGui::MenuItem("Texturing Layout")) arrange(false, "Texturing layout applied");
    if (ImGui::MenuItem("Full Screen Viewport")) {
        models_->toggle_view_alone();
        say("Full screen viewport mode toggled");
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Reset to Default")) {
        models_->show_all_panels();
        keys_.run("layout.reset");
        say("Layout reset to default");
    }
    const WorkspaceInfo* const front = workspaces_.registry().find(workspaces_.active());
    if (front && !front->workspace->java_panels().empty() && ImGui::MenuItem("Load from Java Editor")) keys_.run("layout.java");
    ImGui::EndMenu();
}

// At the right end, as in the Java editor: a white picture in the colour of text.
void Editor::draw_home_button() {
    if (!std::exchange(home_tried_, true)) home_icon_ = load_icon("/icons/home-screen.png");
    const float size = points(16), width = size + ImGui::GetStyle().FramePadding.x * 2;
    const bool toolbar = models_->shown().toolbar;
    const float before = toolbar ? 0 : ImGui::CalcTextSize("Show Toolbar").x + ImGui::GetStyle().FramePadding.x * 2 + 8;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - width - before));
    if (!toolbar) {
        if (ImGui::Button("Show Toolbar")) models_->shown().toolbar = true;
        ImGui::SameLine(0, 8);
    }
    ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    ImGui::PushStyleColor(ImGuiCol_Button, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {accent.x, accent.y, accent.z, 0.4f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, {accent.x, accent.y, accent.z, 1});
    const bool pressed = home_icon_ ? ImGui::ImageButton("##homeScreen", static_cast<ImTextureID>(home_icon_), {size, size}, {0, 0}, {1, 1}, {0, 0, 0, 0},
                                                         ImGui::GetStyleColorVec4(ImGuiCol_Text))
                                    : ImGui::Button("Home###homeScreen");
    ImGui::PopStyleColor(3);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Home Screen");
    if (pressed) keys_.run("project.close");
}

// The Java editor's. "Model" is what is in front there; here that may be a character or an animation.
void Editor::draw_file_menu() {
    const auto item = [this](const std::string& title, const char* command, bool enabled = true) {
        if (ImGui::MenuItem(title.c_str(), keys_.label_of(command).c_str(), false, enabled)) keys_.run(command);
    };
    item("New Model", "model.new");
    item("Open Model...", "file.open");
    item("Import Model...", "model.import");
    item("Open Project...", "project.open");
    ImGui::Separator();
    const Document* front = document();
    if (front && front->type() == "omsc") front = models_->active();  // scenes have entries of their own
    const FileType* const type = front ? known_.file_types.find(front->type()) : nullptr;
    const std::string what = type ? type->name : "Model";
    // In front of a scene they still save the model, whose key does not.
    const bool other = front && front != document();
    const auto model = [this, front] {
        const auto all = all_open();
        return *std::ranges::find(all, static_cast<const Savable*>(front), [](const auto& s) { return static_cast<const Savable*>(s.get()); });
    };
    if (other) {
        if (ImGui::MenuItem(("Save " + what).c_str(), nullptr, false, front->unsaved())) saving_.save({model()});
        if (ImGui::MenuItem(("Save " + what + " As...").c_str())) saving_.save_as(model());
    } else {
        item("Save " + what, "file.save", front && (front->unsaved() || (front == uis_->documents()->active() && uis_->unsaved(*uis_->shared().doc()))));
        item("Save " + what + " As...", "file.save_as", front != nullptr);
    }
    ImGui::Separator();
    item("New Scene", "scene.new");
    item("Open Scene...", "scene.open");
    const Document* const scene = models_->scenes().documents().active();
    item("Save Scene", "scene.save", scene && scene->unsaved());
    item("Save Scene As...", "scene.save_as", scene != nullptr);
    ImGui::Separator();
    item("Save Project", "project.save", session_.is_open());
    item("Save Project As...", "project.save_as");
    draw_target_menu();
    ImGui::Separator();
    if (ImGui::MenuItem("Exit", "Alt+F4")) ask_to_quit();
}

void Editor::draw_target_menu() {
    if (!ImGui::BeginMenu("Game Target", session_.is_open())) return;
    const std::string now = session_.target();
    const auto change = [this](const std::string& id) {
        if (id == session_.target()) return;
        session_.set_target(id);
        targets_.project_opened(id);
        say(id.empty() ? "Project has no game target (project only)" : "Project game target: " + id + " (save the project to keep it)");
    };
    if (ImGui::MenuItem("None (project only)", "", now.empty())) change("");
    for (const GameTarget* t : std::as_const(known_.targets).all()) {
        if (ImGui::MenuItem((t->name + "##target_" + t->id).c_str(), "", t->id == now)) change(t->id);
    }
    if (targets_.missing()) ImGui::MenuItem((now + " (not installed)").c_str(), "", true, false);
    ImGui::EndMenu();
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
    saving_.draw();
    browser_.draw_dialogs();
    import_.draw();
    draw_about();
    agents_->draw();
}

// What it says is the Java editor's.
void Editor::draw_about() {
    const std::string title = "About " + about_what_;
    if (std::exchange(about_, false)) {
        if (!logo_) logo_ = load_icon("/icons/logo.png");
        ImGui::OpenPopup(title.c_str());
    }
    if (!begin_dialog(title.c_str(), 360)) return;
    if (logo_) {
        const float size = points(96);
        ImGui::SetCursorPosX((ImGui::GetWindowSize().x - size) * 0.5f);
        ImGui::Image(static_cast<ImTextureID>(logo_), {size, size});
        for (int i = 0; i < 3; ++i) ImGui::Spacing();
    }
    ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), "%s", about_what_.c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted("v0.0.5");
    ImGui::TextDisabled("Part of the OpenMason Toolset");
    DialogButtons buttons;
    if (buttons.close()) ImGui::CloseCurrentPopup();
    end_dialog();
}

}  // namespace mason::editor
