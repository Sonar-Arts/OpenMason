// Why an export is blocked, where the recorded worlds of ui_author_assets_test.cpp do not reach: entries that collide, components that contain
// each other or need what the screen does not list, sprites that are not there or lie outside their texture. Then what a running document
// draws and requires: the assets it embeds, and what stands in for an optional one.
#include "ui_doc_rig.hpp"

#include "mason/paint.h"
#include "mason/ui.h"

#include <algorithm>
#include <functional>
#include <memory>

using namespace doc_rig;

// Files of a project by path. A texture is "WxH".
using Files = std::map<std::string, std::string>;

static Value plan(const Doc& doc, const Files& files, const char* mode = "SHARED") {
    return mua("export_plan", arr(doc.archive(), arr(obj("name", "project", "origin", "project")), obj("mode", mode)), [&files](const std::string& question, const Value& about) -> Value {
        if (question == "texture_size") {
            const std::string size = text(about);
            const std::size_t x = size.find('x');
            if (x == std::string::npos) return {};
            return arr(std::stoi(size.substr(0, x)), std::stoi(size.substr(x + 1)));
        }
        const auto file = files.find(text(item(about, 3)));  // rows name their file
        return file == files.end() ? Value() : obj("location", file->first, "bytes", file->second);
    });
}
static bool has(const Value& planned, const std::string& severity, const std::string& code, const std::string& part = {}) {
    const Value found = get(planned, "diagnostics");
    for (const Value& f : *found.array()) if (text(item(f, 0)) == severity && text(item(f, 1)) == code && text(item(f, 4)).contains(part)) return true;
    return false;
}
static bool blocked(const Value& planned) {
    const Value found = get(planned, "diagnostics");
    for (const Value& f : *found.array()) if (text(item(f, 0)) == "ERROR") return true;
    return false;
}

static Doc screen_using(const std::string& id, const std::string& ref) { return screen(id, box("root").kids(box("panel").style("background-image", ref))); }

CASE(collected_entry_collisions_block) {
    // assets/stonebreak/ui/t.omt would be both a file and the directory of t.omt/inner.omt.
    const Files files{{"x/a.omt", "1x1"}, {"x/b.omt", "2x2"}};
    const Doc doc = screen_using("stonebreak:ui/s", "stonebreak:ui/t").with_shared("stonebreak:ui/t", "texture", "1x1", "x/a.omt")
                        .with_shared("stonebreak:ui/t.omt/inner", "texture", "2x2", "x/b.omt");
    const Value all = plan(doc, files, "COLLECT_ALL");
    CHECK(blocked(all), show(all));
    CHECK(has(all, "ERROR", "DUPLICATE_ENTRY"), show(all));
    CHECK(!blocked(plan(doc, files)), "nothing is collected in a shared export, so nothing collides");
}

CASE(component_needing_an_unlisted_shared_dependency_blocks) {
    // A shared component whose own table needs a texture the screen's table does not list.
    const std::string id = "stonebreak:ui/components/badge";
    Doc badge = component(id, box("root").style("background-image", "stonebreak:ui/textures/badge"), contract({})).with_shared("stonebreak:ui/textures/badge", "texture", "3x3", "badge.omt");
    badge.manifest.emplace_back("providers", arr(obj("id", "stonebreak:item-icon", "version", 2)));
    const std::string bytes = write_omui(badge);
    const Doc hud = screen("stonebreak:ui/hud", box("root").kids(inst("b", id))).with_shared(id, "component", bytes, "ui/components/badge.omui");
    const Value planned = plan(hud, {{"ui/components/badge.omui", bytes}});
    CHECK(blocked(planned));
    CHECK(has(planned, "ERROR", "UNRESOLVED_REFERENCE", "stonebreak:ui/textures/badge"), show(planned));
    const Value providers = get(planned, "providers");
    CHECK_EQ(1, providers.array()->size());
    CHECK_EQ("stonebreak:item-icon", get(item(providers, 0), "id"), "component providers join the host requirements");
}

