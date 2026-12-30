#include "app/agent/agents.hpp"

#include "agent/asset_tools.hpp"
#include "agent/guide.hpp"
#include "app/agent/desks.hpp"
#include "app/agent/prompts_view.hpp"
#include "app/agent/script_window.hpp"
#include "app/assistant/assistant_page.hpp"
#include "app/assistant/assistant_panel.hpp"
#include "app/editor.hpp"
#include "assistant/libalex.hpp"
#include "core/log.hpp"
#include "script/library.hpp"

#include <algorithm>
#include <optional>

namespace mason::editor {

namespace {

constexpr std::string_view kBlank = "blank-template";

}  // namespace

struct Agents::Parts final : agent::ProjectDesk {
    explicit Parts(Editor& e);

    agent::WriteSandbox::Places places();
    PromptsView::Around around();
    ScriptWindow::Around scripting_around();
    std::vector<agent::WriteKind> kinds;  // that can be written, with those of plugins
    fs::path home() const { return editor.paths_.config.parent_path(); }
    void find_library();
    assistant::PromptFacts facts();

    // agent::ProjectDesk
    Now now() override;
    fs::path folder() override { return editor.projects_.base(); }
    std::vector<Template> templates() override;
    std::vector<Target> targets() override;
    std::vector<Known> recent() override { return known(true); }
    std::vector<Known> in_folder() override { return known(false); }
    std::optional<fs::path> create(const std::string& name, const fs::path& into, const std::string& template_id, const std::string& target) override;
    bool open(const fs::path& file) override;
    std::vector<Known> known(bool recent);

