// A small game with objects of its own (".thg") and a plugin that draws some of their data with scripts: for the tests of asset forms.
#pragma once

#include "omformat/omo.hpp"
#include "plugin/manifest.hpp"

#include <chrono>

namespace cenda::omformat::import::detail {
std::vector<std::byte> encode_png(const unsigned char* pixels, int width, int height, int channels);
}

namespace small_game {

using namespace mason::editor;

inline constexpr const char* kManifest = R"({
  "id": "small", "version": "1", "api": "1.5",
  "contributes": {
    "fileTypes": [{ "id": "thg", "name": "Thing", "extension": ".thg" }, { "id": "bst", "name": "Beast", "extension": ".bst" }],
    "gameTargets": [{ "id": "small", "name": "Small", "namespace": "small", "folders": { "thg": "things", "thg.block": "things/blocks", "thg.item": "things/items", "bst.pet": "beasts" },
                      "resources": { "search": "game" } }],
    "assetContainers": [
      { "fileType": "thg", "name": "THG", "model": "model.omo", "texture": "texture.omt",
        "fields": { "version": "1", "objectId": "$id", "objectName": "$name", "objectType": "$type", "omoFile": "$model?", "textureFile": "$texture?", "rendering": { "keep": { "layer": "SOLID" } } },
        "gather": { "into": "/extensions/small:play", "fields": ["props", "drops", "sets"] },
        "types": { "block": "Block", "item": "Item" }, "idList": "things" },
      { "fileType": "bst", "name": "BST", "model": "model.omo", "fields": { "version": "1", "objectId": "$id", "objectName": "$name", "omoFile": "$model" } }
    ],
    "numericIds": [
      { "id": "small.blocks", "title": "Blocks", "fileType": "thg", "type": "block", "folder": "thg.block", "number": ["/props/number", "/extensions/small:play/props/number"],
        "reserved": [{ "number": 1, "object": "builtin:air", "name": "Air" }] },
      { "id": "small.items", "title": "Items", "fileType": "thg", "type": "item", "folder": "thg.item", "number": ["/props/number", "/extensions/small:play/props/number"], "first": 1000, "texturesOnly": true }
    ],
    "objectGroups": [{ "id": "small.sets", "title": "Dictionaries", "label": "dict", "prefix": "#", "pointer": ["/sets", "/extensions/small:play/sets"] }],
    "assetForms": [{ "id": "small.forms", "files": ["common.lua", "forms.lua"] }],
    "assetSections": [
      { "id": "small.props", "title": "Props", "fileType": "thg", "order": 10, "pointer": ["/props", "/extensions/small:play/props"],
        "schema": { "type": ["object", "null"], "properties": { "number": { "type": "integer", "minimum": 0 }, "weight": { "type": "number" } } } },
      { "id": "small.drops", "title": "Drops", "fileType": "thg", "order": 20, "form": "drops", "in": ["editor", "export"], "pointer": ["/drops", "/extensions/small:play/drops"],
        "schema": { "type": "object", "properties": { "list": { "type": "array", "items": { "type": "object", "properties": {
                    "object": { "type": "string" }, "min": { "type": "integer" }, "chance": { "type": "number" } } } }, "rest": { "type": "array" } } } },
      { "id": "small.rendering", "title": "Rendering", "fileType": "thg", "order": 30, "form": "rendering", "place": "metadata", "pointer": "/rendering",
        "schema": { "type": "object", "properties": { "layer": { "type": "string" }, "glow": { "type": "number" } } } },
      { "id": "small.bad", "title": "Bad", "fileType": "thg", "order": 40, "form": "bad", "pointer": "/extensions/small:play/bad", "schema": { "type": "object" } },
      { "id": "small.slow", "title": "Slow", "fileType": "thg", "order": 50, "form": "slow", "pointer": "/extensions/small:play/slow", "schema": { "type": "object" } },
      { "id": "small.widgets", "title": "Widgets", "fileType": "bst", "form": "widgets", "pointer": "/widgets", "schema": { "type": "object" } }
    ]
  }
})";

inline constexpr const char* kCommon = "function known(ref) return mason.objects.describe(ref) end\n";

inline constexpr const char* kForms = R"lua(
local seen, wait = {}, true