CASE(recursive_composition_through_shared_components_blocks) {
    // a instances b and b instances a; a is the document being exported.
    const std::string a = "stonebreak:ui/components/a", b = "stonebreak:ui/components/b";
    const auto user = [](const std::string& id, const std::string& of, const std::string& bytes) {
        return component(id, box("root").kids(inst("i", of)), contract({})).with_shared(of, "component", bytes, "b.omui");
    };
    const std::string bytes = write_omui(user(b, a, "placeholder"));
    const Value planned = plan(user(a, b, bytes), {{"b.omui", bytes}});
    CHECK(has(planned, "ERROR", "RECURSIVE_COMPONENT"), show(planned));
}

// --- Sprites ---------------------------------------------------------------------------------------------------------------------

static const std::string TEXTURE = "t:ui/textures/frame", SHEET = "t:ui/sprites/frame";

// A nine-slice "panel" over all of a 12 x 12 texture, and a small "dot".
static std::string sheet_bytes(const std::string& texture = TEXTURE) {
    return text(mua("sprites_write", arr(obj("texture", texture, "width", 12, "height", 12, "sprites", arr(
        obj("name", "panel", "x", 0, "y", 0, "w", 12, "h", 12, "slice", obj("left", 3, "top", 3, "right", 3, "bottom", 3)), obj("name", "dot", "x", 4, "y", 4, "w", 4, "h", 4))))));
}
static Value sprites_row(const std::string& bytes, const Strings& needs) {
    return obj("id", SHEET, "kind", "sprites", "sha256", sha256(bytes), "size", bytes.size(), "mode", "shared", "sourceHint", "frame.sprites.json", "requires", needs);
}
static Value plan_sprites(const std::string& texture, const std::string& sheet, const std::string& ref, const Strings& needs = list(TEXTURE)) {
    const Doc doc = screen_using("t:ui/s", ref).with_features(list("ui-sprites")).with_shared(TEXTURE, "texture", texture, "frame.omt").with_dependency(sprites_row(sheet, needs));
    return plan(doc, {{"frame.omt", texture}, {"frame.sprites.json", sheet}});
}

CASE(missing_and_invalid_regions_block_the_export) {
    CHECK(!blocked(plan_sprites("12x12", sheet_bytes(), SHEET + "#panel")), show(plan_sprites("12x12", sheet_bytes(), SHEET + "#panel")));
    CHECK(has(plan_sprites("12x12", sheet_bytes(), SHEET + "#nope"), "ERROR", "UNKNOWN_SPRITE"));

    // The texture was resized after the regions were authored.
    const Value resized = plan_sprites("8x8", sheet_bytes(), SHEET + "#panel");
    CHECK(has(resized, "ERROR", "SPRITE_REGION_INVALID"), "a referenced region outside the texture blocks: " + show(resized));
    CHECK(has(resized, "WARNING", "TEXTURE_SIZE_CHANGED"), "the size change is explained");

    // Only the small dot is used: the out-of-bounds panel is a warning, not a block.
    const Value dot = plan_sprites("8x8", sheet_bytes(), SHEET + "#dot");
    CHECK(!blocked(dot), show(dot));
    CHECK(has(dot, "WARNING", "SPRITE_REGION_INVALID"));
}

CASE(a_sheet_must_be_bound_to_one_texture_of_the_table) {
    // No requires, but the authored texture is in the table: works, with a warning.
    const Value warned = plan_sprites("12x12", sheet_bytes(), SHEET + "#panel", {});
    CHECK(!blocked(warned), show(warned));
    CHECK(show(warned).contains("embedding"));
    // The authored texture id is gone too: nothing to draw from.
    const Value lost = plan_sprites("12x12", sheet_bytes("t:ui/textures/elsewhere"), SHEET + "#panel", {});
    CHECK(blocked(lost));
    CHECK(show(lost).contains("requires no texture"));
}