    Editor& editor;
    assistant::SettingsStore settings;  // of the assistant and of agents, shared with the Java editor
    agent::MainThread main;
    agent::ApprovalGate approvals;
    agent::SaveSheetGate sheet;
    agent::FileWriter files;
    ScriptWindow scripting{scripting_around()};
    std::unique_ptr<agent::ModelDesk> models = model_desk(editor);
    std::unique_ptr<agent::AnimationDesk> animations = animation_desk(editor);
    std::unique_ptr<agent::GraphDesk> graphs = graph_desk(editor);
    std::unique_ptr<agent::CharacterDesk> characters = character_desk(editor);
    std::unique_ptr<agent::UiDesk> uis = ui_desk(editor);
    std::unique_ptr<agent::TextureDesk> textures = texture_desk(editor);
    std::unique_ptr<agent::FxDesk> fx = fx_desk(editor);
    std::unique_ptr<agent::ViewDesk> view = view_desk(editor);
    std::unique_ptr<agent::SceneDesk> scenes = scene_desk(editor);
    std::unique_ptr<agent::ScriptDesk> scripts = script_desk(editor, editor.paths_.config, scripting);
    std::unique_ptr<agent::AssetDesk> assets = asset_desk(editor);
    std::unique_ptr<assistant::Libalex> library;  // null: this machine has none, or it is switched off
    agent::ToolBox tools;
    std::optional<agent::Router> router;
    std::optional<agent::HttpServer> server;
    PromptsView prompts;
    std::optional<assistant::Assistant> helper;
    std::optional<AssistantPanel> panel;
    AssistantPage page;
};

Agents::Parts::Parts(Editor& e)
    : editor(e), settings(e.paths_.config / "assistant.properties"),
      files(main, agent::WriteSandbox(places()), [this] { return settings.read().writes; }, &sheet, &approvals),
      prompts(approvals, sheet, files.sandbox(), around()), page(settings, home()) {
    find_library();
    using namespace agent;
    const Contributions& known = editor.known();
    files.more_kinds = [&known] { return plugin_write_kinds(known); };
    kinds = core_write_kinds();
    std::ranges::move(plugin_write_kinds(known), std::back_inserter(kinds));
    const auto with_more = [](Pages pages, const Registry<AgentPage>& more) {
        for (const AgentPage* p : more.all()) {
            if (std::ranges::contains(pages.pages, p->id, &Pages::Page::id)) log_error("The page {} of a plugin is not there: the editor has one of that name", p->id);
            else pages.pages.push_back({p->id, p->text});
        }
        return pages;
    };
    Services s{.main = main, .files = files};
    s.projects = this;
    s.models = models.get();
    s.animations = animations.get();
    s.graphs = graphs.get();
    s.characters = characters.get();
    s.uis = uis.get();
    s.textures = textures.get();
    s.fx = fx.get();
    s.view = view.get();
    s.scenes = scenes.get();
    s.scripts = scripts.get();
    s.assets = assets.get();
    s.history = [this, &e](std::string_view domain) -> History* {
        if (domain == "texture") return &need_texture_to_edit(textures.get(), std::nullopt)->history();
        if (domain == "anim" && animations->busy()) throw Refusal("busy: somebody is dragging in an animation — try again when it is done");
        return domain == "anim" && e.animations().active() ? &e.animations().active()->history() : nullptr;
    };
    s.painted = [&e] { return e.textures().active() ? e.textures().active()->layers().composite() : nullptr; };
    // In the order they are listed.
    tools.add(save_tools(s));
    tools.add(project_tools(s));
    tools.add(model_file_tools(s));
    tools.add(model_tools(s));
    tools.add(bone_tools(s));
    tools.add(skin_tools(s));
    tools.add(socket_tools(s));
    tools.add(viewport_tools(s));
    tools.add(scene_tools(s));
    tools.add(inspection_tools(s));
    std::function<std::string(const std::string&, const std::string&, int)> search;
    if (library) search = [this](const std::string& query, const std::string& collection, int most) { return library->recall(query, collection, most); };
    tools.add(knowledge_tools(with_more(Pages::knowledge(), known.knowledge), std::move(search)));
    ToolGroup meta = meta_tools(s);
    handle_guide(meta, with_more(Pages::guides(), known.guides));
    tools.add(std::move(meta));
    tools.add(ui_tools(s));
    tools.add(texture_tools(s));
    tools.add(face_texture_tools(s));
    tools.add(animation_tools(s));
    tools.add(script_tools(s));
    tools.add(script_library_tools(s));
    tools.add(fx_tools(s));
    tools.add(character_tools(s));
    tools.add(graph_tools(s));
    for (ToolGroup& g : plugin_tools(s, known)) {
        const auto taken = std::ranges::find_if(g.tools, [&](const Tool& t) { return tools.find(t.name) != nullptr; });
        if (taken == g.tools.end()) tools.add(std::move(g));
        else log_error("The tools {} of a plugin are not there: {} is one of the editor's own", g.id, taken->name);
    }

    helper.emplace(assistant::Assistant::Around{&tools, [this] { return settings.read(); }, [this] { return facts(); }, e.paths_.config / "chats"});
    panel.emplace(*helper);
    e.models_->draw_assistant = [this](const char* window, bool& shown) { panel->draw(window, shown); };
    e.preferences_window_.add(&page);
}

void Agents::Parts::find_library() {
    if (!settings.read().libalex) return log_info("libalex is switched off in the preferences: no knowledge_search");
    const auto command = assistant::find_libalex(home());
    if (command) library = std::make_unique<assistant::Libalex>(*command);
    log_info("{}", command ? "libalex is here: knowledge_search is too" : "libalex is not here: no knowledge_search");
}

// On the assistant's thread.
assistant::PromptFacts Agents::Parts::facts() {
    return main.run([this] {
        assistant::PromptFacts f;
        if (const OpenMesh* const m = editor.models_->active()) f.open_file = m->path().empty() ? m->title() : to_utf8(m->path());
        if (const GameTarget* const t = editor.targets_.active()) f.game = t->name + " (namespace " + t->name_space + ")";
        f.libalex = library != nullptr;
        return f;
    });
}

// Tools ask on their own threads.
agent::WriteSandbox::Places Agents::Parts::places() {
    return {[this] {
                return main.run([&]() -> fs::path {
                    if (editor.session_.is_open()) return editor.session_.root();
                    std::error_code e;
                    const fs::path all = editor.paths_.projects();
                    return fs::is_directory(all, e) ? all : fs::path();
                });
            },
            [this] {
                return main.run([&]() -> std::optional<agent::WriteGame> {
                    const GameTarget* const t = editor.targets_.active();
                    if (!t) return std::nullopt;
                    agent::WriteGame g{t->id, t->name, t->name_space, {t->folders.begin(), t->folders.end()}, {}, t->confirm_writes};
                    if (t->writable) g.tree = editor.targets_.place(*t).tree;
                    return g;
                });
            },
            [this] { return editor.paths_.config / "exports"; }};
}

PromptsView::Around Agents::Parts::around() {
    const auto front = [this]() -> std::shared_ptr<Savable> { return models->model(); };
    return {[front] {
                const auto m = front();
                return m && m->unsaved();
            },
            [this, front] {
                const auto m = front();
                m->path().empty() ? editor.saving_.save_as(m) : editor.saving_.save({m});
            },
            [this] { return editor.saving_.busy() && (editor.dialog_.is_open() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)); },
            [this](std::string_view id) -> const agent::WriteKind* {
                const auto at = std::ranges::find(kinds, id, &agent::WriteKind::id);
                return at == kinds.end() ? nullptr : &*at;
            }};
}

