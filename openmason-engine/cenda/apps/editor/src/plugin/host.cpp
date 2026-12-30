#include "plugin/host.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ranges>
#include <set>

namespace mason::editor {

namespace {

std::string required(const Value& arguments, std::string_view name) {
    const Value* v = arguments.find(name);
    if (!v || !v->string()) throw std::invalid_argument("needs a string " + std::string(name));
    return *v->string();
}

Array texts(const std::vector<std::string>& list) { return {list.begin(), list.end()}; }

constexpr std::string_view kStates[] = {"active", "failed", "blocked", "duplicate", "incompatible", "unreadable"};

}  // namespace

PluginHost::PluginHost(Contributions& into, GameTargets& targets, fs::path settings_folder)
    : into_(into), targets_(targets), settings_folder_(std::move(settings_folder)) {}

PluginHost::~PluginHost() = default;

std::vector<fs::path> PluginHost::plugin_folders(const fs::path& standard) {
    const char* named = std::getenv("OPENMASON_PLUGINS_DIR");
    if (!named || !*named) return {standard};
#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    std::vector<fs::path> out;
    for (const auto part : std::views::split(std::string_view(named), separator)) {
        if (!part.empty()) out.push_back(from_utf8(std::string_view(part)));
    }
    return out;
}

std::optional<PluginHost::Plugin> PluginHost::read(const fs::path& location) {
    const auto unreadable = [&](std::string why) -> std::optional<Plugin> {
        log_warning("Plugin {}: {}", to_utf8(location.filename()), why);
        statuses_.push_back({"?", to_utf8(location.filename()), "?", "?", location, State::unreadable, std::move(why)});
        return std::nullopt;
    };
    std::error_code ec;
    std::string error;
    const auto files = fs::is_directory(location, ec) ? open_folder(location) : open_archive(location, &error);
    if (!files) return unreadable(error);
    std::optional<std::string> text;
    std::string folder;
    for (const std::string_view name : kManifests) {
        if (text) break;
        text = files->read(name);
        folder = name.substr(0, name.contains('/') ? name.rfind('/') : 0);
    }
    if (!text) {
        if (lower(to_utf8(location.extension())) == ".jar") return unreadable("made for the Java editor only (no plugin.json)");
        return fs::is_directory(location, ec) ? std::nullopt : unreadable("no plugin.json");
    }
    const auto json = parse_json(*text, &error);
    if (!json) return unreadable("plugin.json: " + error);
    try {
        return Plugin{Manifest::parse(*json), open_inside(files, folder), files, nullptr};
    } catch (const std::invalid_argument& e) {
        return unreadable(e.what());
    }
}

void PluginHost::note(const Plugin& p, State state, std::string detail) {
    if (state == State::active) log_info("Plugin {} {} loaded from {}", p.manifest.id, p.manifest.version, to_utf8(p.files->location()));
    else log_warning("Plugin {} {}: {}", p.manifest.id, kStates[static_cast<int>(state)], detail);
    statuses_.push_back({p.manifest.id, p.manifest.name, p.manifest.version, p.manifest.api.text(), p.files->location(), state,
                         std::move(detail)});
}

void PluginHost::load(const std::vector<fs::path>& folders) {
    std::vector<fs::path> locations;
    for (const fs::path& folder : folders) {
        std::vector<fs::path> here;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string extension = lower(to_utf8(it->path().extension()));
            std::error_code unreadable;
            if (it->is_directory(unreadable) || extension == ".zip" || extension == ".jar") here.push_back(it->path());
        }
        std::ranges::sort(here);
        locations.insert(locations.end(), here.begin(), here.end());
    }

    std::vector<std::unique_ptr<Plugin>> waiting;
    std::set<std::string> known{std::string(kCoreId)}, loaded{std::string(kCoreId)};
    for (const fs::path& location : locations) {
        auto plugin = read(location);
        if (!plugin) continue;
        if (!kPluginApi.serves(plugin->manifest.api)) {
            note(*plugin, State::incompatible, "made for plugin API " + plugin->manifest.api.text() + "; this editor has " + kPluginApi.text());
        } else if (!known.insert(plugin->manifest.id).second) {
            note(*plugin, State::duplicate, "another plugin has this id");
        } else {
            waiting.push_back(std::make_unique<Plugin>(std::move(*plugin)));
        }
    }