CASE(export_accepts_a_component_that_embeds_its_own_sprite_sheet) {
    const auto framed = [](const std::string& ref) {
        const std::string sheet = sheet_bytes();
        Doc c = component("t:ui/components/framed", box("root").style("background-image", ref), contract({})).with_features(list("ui-sprites"))
                    .with_embedded(TEXTURE, "texture", "12x12", "assets/frame.omt")
                    .with_dependency(with_field(with_field(without_field(sprites_row(sheet, list(TEXTURE)), "sourceHint"), "mode", "embedded"), "entry", "assets/frame.sprites.json"));
        c.assets.emplace_back("assets/frame.sprites.json", sheet);
        return screen("t:ui/host", box("root").kids(inst("i", "t:ui/components/framed"))).with_features(list("ui-sprites"))
            .with_embedded("t:ui/components/framed", "component", write_omui(c), "assets/c0.omui");
    };
    const Value good = plan(framed(SHEET + "#panel"), {}, "COLLECT_ALL");
    CHECK(!blocked(good), show(good));
    // The component's own sheet is geometry-checked: a reference to a missing sprite still blocks.
    CHECK(has(plan(framed(SHEET + "#nope"), {}, "COLLECT_ALL"), "ERROR", "UNKNOWN_SPRITE"));
}

// --- A running document finds its own assets --------------------------------------------------------------------------------------

// A square picture of colours 0xRRGGBB, its pixels stored as they are.
static std::string png(int side, const std::function<unsigned(int x, int y)>& pixel) {
    const auto big = [](std::uint32_t v) {
        std::string out;
        for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>((v >> shift) & 0xFF);
        return out;
    };
    const auto chunk = [&](const std::string& body) {
        std::uint32_t crc = 0xFFFFFFFF;
        for (const char c : body) {
            crc ^= static_cast<unsigned char>(c);
            for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320U : 0U);
        }
        return big(static_cast<std::uint32_t>(body.size() - 4)) + body + big(~crc);
    };
    std::string rows;
    for (int y = 0; y < side; y++) {
        rows += '\0';
        for (int x = 0; x < side; x++) rows += big(pixel(x, y)).substr(1);
    }
    std::uint32_t a = 1, b = 0;
    for (const char c : rows) a = (a + static_cast<unsigned char>(c)) % 65521, b = (b + a) % 65521;
    const auto low = static_cast<char>(rows.size() & 0xFF), high = static_cast<char>(rows.size() >> 8);
    const std::string stored = std::string("\x78\x01\x01", 3) + low + high + static_cast<char>(~low) + static_cast<char>(~high) + rows + big(b << 16 | a);
    const auto n = static_cast<std::uint32_t>(side);
    return "\x89PNG\r\n\x1A\n" + chunk("IHDR" + big(n) + big(n) + std::string("\x08\x02\0\0\0", 5)) + chunk("IDAT" + stored) + chunk("IEND");
}
static std::string png(int side, unsigned rgb) {
    return png(side, [rgb](int, int) { return rgb; });
}

static std::vector<std::uint8_t> encoded(const Value& v) {
    std::vector<std::uint8_t> out;
    if (!v.is_null()) mason::ui::encode(v, out);
    return out;
}
static Value decoded(const std::uint8_t* bytes, std::int64_t length) {
    if (bytes == nullptr || length <= 0) return {};
    std::size_t at = 0;
    return mason::ui::decode({bytes, static_cast<std::size_t>(length)}, at, mason::ui::kDocumentDepth);
}