// The window does with a script what agents do, by their tools.
ScriptWindow::Around Agents::Parts::scripting_around() {
    const auto kept_scripts = std::make_shared<const script::Library>(editor.paths_.config / "scripts");
    const auto ask = [this](std::string_view tool, Object arguments) { return tools.find(tool)->run(arguments).value.value_or(Value()); };
    return {to_utf8(kept_scripts->folder()),
            [kept_scripts] {
                std::vector<ScriptWindow::Entry> out;
                for (const script::Library::Entry& e : kept_scripts->list()) out.push_back({e.name, e.example});
                return out;
            },
            [kept_scripts](const std::string& name) { return kept_scripts->read(name); },
            [kept_scripts](const std::string& name, const std::string& source, bool over) {
                const std::string kept = script::Library::checked(name);
                kept_scripts->save(kept, source, over);
                return kept;
            },
            [kept_scripts](const std::string& name) { kept_scripts->remove(name); },
            [ask](const std::string& name, const std::string& source, int seconds) {
                const std::string language = script::Library::language_of(name);
                if (language == "python") throw std::runtime_error(script::python_retired(name));
                if (language == "json_ops") return ask("run_model_ops", {{"ops", source}});
                return ask("run_lua_script", {{"source", source}, {"timeout_sec", seconds}});
            },
            [ask](const std::string& source) { return ask("validate_model_ops", {{"ops", source}}); }};
}

agent::ProjectDesk::Now Agents::Parts::now() {
    Now n;
    n.hub = editor.in_hub_;
    n.open = editor.session_.is_open();
    if (n.open) n.name = editor.session_.file().name(), n.path = editor.session_.path(), n.target = editor.session_.target();
    n.unsaved_project = editor.session_.dirty();
    const OpenMesh* const model = editor.models_->active();
    n.unsaved_model = model && model->unsaved();
    n.unsaved_other = editor.uis_->any_unsaved() || std::ranges::any_of(editor.all_open(), &Savable::unsaved);
    return n;
}

std::vector<agent::ProjectDesk::Template> Agents::Parts::templates() {
    std::vector<Template> out;
    for (const ProjectTemplate* const t : std::as_const(editor.known_.templates).all()) out.push_back({t->id, t->name, t->description, t->category, t->target});
    return out;
}

std::vector<agent::ProjectDesk::Target> Agents::Parts::targets() {
    std::vector<Target> out;
    for (const GameTarget* const t : std::as_const(editor.known_.targets).all()) out.push_back({t->id, t->name, out.empty()});
    return out;
}

std::vector<agent::ProjectDesk::Known> Agents::Parts::known(bool recent) {
    std::vector<Known> out;
    editor.projects_.refresh();
    for (const ProjectEntry& p : editor.projects_.entries()) {
        if (recent ? p.recent : !p.external && !p.missing) out.push_back({p.name, p.path, p.last_opened});
    }
    return out;
}

std::optional<fs::path> Agents::Parts::create(const std::string& name, const fs::path& into, const std::string& template_id, const std::string& target) {
    const ProjectTemplate* const t = editor.known_.templates.find(template_id.empty() ? kBlank : std::string_view(template_id));
    const fs::path file = into / from_utf8(name + std::string(kProjectExtension));
    editor.create_project(name, into, t ? *t : ProjectTemplate{}, target);
    std::error_code e;
    return editor.session_.path() == file && fs::exists(file, e) ? std::optional(file) : std::nullopt;
}

bool Agents::Parts::open(const fs::path& file) { return editor.open_project(file); }

Agents::Agents(Editor& editor) : parts_(std::make_unique<Parts>(editor)) {}

Agents::~Agents() {
    // Whoever waits in a tool is let go before the server waits for them.
    parts_->approvals.close();
    parts_->sheet.close();
    parts_->main.close();
    if (parts_->library) parts_->library->close();
    parts_->helper->cancel();
    parts_->server.reset();
}

bool Agents::serve(int port, const std::string& preset) {
    std::string error;
    parts_->router.emplace(parts_->tools, preset);
    parts_->server.emplace(*parts_->router);
    if (!parts_->server->start(port, &error)) {
        parts_->server.reset();
        log_warning("No MCP server: {}", error);
        return false;
    }
    log_info("MCP server listening on http://127.0.0.1:{}/mcp", parts_->server->port());
    return true;
}

int Agents::port() const { return parts_->server ? parts_->server->port() : 0; }
void Agents::begin_frame() { parts_->main.pump(); }
void Agents::draw() {
    parts_->prompts.draw();
    parts_->scripting.draw();
}
void Agents::show_scripting() { parts_->scripting.show(); }

const agent::ToolBox& Agents::tools() const { return parts_->tools; }
agent::MainThread& Agents::main_thread() { return parts_->main; }
agent::ApprovalGate& Agents::approvals() { return parts_->approvals; }
agent::SaveSheetGate& Agents::save_sheet() { return parts_->sheet; }
agent::FileWriter& Agents::files() { return parts_->files; }
assistant::Assistant& Agents::assistant() { return *parts_->helper; }

}  // namespace mason::editor