    // The first that has all it needs, until none is left that does. What still waits then can never have it.
    const auto missing = [&](const Plugin& p) {
        return std::ranges::find_if(p.manifest.requires_ids, [&](const std::string& id) { return !loaded.contains(id); });
    };
    for (;;) {
        const auto next = std::ranges::find_if(waiting, [&](const auto& p) { return missing(*p) == p->manifest.requires_ids.end(); });
        if (next == waiting.end()) break;
        std::unique_ptr<Plugin> plugin = std::move(*next);
        waiting.erase(next);
        std::string detail;
        const State state = start(*plugin, detail);
        note(*plugin, state, std::move(detail));
        if (state != State::active) continue;
        loaded.insert(plugin->manifest.id);
        active_.push_back(std::move(plugin));
    }
    for (const auto& p : waiting) {
        const std::string& id = *missing(*p);
        note(*p, State::blocked, "needs " + id + (known.contains(id) ? ", which did not load" : ", which is not installed"));
    }
}

PluginHost::State PluginHost::start(Plugin& p, std::string& detail) {
    const std::string& id = p.manifest.id;
    try {
        register_contributions(p.manifest, p.files, p.whole, into_);
        for (GameTarget* t : into_.targets.all()) {
            t->resources.setting = [this](std::string_view page, std::string_view key) { return setting(page, key); };
        }
        if (!p.manifest.logic.empty()) {
            auto source = p.files->read(p.manifest.logic);
            if (!source) throw std::invalid_argument("the plugin has no " + p.manifest.logic);
            p.logic = make_lua_logic(std::move(*source), id + "/" + p.manifest.logic,
                                     [this, &p](std::string_view f, const Value& a) { return call(p, f, a); });
            p.logic->start();
        }
        for (Command* c : into_.commands.all()) {
            if (into_.commands.owner_of(c->id) != id) continue;
            if (!p.logic || !p.logic->handles_command(c->id)) throw std::invalid_argument("nothing handles the command " + c->id);
            c->run = [logic = p.logic.get(), command = c->id] {
                try {
                    logic->command(command);
                } catch (const std::exception& e) {
                    log_error("Command {}: {}", command, e.what());
                }
            };
        }
        for (AgentTools* g : into_.agent_tools.all()) {
            if (into_.agent_tools.owner_of(g->id) != id) continue;
            for (AgentTool& t : g->tools) {
                if (!t.operation.empty()) continue;
                if (!p.logic || !p.logic->handles_tool(t.name)) throw std::invalid_argument("nothing handles the tool " + t.name);
                t.run = [logic = p.logic.get(), name = t.name](const Value& arguments) { return logic->tool(name, arguments); };
            }
        }
        return State::active;
    } catch (const std::exception& e) {
        into_.remove_owner(id);
        p.logic.reset();
        detail = e.what();
        return State::failed;
    }
}

void PluginHost::event(std::string_view name, const Value& payload) {
    for (const auto& p : active_) {
        if (!p->logic) continue;
        try {
            p->logic->event(name, payload);
        } catch (const std::exception& e) {
            log_error("Plugin {}, event {}: {}", p->manifest.id, name, e.what());
        }
    }
}

void PluginHost::stopping() {
    std::ranges::reverse(active_);
    event("stopping");
}