// A document as a game runs it, 24 x 24, over files by path.
struct Game {
    explicit Game(const Doc& doc, Files shipped = {}) : Game(write_omui(doc), false, std::move(shipped)) {}
    Game(const std::string& bytes, bool exported, Files shipped) : files(std::move(shipped)) {
        const auto setup = encoded(obj("bytes", bytes, "exported", exported, "content", obj("folder", "ui/", "containers", Array())));
        const std::uint8_t* out = nullptr;
        std::int64_t length = 0;
        document.reset(mui_document_load(setup.data(), std::ssize(setup), ask, this, &out, &length));
        if (document == nullptr) throw std::runtime_error(std::string(mui_last_error()) + show(decoded(out, length)));
        const mui_host host{this, ask};
        ui.reset(mui_open_document(document.get(), nullptr, 0, &host, &out, &length));
        if (ui == nullptr) throw std::runtime_error(std::string(mui_last_error()) + show(decoded(out, length)));
    }
    static std::vector<std::uint8_t> offer() { return encoded(obj("uiApi", 1, "layoutSemantics", arr("flex-1"), "hostApis", Object(), "providers", Object(), "roots", Object())); }
    Value findings() {
        const auto offer = Game::offer();
        const std::uint8_t* out = nullptr;
        const std::int64_t length = mui_document_check(document.get(), offer.data(), std::ssize(offer), ask, this, &out);
        return decoded(out, length);
    }
    std::uint32_t color(int x, int y) {
        const std::unique_ptr<mp_surface, Close> surface(mp_raster_create(24, 24));
        mp_surface_clear(surface.get(), 0xFF000000);
        if (mui_layout(ui.get(), 24, 24, 1, 1) < 0 || mui_paint(ui.get(), surface.get(), 1) < 0) throw std::runtime_error(mui_last_error());
        return mp_surface_color_at(surface.get(), x, y);
    }

    struct Close {
        void operator()(mui_document* d) const { mui_document_release(d); }
        void operator()(mui_instance* i) const { mui_close(i); }
        void operator()(mp_surface* s) const { mp_surface_destroy(s); }
    };
    static std::int64_t ask(void* user, const char* question, const std::uint8_t* in, std::int64_t length, const std::uint8_t** out) {
        auto& me = *static_cast<Game*>(user);
        if (std::string(question) != "read") return 0;
        const std::string path = text(decoded(in, length));
        me.asked.push_back(path);
        const auto file = me.files.find(path);
        if (file == me.files.end()) return 0;
        me.answer = encoded(Value(file->second));
        *out = me.answer.data();
        return std::ssize(me.answer);
    }

    Files files;
    Strings asked;
    std::vector<std::uint8_t> answer;
    std::unique_ptr<mui_document, Close> document;
    std::unique_ptr<mui_instance, Close> ui;
};

// What a developer reads while it lives.
struct Log {
    Log() { mui_set_log([](void* me, std::int32_t, const char* line) { static_cast<Log*>(me)->lines.push_back(line); }, this); }
    ~Log() { mui_set_log(nullptr, nullptr); }
    Log(const Log&) = delete;
    std::ptrdiff_t count(const std::string& code, const std::string& part = {}) const {
        return std::ranges::count_if(lines, [&](const std::string& line) { return line.contains(code) && line.contains(part); });
    }
    Strings lines;
};

static N picture(const std::string& key, const std::string& ref) { return box(key).style("background-image", ref).style("width", 12).style("height", 12); }

CASE(runtime_follows_optional_fallbacks_and_reports_them) {
    const std::string fancy = "t:ui/textures/fancy", plain = "t:ui/textures/plain", green = png(3, 0x00FF00);
    const Value missing = obj("id", fancy, "kind", "image", "sha256", sha256("fancy"), "size", 5, "mode", "shared", "requires", Array(), "optional", true, "fallback", plain);
    const Log log;
    Game game(screen("t:ui/s", box("root").kids(picture("panel", fancy))).with_dependency(missing).with_shared(plain, "image", green, "t/ui/textures/plain.png"),
              {{"ui/t/ui/textures/plain.png", green}});
    CHECK_EQ(0xFF00FF00U, game.color(6, 6), "a missing optional row draws its fallback, as export promised: " + show(game.asked));
    CHECK_EQ(1, log.count("MISSING_ENTRY", "using fallback"), show(log.lines));
}

