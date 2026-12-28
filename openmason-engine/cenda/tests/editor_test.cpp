// The C++ editor without a window (apps/editor, OpenMason #7): values, settings, keys, projects, plugins, models.

#include "core/embedded.hpp"
#include "core/keybinds.hpp"
#include "core/log.hpp"
#include "core/project.hpp"
#include "model/model_file.hpp"
#include "model/scaffold.hpp"
#include "plugin/host.hpp"
#include "view/camera.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <thread>

using namespace mason::editor;

namespace {

std::atomic<int> failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                              \
        }                                                                            \
    } while (0)

template <typename F>
std::string refusal(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

const fs::path kFixtures = MASON_EDITOR_FIXTURES;
const fs::path kGame = MASON_GAME_FIXTURES;

class TempFolder {
public:
    TempFolder() : path_(fs::temp_directory_path() / ("mason-editor-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(path_);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    fs::path operator/(std::string_view name) const { return path_ / name; }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void put(const fs::path& file, std::string_view text) { CHECK(write_file(file, text)); }

void values() {
    const auto v = parse_json(R"({"a": [1, 2.5, "x\n", null, true], "b/c": {"~d": -7}, "big": 1e300})");
    CHECK(v && v->at_pointer("/a/1").as_number(0) == 2.5 && v->at_pointer("/b~1c/~0d").as_integer(0) == -7);
    CHECK(v->at_pointer("/a/9").is_null() && v->at_pointer("/a/x").is_null() && v->at_pointer("a").is_null());
    CHECK((*v)["a"].array()->at(0).is_integer() && !(*v)["a"].array()->at(1).is_integer());
    CHECK(parse_json(write_json(*v)) == *v);
    std::string error;
    CHECK(!parse_json("{\"a\": }", &error) && error.contains("byte"));

    std::vector<std::uint8_t> bytes;
    encode(*v, bytes);
    std::size_t at = 0;
    CHECK(decode(bytes, at) == *v && at == bytes.size());
    for (std::size_t cut = 0; cut < bytes.size(); ++cut) {
        std::size_t from = 0;
        CHECK(!refusal([&] { decode(std::span(bytes).first(cut), from); }).empty());
    }
    Value deep = 1;
    for (int i = 0; i < 40; ++i) deep = Array{deep};
    bytes.clear();
    encode(deep, bytes);
    at = 0;
    CHECK(refusal([&] { decode(bytes, at); }).contains("deep"));
}

void settings() {
    const Properties p = parse_properties("#c\r\n! c\n a\\ b = x\\\n   y\nempty\nu=\\u00e9\\ud83d\\ude00\nurl:http\\://h\n\n");
    CHECK(p.size() == 4 && p.at("a b") == "xy" && p.at("empty").empty() && p.at("u") == "\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(p.at("url") == "http://h");
    CHECK(parse_properties(write_properties(p, "again")) == p);
    CHECK(parse_properties(write_properties({{" k=", " v\t\\"}}, "")) == (Properties{{" k=", " v\t\\"}}));

    // What the other editor writes meanwhile stays.
    const TempFolder folder;
    const fs::path file = folder / "config.properties";
    put(file, "mine=1\ntheirs=1\n");
    Preferences prefs(file);
    prefs.set("mine", 2);
    put(file, "mine=1\ntheirs=5\nnew=x\n");
    CHECK(prefs.save() && prefs.text("theirs") == "5");
    CHECK(parse_properties(*read_file(file)) == (Properties{{"mine", "2"}, {"theirs", "5"}, {"new", "x"}}));
    prefs.set("bad", "12x");
    CHECK(prefs.integer("bad", 3) == 3 && prefs.integer("mine", 3) == 2 && prefs.flag("mine", true));
}

void keys() {
    for (const char* text : {"Ctrl+Shift+S", "Numpad +", "Ctrl+Numpad 5", "Alt+Del", "Key 290", "Ctrl+="}) {
        const auto k = KeyChord::parse(text);
        CHECK(k && k->text() == text);
    }
    CHECK(!KeyChord::parse("Ctrl+") && !KeyChord::parse("Hyper+A") && !KeyChord::parse(""));
    CHECK(!KeyChord{340}.bindable() && !KeyChord{300}.bindable() && KeyChord{'A'}.bindable());

    const TempFolder folder;
    Preferences prefs(folder / "config.properties");
    Registry<Command> commands{"command"};
    std::string ran;
    const auto add = [&](const char* id, const char* context, const char* key) {
        Command c{id, id, "General", context, *KeyChord::parse(key), [&ran, id] { ran += id; }, {}};
        commands.add("test", std::move(c));
    };
    add("save", "global", "Ctrl+S");
    add("open", "global", "Ctrl+O");
    add("slice", "viewer", "Ctrl+S");
    const Keybinds binds(commands, prefs);
    CHECK(binds.dispatch(*KeyChord::parse("Ctrl+S"), "viewer") && ran == "slice");
    CHECK(binds.dispatch(*KeyChord::parse("Ctrl+S"), "other") && ran == "slicesave");
    Keybinds change(commands, prefs);
    CHECK(change.conflict("open", *KeyChord::parse("Ctrl+S"))->id == "save");
    change.bind("open", *KeyChord::parse("Ctrl+S"));  // "save" loses it
    CHECK(change.label_of("open") == "Ctrl+S" && !change.key_of("save") && change.is_custom("save"));
    CHECK(prefs.text("keybind.open") == "Ctrl+S");  // as the Java editor stores it
    change.reset("save");
    CHECK(change.label_of("save") == "Ctrl+S" && !change.key_of("open"));
    CHECK(!refusal([&] { add("save", "global", "Ctrl+X"); }).empty());
}

void projects() {
    // A file of the Java editor, read and written unchanged, keeps its bytes.
    const std::string old = *read_file(kFixtures / "session.omp");
    const auto file = ProjectFile::parse(old);
    CHECK(file && file->text() == old);
    CHECK(file->target("stonebreak") == "stonebreak" && file->camera().distance == 3.1415927f);
    ProjectFile same = *file;
    same.set_camera(file->camera());
    same.set_viewport(file->viewport());
    CHECK(same.text() == old);
    std::string error;
    CHECK(!ProjectFile::parse("[]", &error) && !ProjectFile::parse("{}", &error) && !ProjectFile::parse("{", &error));

    const TempFolder folder;
    const fs::path base = folder / "Projects", path = base / "Old" / "old.omp";
    put(path, old);
    ProjectSession session;
    CHECK(session.open(path, "stonebreak", &error) && session.target() == "stonebreak");
    CHECK(session.resolve(session.file().model()) == normalized(base / "shared" / "Fence.omo"));
    session.set_target("");
    CHECK(session.dirty() && session.save(&error) && !session.dirty());
    const auto saved = ProjectFile::parse(*read_file(path));
    CHECK(saved && saved->version() == "1.5" && saved->target("stonebreak").empty());  // none is not "old"
    CHECK(saved->json()["uiEditor"] == file->json()["uiEditor"] && saved->json()["scene"] == file->json()["scene"]);
    CHECK(session.save_as(folder / "Elsewhere" / "deep" / "copy", "Copy", &error));
    CHECK(session.path().filename() == "copy.omp" && session.resolve(session.file().model()) == normalized(base / "shared" / "Fence.omo"));

    ProjectList list(folder / "recent.json", base);
    CHECK(list.entries().size() == 1 && !list.entries()[0].external);
    list.opened(session.path(), "Copy");
    list.opened(folder / "gone.omp", "Gone");
    CHECK(list.entries().size() == 3 && list.entries()[0].name == "Gone" && list.entries()[0].missing && list.entries()[1].external);
    CHECK(list.search("cop").size() == 1);
    put(base / "Old" / "taken.omp", old);
    CHECK(!list.rename(path, "taken", &error) && error.contains("exists"));
    const auto renamed = list.rename(path, "New: Name", &error);
    CHECK(renamed && renamed->filename() == "New_ Name.omp" && ProjectFile::parse(*read_file(*renamed))->name() == "New: Name");
    put(base / "Old" / "model.omo", "x");
    CHECK(!list.remove(base / "Old" / "model.omo", &error) && list.remove(*renamed, &error) && fs::exists(base / "Old" / "model.omo"));
    CHECK(timestamp_now().size() == 29);
}

void schemas() {
    const auto schema = [](std::string_view json) { return Schema::parse(*parse_json(json)); };
    const Schema s = schema(R"({"type": "object", "required": ["id"], "properties": {
        "id": {"type": "integer", "minimum": 0}, "kind": {"type": ["string", "null"], "enum": ["a", "b"]},
        "list": {"type": "array", "items": {"type": "number", "maximum": 1}}, "on": {"type": "boolean", "default": true}}})");
    CHECK(s.check(*parse_json(R"({"id": 3.0, "kind": null, "list": [0.5, 1], "other": 1})")).empty());
    const auto wrong = s.check(*parse_json(R"({"kind": "c", "list": [2], "on": 1})"));
    CHECK(wrong.size() == 4 && wrong[0] == "/: needs id" && wrong[2] == "/list/0: must be at most 1");
    CHECK(s.defaults() == *parse_json(R"({"on": true})"));
    CHECK(refusal([&] { schema(R"({"type": "object", "properties": {"a": {"pattern": "x"}}})"); }).contains("/properties/a/pattern"));
    CHECK(refusal([&] { schema(R"({"type": "integer", "default": "x"})"); }).contains("default"));
    CHECK(refusal([&] { schema(R"({"type": "text"})"); }).contains("unknown type"));
}

struct Editor {
    Contributions known;
    GameTargets targets{known.targets};
    PluginHost host;
    explicit Editor(const fs::path& settings) : host(known, targets, settings) { targets.set_working_folder(settings); }
    PluginHost::State state(std::string_view id) const {
        for (const auto& s : host.statuses()) {
            if (s.id == id && s.state != PluginHost::State::duplicate) return s.state;
        }
        return PluginHost::State::unreadable;
    }
};

void plugins() {
    const TempFolder folder;
    Editor e(folder / "settings");
    std::string said;
    e.host.set_services({[&](std::string_view s) { said = s; }, [] { return Value(); }, {}});
    e.host.load({kFixtures / "plugins", folder / "none"});
    using State = PluginHost::State;
    CHECK(e.state("stonebreak") == State::active && e.state("hello") == State::active);
    // "hello" sorts first and needs the other: it registered after it.
    CHECK(e.host.statuses()[0].id == "stonebreak");

    const GameTarget* t = e.targets.active();
    CHECK(t && t->id == "stonebreak" && t->folder("SBO", "Block") == "sbo/blocks" && t->folder("sbo", "gem") == "sbo");
    CHECK(e.targets.legacy_id() == "stonebreak" && t->folders_of("sbe").size() == 5);
    CHECK(e.targets.place(*t).origin == ResourceRoot::Origin::packaged);  // carries nothing here
    e.targets.project_opened("other");
    CHECK(!e.targets.active() && e.targets.missing());
    e.targets.project_opened("stonebreak");

    // The settings page names the game's folder; the tree itself is what is saved.
    const PreferencePage* page = e.known.preference_pages.find("stonebreak");
    std::string error;
    fs::create_directories(folder / "checkout/stonebreak-game/src/main/resources/sbo/blocks");
    put(folder / "checkout/stonebreak-game/src/main/resources/sbo/blocks/x.sbo", "x");
    CHECK(!e.host.save_settings(*page, Object{{"resources", to_utf8(folder / "settings")}}, &error) && error.contains("no Stonebreak"));
    CHECK(e.host.save_settings(*page, Object{{"resources", to_utf8(folder / "checkout")}}, &error));
    const fs::path tree = normalized(folder / "checkout/stonebreak-game/src/main/resources");
    CHECK(e.targets.place(*t).tree == tree && e.host.setting("stonebreak", "resources") == to_utf8(tree));
    CHECK(e.targets.list(*t, "sbo") == std::vector<std::string>{"sbo/blocks/x.sbo"});
    CHECK(e.targets.read(*t, "sbo/blocks/x.sbo") == "x" && !e.targets.read(*t, "../../../../../settings/stonebreak.properties"));

    // Code: an event, a command, settings.
    e.host.event("projectOpened", Object{{"name", "P"}});
    CHECK(e.known.menu_entries.find("hello.greet"));
    e.known.commands.find("hello.greet")->run();
    CHECK(said == "hello hello world from Stonebreak (1)");
    const PreferencePage* hello = e.known.preference_pages.find("hello");
    CHECK(!e.host.save_settings(*hello, Object{{"times", 9}}, &error));
    CHECK(e.host.save_settings(*hello, Object{{"times", 1}, {"name", "you"}}, &error));
    e.known.commands.find("hello.greet")->run();
    CHECK(said == "hello you from Stonebreak (1)");
    e.host.stopping();
}

void broken_plugins() {
    const TempFolder folder;
    const auto plugin = [&](const std::string& name, const std::string& rest, std::string_view script = {}) {
        put(folder / ("plugins/" + name + "/plugin.json"), R"({"id": ")" + name + R"(", "version": "1", "api": "1.0")" + rest + "}");
        if (!script.empty()) put(folder / ("plugins/" + name + "/logic.lua"), script);
    };
    const std::string two = R"(, "contributes": {"fileTypes": [{"id": "x", "name": "X", "extension": ".x"},)"
                            R"({"id": "x", "name": "again", "extension": ".y"}]})";
    plugin("a-twice", two);
    plugin("b-needs-a", R"(, "requires": ["a-twice"])");
    plugin("c-needs-none", R"(, "requires": ["nobody"])");
    plugin("d-circle", R"(, "requires": ["e-circle"])");
    plugin("e-circle", R"(, "requires": ["d-circle"])");
    put(folder / "plugins/f-new/plugin.json", R"({"id": "f-new", "version": "1", "api": "1.9", "shiny": 1})");
    plugin("g-typo", R"(, "contribute": {})");
    plugin("h-kind", R"(, "contributes": {"gadgets": []})");
    plugin("i-error", R"(, "logic": "logic.lua")", "error('no thanks')");
    plugin("j-endless", R"(, "logic": "logic.lua")", "while true do end");
    plugin("k-silent", R"(, "logic": "logic.lua", "contributes": {"commands": [{"id": "k.run", "title": "Run"}]})", "local x = 1");
    plugin("l-good", R"(, "logic": "logic.lua", "contributes": {"fileTypes": [{"id": "x", "name": "X", "extension": ".x"}]})",
           "assert(io == nil and os == nil and require == nil)\n"
           "local ok, why = pcall(mason.no.such)\nassert(not ok and why:find('no.such'))\n"
           "assert(mason.editor.info().api == '1.0')\n"
           "mason.on('boom', function() error('boom') end)\nmason.on('big', function(p) assert(#p.text == 100000) end)");
    put(folder / "plugins/m-same/plugin.json", R"({"id": "l-good", "version": "2", "api": "1.0"})");
    put(folder / "plugins/n-java.jar", "not a zip");
    fs::create_directories(folder / "plugins/o-empty");

    Editor e(folder / "settings");
    e.host.load({folder / "plugins"});
    using State = PluginHost::State;
    CHECK(e.state("a-twice") == State::failed && e.state("b-needs-a") == State::blocked && e.state("c-needs-none") == State::blocked);
    CHECK(e.state("d-circle") == State::blocked && e.state("e-circle") == State::blocked && e.state("f-new") == State::incompatible);
    CHECK(e.state("i-error") == State::failed && e.state("j-endless") == State::failed && e.state("k-silent") == State::failed);
    CHECK(e.state("h-kind") == State::failed && e.state("l-good") == State::active);
    // What failed left nothing behind: "x" is the good one's.
    CHECK(e.known.file_types.size() == 1 && e.known.file_types.owner_of("x") == "l-good" && e.known.commands.size() == 0);
    const auto count = [&](State s) { return std::ranges::count(e.host.statuses(), s, &PluginHost::Status::state); };
    CHECK(count(State::duplicate) == 1 && count(State::unreadable) == 2);
    CHECK(Log::instance().lines().size() > 5);
    e.host.event("boom");
    CHECK(Log::instance().lines().back().text.contains("boom"));
    const std::size_t lines = Log::instance().lines().size();
    e.host.event("big", Object{{"text", std::string(100000, 'x')}});
    CHECK(Log::instance().lines().size() == lines);
}

void models(const fs::path& game) {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    std::vector<std::pair<std::string, fs::path>> found;
    for (const char* type : {"sbe", "sbo"}) {
        for (fs::recursive_directory_iterator it(game / type), end; it != end; ++it) {
            if (it->is_regular_file() && ModelFile::can_open(it->path(), e.known)) found.emplace_back(type, it->path());
        }
    }
    std::atomic<int> files = 0, sections = 0, clips = 0, smooth = 0, skinned = 0;
    std::atomic<std::size_t> next = 0;
    const auto work = [&] {
        for (std::size_t i = next++; i < found.size(); i = next++) {
            const auto& [type, path] = found[i];
            const auto start = std::chrono::steady_clock::now();
            const std::string why = refusal([&] {
                const ModelFile f = ModelFile::open(path, *read_file(path), e.known);
                CHECK(!f.object_id().empty() && f.type() == type);
                for (const AssetSection* section : std::as_const(e.known.asset_sections).all()) {
                    if (section->file_type != type) continue;
                    for (const std::string& pointer : section->pointers) {
                        const Value& v = f.manifest().at_pointer(pointer);
                        if (v.is_null()) continue;
                        const auto wrong = section->schema.check(v);
                        if (!wrong.empty()) throw std::runtime_error(pointer + wrong.front());
                        ++sections;
                    }
                }
                std::vector<std::string> variants = f.variants();
                variants.insert(variants.begin(), "");
                for (const std::string& v : variants) {
                    const ModelAsset a = f.model(v, {});
                    CHECK(a.vertex_count() > 0 && a.uvs.size() == a.positions.size() / 3 * 2);
                    CHECK(a.skin_ranges.size() == a.positions.size() / 3 * 2 && cr_rig_joint_count(a.rig.get()) == a.joint_count());
                    CHECK(std::ranges::all_of(a.indices, [&](int n) { return n >= 0 && n < a.vertex_count(); }));
                    smooth += !a.normals.empty();
                    skinned += a.influences.size() / 2 > a.positions.size() / 3;
                }
                for (const std::string& s : f.states()) {
                    if (f.has_model(s)) f.model({}, s);
                    if (!f.has_clip(s)) continue;
                    ++clips;
                    CHECK(f.clip(s).duration > 0);
                }
                ++files;
            });
            const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
            if (took.count() > 1) std::printf("%s: %.1f s\n", to_utf8(path.filename()).c_str(), took.count());
            if (!why.empty() && !why.contains("no model")) {
                std::fprintf(stderr, "%s: %s\n", to_utf8(path.filename()).c_str(), why.c_str());
                ++failures;
            }
        }
    };
    {
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency(), 1u, 8u); ++i) workers.emplace_back(work);
        for (std::thread& t : workers) t.join();
    }
    std::printf("models: %d files, %d sections, %d clips, %d smooth, %d skinned\n", files.load(), sections.load(), clips.load(), smooth.load(), skinned.load());
    CHECK(files > 50 && clips > 20);
    CHECK(!refusal([] { load_model("nonsense", Bare::yes); }).empty() && !refusal([] { load_clip("nonsense"); }).empty());
    CHECK(refusal([&] { ModelFile::open("a.xyz", "", e.known); }).contains("no plugin"));

    // A new project's models, from shapes and from the game.
    put(folder / "settings/stonebreak.properties", "resources=" + to_utf8(fs::absolute(game)) + "\n");
    const ProjectTemplate* biome = e.known.templates.find("new-biome");
    const fs::path first = scaffold(*biome, folder / "biome", e.targets, e.known);
    CHECK(first == folder / "biome/Log.omo");
    for (const TemplateModel& m : biome->models) {
        const fs::path file = folder / ("biome/" + m.name + ".omo");
        const auto bytes = read_file(file);
        CHECK(bytes);
        if (!bytes) continue;
        const ModelAsset a = ModelFile::open(file, *bytes, e.known).model({}, {});
        CHECK(a.name == m.name && a.parts.size() == 1 && a.parts[0].triangles == static_cast<int>(a.indices.size() / 3));
        CHECK(a.materials.contains(kOwnTexture) && a.faces[0].lit);  // it shows, though it has no texture
    }
}

void resources() {
    for (const char* id : {"mason-spectrum-dark", "mason-spectrum-light"}) {
        const Theme t = Theme::from_json(*parse_json(*embedded_file(std::string("/themes/") + id + ".json")));
        CHECK(t.id == id && t.colors.size() == 53 && t.status.size() == 4);
    }
    CHECK(refusal([] { Theme::from_json(*parse_json(R"({"id": "x", "name": "X", "colors": {"Text": [2, 0, 0]}})")); }).contains("Text"));
    for (const char* s : {"/shaders/model/lit.vert", "/shaders/model/lit.frag", "/shaders/debug/lines.frag", "/shaders/viewer/grid.frag"}) {
        const std::string source = shader_source(s);
        CHECK(source.starts_with("#version 330 core") && !source.contains("\n#include \""));
    }
    CHECK(!refusal([] { shader_source("/shaders/none"); }).empty());

    Camera c;
    c.set(10, 0, 0, 60);
    CHECK(std::abs(c.position()[2] - 10) < 1e-5f && std::abs(c.view()[14] + 10) < 1e-5f);
    c.set(5, 200, -90, 500);
    CHECK(c.pitch() == Camera::kMaxPitch && c.yaw() == 270 && c.fov() == Camera::kMaxFov);
    c.frame({-1, 0, -1}, {1, 2, 1});
    for (int i = 0; i < 100; ++i) c.update(0.05f);
    CHECK(c.target()[1] == 1 && c.distance() > 1.7f && c.distance() < 5);
}

}  // namespace

// One part a process, so that they run side by side: core, plugins, models [another game's resources].
int main(int argc, char** argv) {
    const std::string_view part = argc > 1 ? argv[1] : "";
    if (part == "core") {
        values();
        settings();
        keys();
        projects();
        schemas();
        resources();
    } else if (part == "plugins") {
        plugins();
        broken_plugins();
    } else if (part == "models") {
        models(argc > 2 ? fs::path(argv[2]) : kGame);
    } else if (part == "projects") {  // by hand: any folder of projects, only read
        int files = 0;
        for (fs::recursive_directory_iterator it(argc > 2 ? argv[2] : "."), end; it != end; ++it) {
            if (it->path().extension() != kProjectExtension) continue;
            const auto text = read_file(it->path());
            const auto file = text ? ProjectFile::parse(*text) : std::nullopt;
            if (!file || file->text() != *text) std::fprintf(stderr, "%s changes\n", to_utf8(it->path()).c_str()), ++failures;
            ++files;
        }
        std::printf("%d projects\n", files);
    } else {
        std::fprintf(stderr, "core, plugins or models?\n");
        return 2;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures.load());
    return failures ? 1 : 0;
}