Value PluginHost::call(const Plugin& p, std::string_view function, const Value& a) {
    const auto target = [&]() -> const GameTarget& {
        const GameTarget* t = targets_.active();
        if (!t) throw std::runtime_error("no game target is active");
        return *t;
    };
    if (function == "log.write") {
        const std::string level = a["level"].as_string("info");
        const std::string line = "[" + p.manifest.id + "] " + required(a, "text");
        Log::instance().write(level == "error" ? Level::error : level == "warning" ? Level::warning : Level::info, line);
        return {};
    }
    if (function == "editor.info") {
        return Object{{"api", kPluginApi.text()}, {"plugin", p.manifest.id}, {"version", p.manifest.version}};
    }
    if (function == "editor.status") {
        if (services_.show_status) services_.show_status(required(a, "text"));
        return {};
    }
    if (function == "editor.open") {
        return services_.open_file && services_.open_file(required(a, "path"));
    }
    if (function == "project.current") return services_.project ? services_.project() : Value();
    if (function == "texture.current") return services_.texture ? services_.texture() : Value();
    if (function == "target.active") {
        const GameTarget* t = targets_.active();
        if (!t) return {};
        const auto place = targets_.place(*t);
        return Object{{"id", t->id},
                      {"name", t->name},
                      {"namespace", t->name_space},
                      {"resources", place.tree.empty() ? Value() : Value(to_utf8(place.tree))},
                      {"writable", t->writable && !place.tree.empty()}};
    }
    if (function == "target.list") return texts(targets_.list(target(), a["folder"].as_string()));
    if (function == "target.folder") return target().folder(required(a, "type"), a["subtype"].as_string());
    if (function == "target.manifest") {
        // The JSON manifest inside one of the game's containers.
        const std::string path = required(a, "path");
        auto bytes = targets_.read(target(), path);
        if (!bytes) throw std::runtime_error("the game has no " + path);
        std::string error;
        const auto archive = open_archive(std::move(*bytes), from_utf8(path), &error);
        const auto text = archive ? archive->read(a["entry"].as_string("manifest.json")) : std::nullopt;
        const auto json = text ? parse_json(*text, &error) : std::nullopt;
        if (!json) throw std::runtime_error(path + ": " + (error.empty() ? "no manifest" : error));
        return *json;
    }
    if (function == "plugin.read") {
        auto text = p.files->read(required(a, "path"));
        return text ? Value(std::move(*text)) : Value();
    }
    if (function == "settings.get") {
        const std::string page = required(a, "page");
        const PreferencePage* found = into_.preference_pages.find(page);
        if (!found) throw std::invalid_argument("no preference page " + page);
        return settings(*found);
    }
    throw std::invalid_argument("the editor has no function " + std::string(function));
}

Value PluginHost::settings(const PreferencePage& page) const {
    Value out = page.schema.defaults();
    if (out.is_null()) out = Object{};
    const auto text = read_file(settings_folder_ / from_utf8(page.file));
    if (!text) return out;
    const Properties saved = parse_properties(*text);
    for (const auto& [name, property] : page.schema.properties) {
        const auto it = saved.find(name);
        if (it == saved.end()) continue;
        // A .properties file holds text alone: anything but a string is JSON in it.
        std::optional<Value> v = property.type == Schema::Type::string ? Value(it->second) : parse_json(it->second);
        if (v && property.check(*v).empty()) out.set(name, std::move(*v));
        else log_warning("Setting {} of {} does not fit and is ignored", name, page.title);
    }
    return out;
}

std::string PluginHost::setting(std::string_view page, std::string_view key) const {
    const PreferencePage* p = into_.preference_pages.find(page);
    return p ? settings(*p)[key].as_string() : std::string();
}

bool PluginHost::save_settings(const PreferencePage& page, const Value& values, std::string* error) {
    const auto fail = [&](std::string why) {
        if (error) *error = std::move(why);
        return false;
    };
    if (const auto wrong = page.schema.check(values); !wrong.empty()) return fail(wrong.front());
    const fs::path file = settings_folder_ / from_utf8(page.file);
    Properties saved;
    if (const auto text = read_file(file)) saved = parse_properties(*text);
    for (const auto& [name, property] : page.schema.properties) {
        Value v = values[name];
        // A folder that names a game's resources is saved as the resource tree itself, what the Java editor reads.
        for (const GameTarget* t : std::as_const(into_.targets).all()) {
            if (t->resources.settings_page != page.id || t->resources.settings_key != name || v.as_string().empty()) continue;
            const auto tree = t->resources.tree_in(from_utf8(v.as_string()));
            if (!tree) return fail(v.as_string() + " holds no " + t->name + " resources");
            v = to_utf8(*tree);
        }
        if (v.is_null() || (v.string() && v.string()->empty())) saved.erase(name);
        else saved[name] = v.string() ? *v.string() : write_json(v);
    }
    if (!write_file(file, write_properties(saved, "Open Mason: " + page.title), error)) return false;
    if (targets_.on_change) targets_.on_change();
    return true;
}

}  // namespace mason::editor