// A texture with a red corner, a blue border and a grey middle, drawn through the sheet above.
static unsigned frame_pixel(int x, int y) { return x < 3 && y < 3 ? 0xFF0000 : x < 3 || y < 3 || x >= 9 || y >= 9 ? 0x0000FF : 0x808080; }
static Doc framed(const std::string& texture, const N& root) {
    return screen("t:ui/s", root).with_features(list("ui-sprites")).with_shared(TEXTURE, "image", texture, "t/ui/textures/frame.png").with_dependency(sprites_row(sheet_bytes(), list(TEXTURE)));
}
static const std::string TEXTURE_FILE = "ui/t/ui/textures/frame.png", SHEET_FILE = "ui/t/ui/sprites/frame.sprites.json";

CASE(invalid_regions_draw_nothing_and_are_reported_once) {
    // The texture was cropped to 8 x 8 after the regions were authored.
    const std::string cropped = png(8, frame_pixel);
    const Log log;
    Game game(framed(cropped, box("root").kids(picture("panel", SHEET + "#panel"), node("dot", "Image").prop("source", SHEET + "#dot"), node("ghost", "Image").prop("source", SHEET + "#nope"))),
              {{TEXTURE_FILE, cropped}, {SHEET_FILE, sheet_bytes()}});
    for (int y = 0; y < 12; y++) CHECK_EQ(0xFF000000U, game.color(1, y), "the panel is not drawn");
    CHECK_EQ(0xFF808080U, game.color(0, 12), "regions still inside keep drawing: " + show(log.lines));
    game.color(0, 0);
    CHECK_EQ(1, log.count("SPRITE_REGION_INVALID"), show(log.lines));
    CHECK_EQ(1, log.count("TEXTURE_SIZE_CHANGED"));
    CHECK_EQ(1, log.count("UNKNOWN_SPRITE", "nope"));
}

CASE(sources_are_read_once_and_again_for_another_version) {
    const std::string before = png(12, frame_pixel), after = png(12, 0x00FFFF);
    Game game(framed(before, box("root").kids(picture("panel", SHEET + "#panel"))), {{TEXTURE_FILE, before}, {SHEET_FILE, sheet_bytes()}});
    CHECK_EQ(0xFFFF0000U, game.color(0, 0));
    const std::size_t read = game.asked.size();
    game.files[TEXTURE_FILE] = after;
    for (int i = 0; i < 30; i++) {
        mui_frame(game.ui.get(), 0.02);
        game.color(0, 0);
    }
    CHECK_EQ(read, game.asked.size(), "frames never touch the sources again");
    CHECK_EQ(0xFFFF0000U, game.color(0, 0), "what was read is remembered");
    const std::uint8_t* why = nullptr;
    const auto offer = Game::offer();
    CHECK_EQ(0, mui_replace_document(game.ui.get(), game.document.get(), offer.data(), std::ssize(offer), &why), "the same document, as a game does when a file was saved");
    CHECK_EQ(0xFF00FFFFU, game.color(0, 0), "the save shows");
}

CASE(components_embedding_the_same_id_draw_their_own_bytes) {
    const std::string icon = "t:ui/textures/icon", a = "t:ui/components/a", b = "t:ui/components/b";
    const auto showing = [&](const std::string& id, unsigned rgb) {
        return write_omui(component(id, picture("root", icon), contract({})).with_embedded(icon, "image", png(2, rgb), "assets/icon.png"));
    };
    Game game(screen("t:ui/host", box("root").kids(inst("i0", a), inst("i1", b))).with_embedded(a, "component", showing(a, 0xFF0000), "assets/c0.omui")
                  .with_embedded(b, "component", showing(b, 0x0000FF), "assets/c1.omui"));
    CHECK_EQ(0xFFFF0000U, game.color(6, 6));
    CHECK_EQ(0xFF0000FFU, game.color(6, 18), "b's snapshot, not the first table that lists the id");
}