mason.form("drops", {
  load = function(all, asset)
    seen[asset.opened] = true
    local lines = mason.list {}
    for i, d in ipairs(all.drops and all.drops.list or {}) do lines[i] = { object = d.object, min = d.min or 1, chance = d.chance or 1.0 } end
    return { on = all.drops ~= nil, lines = lines, names = all.drops and mason.names(all.drops) or mason.list {} }
  end,
  draw = function(ui, form, asset)
    local on = ui.checkbox("Custom drops", form.on)
    if on ~= nil then form.on = on; ui.edit("Drops on or off") end
    if ui.button("Add") then form.lines[#form.lines + 1] = { object = "small:oak", min = 1, chance = 0.5 }; ui.edit() end
    if ui.button("Clear") then while #form.lines > 0 do table.remove(form.lines) end; ui.edit() end
  end,
  check = function(form, asset)
    for i, line in ipairs(form.lines) do if line.object == "" then return "Drop " .. i .. " of " .. asset.id .. " has no object" end end
  end,
  write = function(form, all, asset)
    if not form.on then all.drops = nil; return end
    all.drops = { rest = mason.list {}, list = form.lines }
  end,
})

-- Of older files it takes what they have among the props.
mason.form("rendering", {
  load = function(all) return all.rendering or { layer = "SOLID" } end,
  draw = function(ui, form) if ui.button("Glow") then form.glow = 1; ui.edit() end end,
  write = function(form, all) all.rendering = mason.object({ "glow", "layer" }, form) end,
})

mason.form("bad", {
  load = function(all) return all.bad or { n = 0 } end,
  draw = function(ui, form)
    ui.table("t", { columns = { "a" } }, function() ui.row(); ui.cell(); ui.scope("x", function() ui.group(function() form.n = form.gone.more end) end) end)
  end,
  check = function(form) if form.n == 7 then error("seven") end end,
  write = function(form, all) all.bad = { broken = true }; error("not today") end,
})

mason.form("slow", {
  load = function() return { n = 0 } end,
  draw = function(ui, form) if wait then while true do form.n = form.n + 1 end end end,
})

-- One of everything there is.
local function button(g, x, y, w, h, s)
  local t = g.theme
  g.round(x, y, w, h, h / 2, g.shade(g.mix(t.surface, t.hover, s.hover), -0.05 * s.press))
  g.outline(x, y, w, h, h / 2, 1, g.alpha(t.border, 0.5 + s.selected / 2))
  g.text("Aa \u{2212}", x + w / 2, y + h / 2, "center", "medium", g.label, t.dim)
end
mason.form("widgets", {
  load = function()
    return { text = "abc", typed = "", int = 5, number = 0.25, xyz = { 1.0, 2.0, 3.0 }, slid = 3, chance = 50.0, choice = "one", pressed = mason.list {}, on = false, picked = "small:stick" }
  end,
  draw = function(ui, form, asset)
    local function log(what) form.pressed[#form.pressed + 1] = what; ui.edit("Press " .. what) end
    ui.text "text" ui.dim "dim" ui.wrapped "wrapped" ui.colored("colored", 0xFFFF7359) ui.tone("warning", "tone") ui.error "error" ui.heading "Heading"
    ui.separator() ui.gap(4) ui.spacing() ui.indent(20) ui.unindent(20)
    if ui.button("Button", 120, 30) then log "button" end
    ui.help "of a button"
    ui.same_line() if ui.small_button "Small" then log "small" end
    ui.same_line(320) if ui.soft_danger("Remove", 70) then log "remove" end
    local on = ui.checkbox("Check", form.on) if on ~= nil then form.on = on; ui.edit() end
    ui.width(160) local text = ui.input("Text", form.text, "hint") if text then form.text = text; ui.edit("Type") end
    local typed, entered = ui.input("Typed", form.typed, "hint", true)
    if typed then form.typed = typed; ui.edit() end
    if entered then log("entered " .. form.typed) end
    local n = ui.int("Int", form.int) if n then form.int = n; ui.edit() end
    n = ui.number("Number", form.number, 0.05, 0.1, "%.2f") if n then form.number = n; ui.edit() end
    local v = ui.number3("Place", form.xyz) if v then form.xyz = v; ui.edit() end
    n = ui.slide_int("Slide", form.slid, 0, 64) if n then form.slid = n; ui.edit() end
    n = ui.slide("Chance", form.chance, 0, 100, "%.0f%%") if n then form.chance = n; ui.edit() end
    ui.combo("Combo", form.choice, function()
      for _, c in ipairs { "one", "two" } do if ui.selectable(c, c == form.choice) then form.choice = c; ui.edit("Choose") end end
    end)
    ui.table("Table", { columns = { "Tier", "" }, flags = { "row_bg", "inner_h", "fit" } }, function() ui.row() ui.cell() ui.text "1" ui.cell() ui.text "2" end)
    ui.group(function() ui.scope("inner", function() ui.rounding(6, function() if ui.button "Button" then log "inner" end end) end) end)
    if ui.button "Menu" then ui.open_popup "menu" end
    ui.popup("menu", function() if ui.menu_item("Copy", "Ctrl+C") then log "copy" end ui.menu_item("Paste", "Ctrl+V", false) end)
    if ui.tile("tile", form.picked, 40, "+") then ui.pick("tile", "Pick Ingredient") end
    if ui.right_clicked() then log "right" end
    local picked = ui.picked "tile" if picked then form.picked = picked; ui.edit("Pick") end
    if not ui.picture("nobody", 32) then ui.text("no picture") end
    if ui.button "Taken" then ui.taken_ids "item" end
    if ui.available() < 100 or ui.shift() or ui.ctrl() or ui.pressed "Delete" then log "keys" end
    local use = ui.strip("strip", 300, 40, {
      { id = "one", x = 0, y = 0, w = 60, h = 30, paint = button },
      { id = "two", x = 70, y = 0, w = 60, h = 30, paint = button, selected = form.on },
      { id = "above", x = 100, y = 0, w = 60, h = 30, paint = function(g, x, y, w, h)
        g.fill(x, y, w, h, 0x80FF0000)
        g.fit("a long text that is cut", x, y + h / 2, w, "regular", g.caption, g.theme.text)
        if g.measure("Aa", "bold", 12) <= 0 or g.badge(x + 80, y + h / 2, "x2") ~= g.badge_width("x2") or g.picture("nobody", 0, 0, 1, 1) then error "measures" end
        g.picture("small:oak", x, y, 16, 16)
      end },
    })
    if use.clicked then log("strip " .. use.clicked) end
    if use.right then log("strip right " .. use.right) end
  end,
})
)lua";

inline void put(const fs::path& file, std::string_view text) {
    std::string error;
    if (!write_file(file, text, &error)) throw std::runtime_error(error);
}

inline std::string text_of(std::span<const std::byte> b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }
inline std::vector<std::byte> bytes_of(std::string_view s) {
    const auto b = std::as_bytes(std::span(s));
    return {b.begin(), b.end()};
}

// One colour, 2 x 2; under it, hidden, another one.
inline std::string texture(unsigned char red, unsigned char green, unsigned char blue) {
    namespace omt = cenda::omformat::omo::omt;
    const auto layer = [](const char* name, bool visible, unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
        std::vector<unsigned char> p;
        for (int i = 0; i < 4; ++i) p.insert(p.end(), {r, g, b, a});
        return omt::Layer{name, visible, 1, "", cenda::omformat::import::detail::encode_png(p.data(), 2, 2, 4)};
    };
    omt::Texture t;
    t.width = t.height = 2;
    t.layers = {layer("hidden", false, 1, 2, 3, 255), layer("first", true, red, green, blue, 255), layer("second", true, 9, 9, 9, 255)};
    for (std::size_t i = 0; i < t.layers.size(); ++i) t.layers[i].data_file = "layer_" + std::to_string(i) + ".png";
    return text_of(omt::write(t));
}

inline void put_thing(const fs::path& file, const std::string& manifest, const std::string& entry, const std::string& content) {
    std::string all = manifest;
    const std::string field = entry.ends_with(".omt") ? "textureFile" : "omoFile";
    all.insert(1, "\"" + field + "\": \"" + entry + "\", ");
    const auto zip = cenda::omformat::write_zip({{"manifest.json", bytes_of(all)}, {entry, bytes_of(content)}});
    put(file, text_of(zip));
}

struct Game {
    fs::path folder = fs::temp_directory_path() / ("mason-small-game-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path things = folder / "game/things";
    Contributions known;
    GameTargets targets{known.targets};

    // more: another file of forms, instead of the usual ones.
    explicit Game(const char* forms = kForms) {
        const fs::path plugin = folder / "plugin";
        put(plugin / "common.lua", kCommon);
        put(plugin / "forms.lua", forms);
        put_thing(things / "blocks/oak.thg", R"({"version": "0", "objectId": "small:oak", "objectName": "Oak", "objectType": "Block",
            "props": {"number": 2, "weight": 1.5}, "sets": ["wood_kinds", " #small:planks ", ""], "extensions": {"other:data": {"x": null}}})", "texture.omt", texture(200, 0, 0));
        put_thing(things / "items/sub/deep.thg", R"({"objectId": "small:Deep", "objectName": "Deep", "objectType": "item", "extensions": {"small:play": {"props": {"number": 1000}}}})",
                  "texture.omt", texture(0, 0, 200));
        put_thing(things / "items/stick.thg", R"({"objectId": "small:stick", "objectName": "Stick", "objectType": "item", "rendering": {"layer": "THIN"}, "strange": [null, 1.0, {"b": 1, "a": null}],
            "extensions": {"small:play": {"props": {"number": 1000}, "sets": ["wood_kinds"], "drops": {"list": [{"object": "small:oak", "chance": 0.1}], "old": 1}}}})",
                  "texture.omt", texture(0, 200, 0));
        put_thing(folder / "game/beasts/cat.bst", R"({"objectId": "small:cat", "objectName": "Cat", "widgets": {"text": "abc"}})", "model.omo", "none");
        put_thing(folder / "game/beasts/another/stick.bst", R"({"objectId": "small:stick", "objectName": "Stick insect"})", "model.omo", "none");
        put(things / "items/broken.thg", "no archive");
        put(folder / "game/data/rules.json", R"({"b": [], "a": {}})");
        known.add_core_file_types();
        const std::shared_ptr<const PluginSource> files = open_folder(plugin);
        std::string error;
        const auto json = parse_json(kManifest, &error);
        if (!json) throw std::runtime_error(error);
        register_contributions(Manifest::parse(*json), files, files, known);
        targets.set_working_folder(folder);
        targets.project_opened("small");
    }
    ~Game() {
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    const AssetContainer& things_container() const { return *known.asset_containers.find("thg"); }
    const AssetSection& section(const char* id) const { return *known.asset_sections.find(id); }
};

}  // namespace small_game
