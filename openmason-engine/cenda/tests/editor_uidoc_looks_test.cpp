// What a game's plugin says about its UI (contract kind uiHosts), and its painter in Lua: Stonebreak's paints exactly what the game's own
// painters do. Their pictures are recorded by Stonebreak's UiLooksRecordingTest (fixtures/editor/uidoc/looks).

#include "core/value.hpp"
#include "plugin/host.hpp"
#include "sbui.hpp"
#include "uidoc/game_ui.hpp"
#include "uidoc/screen.hpp"

#if MASON_EDITOR_PAINT
#include "mason/paint.h"
#endif

#include <algorithm>
#include <cstdio>
#include <map>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

const fs::path kFixtures = MASON_EDITOR_FIXTURES;
// Curves are the same only where the pictures were made: with Skia's x86 rasterizer.
#if defined(__linux__) && defined(__x86_64__)
constexpr bool kCompare = true;
#else
constexpr bool kCompare = false;
#endif

std::string text_of(const fs::path& file) { return read_file(file).value_or(""); }

// An editor with Stonebreak's plugin, whose resources are the fixtures of the game.
struct World {
    Contributions known;
    GameTargets targets{known.targets};
    PluginHost host{known, targets, kFixtures / "none"};

    World() {
        known.add_core_file_types();
        host.load({kFixtures / "plugins"});
        for (GameTarget* t : known.targets.all()) t->resources.packaged = open_folder(MASON_GAME_FIXTURES);
        targets.set_working_folder(fs::path(MASON_GAME_FIXTURES).root_path());
    }
};

void what_the_plugin_says() {
    World w;
    for (const auto& s : w.host.statuses()) if (s.state != PluginHost::State::active) std::fprintf(stderr, "%s: %s\n", s.id.c_str(), s.detail.c_str());
    const GameUi ui(w.known, w.targets);
    CHECK(ui.game().host != nullptr);
    if (!ui.game().host) return;
    CHECK(ui.game().host->host_apis.at("stonebreak:hud") >= 3);
    CHECK(ui.game().host->providers.contains("stonebreak:item-icon"));
    CHECK(ui.game().host->roots.contains("furnace") && !ui.game().host->actions.empty());
    CHECK(ui.game().content == "ui/content/UI");
    CHECK(ui.game().packaged.size() == 1);
    CHECK(ui.game().textures.size() == 1 && ui.game().textures.front().extension == ".sbt");
    CHECK(ui.font() == text_of(fs::path(MASON_GAME_FIXTURES) / "fonts/Minecraft.ttf"));

    // A preview of a document of the game has its data.
    author::Archive document;
    CHECK(!ui.fixture(document));
    document.manifest.host_apis.push_back({"demo:hud", 1, false});
    CHECK(!ui.fixture(document));
    document.manifest.host_apis.push_back({"stonebreak:hud", 1, false});
    CHECK(ui.fixture(document) && ui.fixture(document)->name == "ui/fixtures/game-host.fixture.json" && ui.fixture(document)->json.starts_with("{"));

    CHECK(ui.widgets().size() == 1 && ui.widgets().front().type == "stonebreak:ItemSlot" && ui.widgets().front().role == "cell");
    CHECK(ui.widgets().front().properties.front().name == "provider");
    CHECK(ui.widget_aliases().at("ItemSlot") == "stonebreak:ItemSlot");
    CHECK(ui.look().provider_widgets == std::vector<std::string>{"stonebreak:ItemSlot"});

    const auto surfaces = ui.theme_names("-sb-surface"), symbols = ui.theme_names("-sb-symbol");
    CHECK(surfaces.size() == 7 + 21 && std::ranges::is_sorted(surfaces) && std::ranges::contains(surfaces, "stonebreak:hotbar"));
    CHECK(symbols.size() == 22 + 5 && std::ranges::contains(symbols, "stonebreak:heart") && !std::ranges::contains(symbols, "heart"));
    CHECK(ui.theme_names("color").empty());

    // For another game its host is gone; its theme stays, as in the Java editor.
    w.targets.project_opened("elsewhere");
    const GameUi other(w.known, w.targets);
    CHECK(!other.game().host && other.game().packaged.empty() && !other.fixture(document));
    CHECK(other.widgets().size() == 1 && other.theme_names("-sb-surface") == surfaces);
    CHECK(other.font().size() > 1000 && other.font() != ui.font());
}