// Its scripts run; the text of the element "out", if there is one.
static std::string scripted(Game& game, const std::string& module) {
    const auto call = [&](const char* operation, const Array& arguments = {}) {
        const auto in = encoded(arguments);
        const std::uint8_t* out = nullptr;
        const std::int64_t length = mui_call(game.ui.get(), operation, in.data(), std::ssize(in), &out);
        if (length < 0) throw std::runtime_error(mui_last_error());
        return decoded(out, length);
    };
    call("scripts_load");
    call("scripts_open");
    const Value problems = call("script_diagnostics");
    CHECK(problems.array() == nullptr || problems.array()->empty(), show(problems));
    const Strings modules = texts(get(call("scripts"), "modules"));
    CHECK(std::ranges::find(modules, module) != modules.end(), show(modules));
    const Value out = call("find", arr("out"));
    return out.is_null() ? std::string() : text(call("prop", arr(out, "text")));
}

CASE(an_embedded_module_travels_with_the_document_and_its_export) {
    const Doc doc = screen("t:ui/emb", box("root").kids(label("out", "").name("out")))
                        .with_embedded("t:ui/scripts/embedded_util", "script", "return { greet = function() return 'from embedded' end }", "assets/scripts/embedded_util.lua")
                        .with_code("local util = require(\"t:ui/scripts/embedded_util\")\nfunction on_open(ui) ui.q(\"#out\"):setText(util.greet()) end\n");
    Game game(doc);
    CHECK_EQ("from embedded", scripted(game, "main.lua"));
    CHECK(game.asked.empty(), "nothing is looked for outside the document");
    // A shared export keeps the embedded row in its embedded source document.
    Game shipped(write_sbui(export_sbui(doc)), true, {});
    CHECK_EQ("from embedded", scripted(shipped, "main.lua"));
}

static const std::string COMMON_LUA = "local M = {}\n\n--- Does nothing; graphs call it to show a Lua call.\n---@param label string?\nfunction M.noop(label) end\n\nreturn M\n";

// The pause menu needs a module, a sheet and a picture that others share.
CASE(a_shared_module_is_found_in_the_content_in_an_export_and_after_a_portable_import) {
    const Doc pause = pause_menu();
    const std::map<std::string, std::string> shared{{COMMON_LUA_ID, COMMON_LUA},
                                                    {THEME_ID, R"({"id": "stone", "rules": [], "states": [], "variables": {}})"}, {PANEL_TEXTURE_ID, png(4, 0x808080)}};
    const auto path = [](const std::string& id, const std::string& extension) { return "ui/stonebreak/" + id.substr(id.find(':') + 1) + extension; };
    Game game(pause, {{path(COMMON_LUA_ID, ".lua"), shared.at(COMMON_LUA_ID)}, {path(THEME_ID, ".uss.json"), shared.at(THEME_ID)}, {path(PANEL_TEXTURE_ID, ".png"), shared.at(PANEL_TEXTURE_ID)}});
    scripted(game, "pause.lua");
    CHECK(!game.asked.empty());

    const Value all = export_sbui(pause, {.collected = shared, .collect_all = true});
    Game shipped(write_sbui(all), true, {});
    scripted(shipped, "pause.lua");
    Game imported(import_portable(all).doc);
    scripted(imported, "pause.lua");
}

// --- What a host must have --------------------------------------------------------------------------------------------------------

CASE(an_optional_capability_is_a_warning_a_required_one_an_error) {
    Doc doc = screen("t:ui/x", box("root"));
    doc.manifest.emplace_back("hostApis", arr(obj("id", "t:needed", "version", 1), obj("id", "t:nice", "version", 1, "optional", true)));
    Game game(doc);
    const Value findings = game.findings();
    CHECK_EQ(2, findings.array()->size(), show(findings));
    for (const Value& f : *findings.array()) {
        CHECK_EQ("UNSUPPORTED_HOST_API", item(f, 1));
        CHECK_EQ(text(item(f, 4)).contains("t:nice") ? "WARNING" : "ERROR", item(f, 0), show(f));
    }
}