#if MASON_EDITOR_PAINT

Looks::Kind kind_of(const std::string& word) {
    return word == "surface" ? Looks::Kind::surface : word == "symbol" ? Looks::Kind::symbol : word == "widget" ? Looks::Kind::widget : Looks::Kind::provider;
}
ui::Value to_ui(const Value& v) {
    std::vector<std::uint8_t> bytes;
    encode(v, bytes);
    std::size_t at = 0;
    return ui::decode(bytes, at);
}
bool has(const Value& list, const std::string& word) { return list.array() && std::ranges::contains(*list.array(), Value(word)); }

std::unique_ptr<Looks> stonebreaks() {
    const auto read = [](std::string_view path) { return read_file(fs::path(MASON_GAME_FIXTURES) / from_utf8(path.starts_with('/') ? path.substr(1) : path)); };
    const TextureContainer sbt{"stonebreak.sbt", ".sbt"};
    return std::make_unique<Looks>(text_of(kFixtures / "plugins/stonebreak/ui/looks.lua"), "looks.lua", Looks::Files{read, {sbt}, nullptr});
}

// Every sheet has the pixels Java painted.
void paints_what_the_game_paints(const std::string& only) {
    const fs::path folder = kFixtures / "uidoc/looks";
    const Value all = parse_json(text_of(folder / "looks.json")).value_or(Value());
    const auto looks = stonebreaks();
    looks->time = [&] { return Looks::Time{all["seconds"].as_number(0), all["millis"].as_integer(0)}; };
    CHECK(all["sheets"].object() && all["sheets"].object()->size() == 5);
    for (const auto& [name, sheet] : all["sheets"].object() ? *all["sheets"].object() : Object{}) {
        if (!only.empty() && only != name) continue;
        const int width = static_cast<int>(sheet["width"].as_integer(0)), height = static_cast<int>(sheet["height"].as_integer(0));
        RasterSurface surface(width, height);
        clear(surface.get(), static_cast<std::uint32_t>(all["backdrop"].as_integer(0)));
        for (const Value& c : *sheet["cases"].array()) {
            const Array& r = *c["rect"].array();
            const auto real = [&](std::size_t i) { return static_cast<float>(r[i].as_number(0)); };
            const std::string thing = c["name"].as_string();
            Looks::Task task{kind_of(c["kind"].as_string()), thing, {real(0), real(1), real(2), real(3)}, static_cast<float>(c["scale"].as_number(1))};
            task.color = static_cast<std::uint32_t>(c["color"].as_integer(0));
            task.shadow = static_cast<std::uint32_t>(c["shadow"].as_integer(0));
            task.element = [&](std::string_view what, const std::string& key) -> ui::Value {
                if (what == "prop") return to_ui(c["props"][key]);
                if (what == "custom") return to_ui(c["customs"][key]);
                if (what == "state") return has(c["states"], key);
                if (what == "class") return has(c["classes"], key);
                const mp_paint blue{0xFF3366FF, 1, 0, MP_PAINT_AA, nullptr, nullptr, nullptr};  // the provider of a slot
                mp_draw_rect(&surface.get(), task.box.x + 8, task.box.y + 8, task.box.x + 18, task.box.y + 18, &blue);
                return {};
            };
            try {
                if (!looks->paint(surface.get(), task)) {
                    std::fprintf(stderr, "nobody paints %s\n", thing.c_str());
                    ++failures;
                }
            } catch (const std::exception& e) {
                std::fprintf(stderr, "%s: %s\n", thing.c_str(), e.what());
                ++failures;
            }
        }
        const std::string png = text_of(folder / (name + ".png"));
        int w = 0, h = 0;
        std::vector<std::uint8_t> wanted(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        CHECK(mp_decode_pixels(reinterpret_cast<const std::uint8_t*>(png.data()), std::ssize(png), MP_RGBA_UNPREMUL, &w, &h, wanted.data(), std::ssize(wanted)) == MP_OK);
        CHECK(w == width && h == height);
        const cenda::omformat::RgbaImage is = surface.image();
        // By what is painted there, so that a failure says which.
        std::map<std::string, std::pair<int, int>> different;  // pixels, and by how much at most
        for (std::size_t i = 0; i < wanted.size(); i += 4) {
            int most = 0;
            for (std::size_t k = 0; k < 4; ++k) most = std::max(most, std::abs(int{is.pixels[i + k]} - int{wanted[i + k]}));
            if (most == 0) continue;
            const int x = static_cast<int>(i / 4) % width, y = static_cast<int>(i / 4) / width;
            std::string where = "?";
            int number = 0;
            for (const Value& c : *sheet["cases"].array()) {
                const Array& r = *c["rect"].array();
                if (x >= r[0].as_number(0) - 12 && y >= r[1].as_number(0) - 12 && x < r[0].as_number(0) + r[2].as_number(0) + 12 && y < r[1].as_number(0) + r[3].as_number(0) + 12) {
                    where = c["name"].as_string() + " #" + std::to_string(number);
                }
                ++number;
            }
            auto& d = different[where];
            ++d.first;
            d.second = std::max(d.second, most);
        }
        for (const auto& [where, d] : different) {
            if (!kCompare) break;
            std::fprintf(stderr, "%s: %s: %d pixels differ, by up to %d\n", name.c_str(), where.c_str(), d.first, d.second);
            ++failures;
        }
        // What needs the game's own GL stays a placeholder.
        if (name == "providers") CHECK(!looks->paints(Looks::Kind::provider, "stonebreak:item-icon") && !looks->paints(Looks::Kind::provider, "stonebreak:entity-preview"));
    }
}

// Every screen the game ships finds all it wants, but for the providers that need the game's own GL.
void in_the_games_screens() {
    World w;
    const GameUi game(w.known, w.targets);
    game.publish();
    const fs::path shared = fs::path(MASON_GAME_FIXTURES) / "ui/shared";
    ScreenOptions options;
    options.sources = {author::mounted_source(std::nullopt, "", {{".sbt"}}, [&](const std::string& path) -> std::optional<author::Bytes> {
        auto bytes = read_file(shared / path);
        return bytes ? std::optional(author::Bytes(std::move(*bytes))) : std::nullopt;
    })};
    options.textures = game.game().textures;
    options.look = game.look();
    author::SbuiOptions reading;
    reading.reject_stale = false;
    int screens = 0, placeholders = 0;
    for (const auto& file : fs::directory_iterator(fs::path(MASON_GAME_FIXTURES) / "ui/documents")) {
        if (file.path().extension() != ".sbui") continue;
        const auto exported = std::make_shared<const author::SbuiArchive>(author::read_sbui(text_of(file.path()), reading).archive);
        const auto fixture = game.fixture(exported->source);
        options.fixtures = fixture ? Fixtures::parse(fixture->json, fixture->name, exported->source.manifest) : nullptr;
        Screen screen(exported, options);
        constexpr ui::Metrics kFrame{1280, 720, 1, 1};
        for (int i = 0; i < 3; ++i) {
            if (screen.fixtures()) screen.fixtures()->drain();
            screen.frame(0.05);
            screen.layout(kFrame);
        }
        const RasterSurface surface(1280, 720);
        screen.paint(surface.get());
        for (const ui::Diagnostic& d : screen.diagnostics()) {
            if (d.code == "MISSING_DRAW_PROVIDER") {
                const std::size_t from = d.message.find('\'') + 1;
                const std::string id = d.message.substr(from, d.message.find('\'', from) - from);
                const bool gl = id == "stonebreak:item-icon" || id == "stonebreak:entity-preview";
                placeholders += gl;
                if (gl || !game.game().host->providers.contains(id)) continue;  // some of these screens are older than the game's host
            }
            if (!(d.code.contains("DRAW_PROVIDER") || d.code == "UNKNOWN_SURFACE" || d.code == "UNKNOWN_SYMBOL")) continue;
            std::fprintf(stderr, "%s: %s %s\n", to_utf8(file.path().filename()).c_str(), d.element.c_str(), d.message.c_str());
            ++failures;
        }
        ++screens;
    }
    CHECK(screens == 27 && placeholders > 0);
}

void a_script_that_fails() {
    const auto looks = [](const std::string& script) { return std::make_unique<Looks>(script, "test.lua", Looks::Files{}); };
    const auto refused = [&](const std::string& script) {
        try {
            looks(script);
            return std::string();
        } catch (const std::runtime_error& e) {
            return std::string(e.what());
        }
    };
    CHECK(refused("mason.surface('plain', function() end)").contains("namespaced"));
    CHECK(refused("mason.surface('a:b', function() end) mason.surface('a:b', function() end)").contains("already there"));
    CHECK(refused("mason.surface('a:b')").contains("a name and a function"));
    CHECK(refused("io.open('x')").contains("test.lua:1"));

    const auto l = looks(R"lua(
        local count = 0
        mason.surface("t:save", function(c, x, y, w, h) c.save() c.translate(50, 0) c.clip(0, 0, 1, 1) end)
        mason.surface("t:fill", function(c, x, y, w, h) c.rect(x, y, w, h, 0xFFFF0000) end, "fill")
        mason.surface("t:error", function(c) c.translate(50, 0) error("oh no") end)
        mason.surface("t:unknown", function(c) c.triangle(1, 2, 3) end)
        mason.surface("t:forever", function(c) while true do count = count + 1 end end)
        mason.surface("t:late", function() mason.surface("t:more", function() end) end)
        mason.surface("t:text", function(c, x, y) c.text("Mason", x, y, 14, 0xFFFFFFFF, "center") if c.text_width("Mason", 14) < 20 then error("narrow") end end)
        mason.surface("t:missing", function(c, x, y) c.image("nowhere.png", x, y, 9, 9) c.rect(x, y, 9, 9, { image = "nowhere.png" }) end)
    )lua");
    RasterSurface surface(64, 16);
    const auto paint = [&](std::string_view name) -> std::string {
        try {
            return l->paint(surface.get(), {Looks::Kind::surface, name, {2, 2, 8, 8}}) ? "painted" : "unknown";
        } catch (const std::runtime_error& e) {
            return e.what();
        }
    };
    CHECK(paint("t:nothing") == "unknown");
    CHECK(paint("t:save") == "painted");
    CHECK(paint("t:error").contains("oh no"));
    CHECK(paint("t:unknown").contains("the canvas has no triangle"));
    CHECK(paint("t:late").contains("when the script is loaded"));
    CHECK(paint("t:missing") == "painted" && surface.color(4, 4) == 0);
    CHECK(paint("fill") == "painted" && surface.color(4, 4) == 0xFFFF0000 && surface.color(60, 4) == 0);  // nothing moved it
    CHECK(paint("t:text") == "painted");
    CHECK(paint("t:forever").contains("took too long"));
    const auto before = std::chrono::steady_clock::now();
    CHECK(paint("t:forever").contains("took too long"));
    CHECK(std::chrono::steady_clock::now() - before < std::chrono::milliseconds(100));  // not tried again
    CHECK(paint("t:fill") == "painted");
}

#endif

}  // namespace

int main(int argc, char** argv) {
    what_the_plugin_says();
#if MASON_EDITOR_PAINT
    paints_what_the_game_paints(argc > 1 ? argv[1] : "");
    in_the_games_screens();
    a_script_that_fails();
#else
    (void)argc, (void)argv;
#endif
    if (failures == 0) std::puts("editor_uidoc_looks: ok");
    return failures == 0 ? 0 : 1;
}
