// A game's asset containers as files (apps/editor src/asset; OpenMason #211): read, written, exported, and the meshes of sprites. Against what the
// game's Java editors wrote (fixtures/editor/assets); editor_asset_replay_test.cpp does whole edits.

#include "asset/fx_checks.hpp"
#include "asset/asset_export.hpp"
#include "asset/manifest_values.hpp"
#include "asset/sprite_meshes.hpp"
#include "editor_asset_game.hpp"

#include "omformat/omo.hpp"
#include "paint/texture_document.hpp"

#include <limits>
#include <set>

using namespace mason::editor;
using namespace mason::editor::asset;
using namespace mason::editor::asset::test;
using cenda::omformat::ZipEntry;

namespace {

// Every checksum a manifest has is that of the entry named beside it, and nothing is named that is not there. A state that is the
// file's own has its entry at the top.
void check_sums(const std::string& what, const Value& v, const std::string& zip, const std::string& usual) {
    if (const Array* list = v.array()) {
        for (const Value& e : *list) check_sums(what, e, zip, usual);
    }
    if (!v.object()) return;
    const auto check = [&](const char* file, const char* sum) {
        const Value &named = v[file], &wanted = v[sum];
        if (!named.string() || !wanted.string()) return;
        const std::string name = v["name"].string() && *v["name"].string() == usual ? named.string()->substr(named.string()->rfind('/') + 1) : *named.string();
        CHECK_SAME(what + " " + name, sha256(entry_in(zip, name)), *wanted.string());
    };
    check("file", "checksum");
    check("meshFile", "meshChecksum");
    for (const auto& [key, e] : *v.object()) check_sums(what, e, zip, usual);
}

void every_file_of_the_game(const Game& game) {
    const Value recorded = parse_json(content_of(kRecorded / "resaved.json")).value();
    int n = 0;
    for (const auto& [name, entries] : *recorded["files"].object()) {
        const AssetContainer& c = game.container_of(name);
        AssetState s = game.read(name);
        CHECK(s.id.contains(':') && !s.name.empty() && !s.content.bytes->empty());
        s.description = recorded["description"].as_string();
        const std::string zip = write_container(c, s);
        const Value manifest = parse_json(entry_in(zip, c.manifest)).value();
        check_sums(name, manifest, zip, manifest["defaultState"].as_string());

        // The same entries in the same order; the manifests of those that have no data of the game's own to the byte as well.
        const auto written = cenda::omformat::read_zip(bytes_of(zip));
        const Array& wanted = *entries.array();
        CHECK(written.size() == wanted.size());
        for (std::size_t i = 0; i < std::min(written.size(), wanted.size()); ++i) {
            CHECK_SAME(name + " entry " + std::to_string(i), written[i].name, (*wanted[i].array())[0].as_string());
            if (i > 0 || c.gather_into.empty()) CHECK_SAME(name + " " + written[i].name, sha256(text_of(written[i].data)), (*wanted[i].array())[1].as_string());
        }

        // Read again it is what it was; and written again the same file.
        const AssetState again = read_container(c, bytes_of(zip), name);
        CHECK(again.description == s.description && again.states.size() == s.states.size() && again.sounds.size() == s.sounds.size() && again.fx == s.fx);
        CHECK(again.default_state == s.default_state && again.others.empty());
        CHECK_SAME(name + " again", entry_in(write_container(c, again), c.manifest), entry_in(zip, c.manifest));
        ++n;
    }
    CHECK(n > 100);
    for (const char* texture : {"ui/recipeScreen/Elm_UI.sbt", "ui/shared/stonebreak/ui/hud/heart_half.sbt"}) {
        const std::string file = content_of(game_file(texture));
        const AssetState s = game.read(texture);
        std::string wanted = entry_in(file, "manifest.json");
        std::erase(wanted, '\r');  // Java wrote it, on Windows
        CHECK_SAME(texture, entry_in(write_container(game.container("sbt"), s), "manifest.json"), wanted);
    }
}

std::string zip_of(const std::vector<std::pair<std::string, std::string>>& entries) {
    std::vector<ZipEntry> all;
    for (const auto& [name, content] : entries) {
        const auto bytes = bytes_of(content);
        all.push_back({name, {bytes.begin(), bytes.end()}, false});
    }
    return text_of(cenda::omformat::write_zip(all));
}

const char* const kHead = R"("version": "1.9", "objectId": "x:a", "objectName": "A", "objectType": "Item", "objectPack": "p", "checksum": "", "author": "me",)";

std::string object_file(const std::string& more, std::vector<std::pair<std::string, std::string>> entries = {{"texture.omt", "picture"}}) {
    entries.insert(entries.begin(), {"manifest.json", std::string("{") + kHead + more + "}"});
    return zip_of(entries);
}

void what_nobody_knows_stays(const Game& game) {
    const AssetContainer& c = game.container("sbo");
    const std::string file = object_file(R"("textureFile": "texture.omt", "createdAt": "2026-01-01T00:00:00Z",
        "mine": {"a":1e3,  "b":[1.50]}, "nothing": null, "drops": {"byTool": []}, "recipes": null, "gameProperties": {"numericId": 7},
        "extensions": {"other:thing": {"z": 12345678901234567890}})",
                                         {{"notes/read me.txt", "hello"}, {"texture.omt", "picture"}, {"model.omo", "left over"}});
    AssetState s = read_container(c, bytes_of(file), "a.sbo");
    CHECK(s.type == "item" && !s.model && s.others.size() == 1 && s.content.label == kOriginal);
    CHECK(s.manifest.find("drops") == nullptr && s.manifest.at_pointer("/extensions/stonebreak:gameplay/gameProperties/numericId") == Value(7));
    s.name = "  B ";
    std::string zip = write_container(c, s);
    CHECK((names_in(zip) == std::vector<std::string>{"manifest.json", "texture.omt", "notes/read me.txt"}));
    CHECK_SAME("foreign fields", entry_in(zip, "manifest.json"), R"({
  "version" : "1.13",
  "objectId" : "x:a",
  "objectName" : "B",
  "objectType" : "item",
  "objectPack" : "p",
  "checksum" : ")" + sha256("picture") + R"(",
  "checksumAlgorithm" : "SHA-256",
  "author" : "me",
  "description" : null,
  "createdAt" : "2026-01-01T00:00:00Z",
  "omoFile" : null,
  "textureFile" : "texture.omt",
  "rendering" : {
    "renderLayer" : "OPAQUE",
    "transparent" : false
  },
  "states" : null,
  "defaultState" : null,
  "sounds" : null,
  "mine" : {"a":1e3,  "b":[1.50]},
  "extensions" : {
    "other:thing" : {"z": 12345678901234567890},
    "stonebreak:gameplay" : {
      "gameProperties" : {
        "numericId" : 7
      },
      "drops" : {
        "byTool" : [ ]
      }
    }
  }
})");
    // What somebody changes is laid out anew; an object without a field is none.
    s.manifest.find("mine")->set("a", 0.1);
    s.manifest.find("extensions")->set("stonebreak:gameplay", Object{});
    zip = write_container(c, s);
    CHECK(entry_in(zip, "manifest.json").contains("\"mine\" : {\n    \"a\" : 0.1,\n    \"b\" : [ 1.5 ]\n  }") && !entry_in(zip, "manifest.json").contains("gameplay"));
    // Where there is the object already, what lies at the top does not count.
    const std::string both = object_file(R"("textureFile": "texture.omt", "tool": {"tier": 3}, "extensions": {"stonebreak:gameplay": {"weapon": {}}})");
    s = read_container(c, bytes_of(both), "b.sbo");
    CHECK(!s.manifest.find("tool") && !s.manifest.at_pointer("/extensions/stonebreak:gameplay").find("tool"));
}

// Fields within the lists, and elements that cannot be read, stay through an edit somewhere else.
void what_nobody_knows_in_lists_stays(const Game& game) {
    const AssetContainer& c = game.container("sbo");
    const std::string file = object_file(R"("textureFile": "texture.omt", "defaultState": "a",
        "states": [{"name": "a", "file": "states/a/texture.omt", "model": false, "checksum": "", "since": 4}],
        "sounds": [{"event": "step", "resource": "/a.wav", "bus": "feet"}, {"event": " ", "resource": "/b.wav", "bus": 1}],
        "fx": [{"event": "break", "fx": "dust", "when": "wet"}, {"event": "hit", "fx": "x", "offset": [1]}])");
    AssetState s = read_container(c, bytes_of(file), "a.sbo");
    CHECK(s.sounds.size() == 1 && s.odd_sounds.size() == 1 && s.fx.size() == 1 && s.odd_fx.size() == 1);
    s.author = "somebody";
    const Value out = *parse_json(entry_in(write_container(c, s), "manifest.json"));
    CHECK(out.at_pointer("/states/0/since") == Value(4) && out.at_pointer("/sounds/0/bus") == Value("feet") && out.at_pointer("/fx/0/when") == Value("wet"));
    CHECK(out.at_pointer("/sounds/1/bus") == Value(1) && out.at_pointer("/fx/1/offset/0") == Value(1));
    s.sounds.clear();
    s.fx.clear();
    const Value rest = *parse_json(entry_in(write_container(c, s), "manifest.json"));
    CHECK(rest["sounds"].array()->size() == 1 && rest["fx"].array()->size() == 1);

    // Numbers no JSON can hold are refused.
    s.fx = {FxBinding{"break", "dust", {0, std::numeric_limits<float>::infinity(), 0}, false, {}}};
    s.sounds = {Sound{"step", "/a.wav", false, {}, "wav", std::numeric_limits<float>::infinity()}};
    CHECK(fx_problem(s, 0, nullptr).contains("finite") && sound_problem(s, 0).contains("finite"));
}

void what_cannot_be_read(const Game& game) {
    const auto reads = [&](const char* type, const std::string& file) {
        return refusal([&] { read_container(game.container(type), bytes_of(file), "x." + std::string(type)); });
    };
    CHECK(reads("sbo", zip_of({{"a", "b"}})) == "Missing manifest.json in SBO file: x.sbo");
    CHECK(reads("sbe", zip_of({{"manifest.json", "{"}})).starts_with("Malformed manifest.json"));
    CHECK(reads("sbe", zip_of({{"manifest.json", "{}"}})) == "Manifest is missing a required field: objectId cannot be null");
    CHECK(reads("sbo", object_file("\"omoFile\": \" \"")) == "SBO must embed exactly one of omoFile or textureFile (got omo= , texture=null)");
    CHECK(reads("sbo", object_file("\"omoFile\": \"model.omo\"")) == "Missing default asset entry in SBO: x.sbo");
    CHECK(reads("sbo", object_file("\"textureFile\": \"texture.omt\", \"meshFile\": \"mesh.omo\"")) == "Manifest declares meshFile but mesh.omo is missing: x.sbo");
    const auto states = [&](const char* list, const char* usual) {
        return reads("sbo", object_file(std::string("\"textureFile\": \"texture.omt\", \"defaultState\": ") + usual + ", \"states\": " + list));
    };
    CHECK(states(R"([{"file": "x"}])", "\"a\"") == "State entry missing 'name'");
    CHECK(states(R"([{"name": "a", "file": "x"}])", "null") == "defaultStateName required when states present");
    CHECK(states(R"([{"name": "a", "file": "x"}])", "\"b\"") == "defaultStateName 'b' is not in states[]");
    CHECK(states(R"([{"name": "a", "file": "x"}, {"name": "a", "file": "x"}])", "\"a\"") == "duplicate state name: a");
    CHECK(states(R"([{"name": "a", "file": "x"}, {"name": "b", "file": "states/b/texture.omt"}])", "\"a\"") == "State 'b' missing entry states/b/texture.omt");
    CHECK(states(R"([{"name": "a", "file": "x", "model": true}])", "\"a\"") == "state 'a' kind (model=true) does not match SBO payload kind (model=false)");
    CHECK(reads("sbo", object_file(R"("textureFile": "texture.omt", "sounds": [{"event": "hit", "file": "sounds/hit_0.wav", "checksum": ""}])")) ==
          "Sound 'hit' missing entry sounds/hit_0.wav in SBO: x.sbo");
}

void sounds_and_fx(const Game& game) {
    const std::string file = object_file(R"("textureFile": "texture.omt", "sounds": [
        {"event": "step", "resource": "/a.wav", "pitchMin": 1.5}, {"event": " ", "resource": "/a.wav"}, {"event": "x"}, {"event": "x", "resource": "/a", "file": "b", "checksum": ""},
        {"event": "x", "file": "b"}, {"event": "x", "resource": "/a", "volume": 0}, {"event": "break", "file": "sounds/old.ogg", "checksum": "", "volume": 0.3, "variation": false}],
        "fx": [{"event": "hit", "fx": "a:b", "offset": [0, 0.1, 1], "params": {"count": 3, "wind": [1, 2, 3]}, "tintFromTexture": true}, {"event": "hit"}, 5,
        {"event": "hit", "fx": "a", "offset": [1, 2]}, {"event": "hit", "fx": "a", "params": {"x": [1, 2]}}, {"event": "hit", "fx": "a", "params": {"x": "1"}}])",
                                         {{"texture.omt", "picture"}, {"sounds/old.ogg", "la"}});
    const AssetContainer& c = game.container("sbo");
    AssetState s = read_container(c, bytes_of(file), "a.sbo");
    CHECK(s.sounds.size() == 2 && s.sounds[0].pitch_max == 1.5f && !s.sounds[0].embedded && s.sounds[1].embedded && s.sounds[1].extension == "ogg" && !s.sounds[1].variation);
    CHECK(s.fx.size() == 1 && s.fx[0].tint && s.fx[0].params.size() == 2 && s.fx[0].params[1].components == 3 && s.fx[0].offset[1] == 0.1f);
    s.sounds.push_back(s.sounds[1]);
    s.sounds.back().extension = " ";
    const std::string zip = write_container(c, s), manifest = entry_in(zip, "manifest.json");
    CHECK((names_in(zip) == std::vector<std::string>{"manifest.json", "texture.omt", "sounds/break_0.ogg", "sounds/break_1.wav"}));
    CHECK(manifest.contains("\"offset\" : [ 0.0, 0.1, 1.0 ],\n    \"params\" : {\n      \"count\" : 3.0,\n      \"wind\" : [ 1.0, 2.0, 3.0 ]\n    },\n    \"tintFromTexture\" : true"));
    CHECK(manifest.contains("\"volume\" : 0.3,\n    \"pitchMin\" : 0.9,\n    \"pitchMax\" : 1.1,\n    \"variation\" : false"));
}

void small_things() {
    CHECK(human_bytes(1023) == "1023 B" && human_bytes(1024) == "1.0 KB" && human_bytes(1280) == "1.3 KB" && human_bytes(1024 * 1024 * 5 / 2) == "2.5 MB");
    CHECK(shown(1) == "1.0" && shown(0.0001f) == "1.0E-4" && as_written(0.1f) == 0.1 && as_written(-2.5f) == -2.5);
    CHECK(trimmed("\t a b \n") == "a b" && trimmed(" ").empty());
    CHECK(missing_parts({"a", "b", " ", "c", "b"}, {"a"}) == "b, c" && missing_parts({}, {"a"}).empty());
    CHECK(clip_info("no clip").fps == 30 && clip_info("no clip").loop && part_ids("no model").empty());
    Value manifest = Object{{"a", 1}};
    std::string last;
    holder_of(manifest, "/extensions/x:y/z", &last).set(last, true);
    CHECK(last == "z" && manifest.at_pointer("/extensions/x:y/z") == Value(true) && &holder_of(manifest, "/a", &last) == &manifest);
    CHECK(text_of(Value(1.5)) == "1.5" && flag_of(Value("true")) && !flag_of(Value("yes")) && number_of(Value(" 2 ")) == 2);
}

// ---- Meshes

void meshes(const Game& game) {
    const AssetContainer& c = game.container("sbo");
    for (const char* name : {"sprites/SB_Snowball.sbo", "sprites/SB_Coal_Chunk.sbo", "files/sbo/items/SB_Fishing_Rod.sbo", "files/sbo/items/SB_Torch.sbo",
                             "files/sbo/items/SB_Stone_Hoe.sbo"}) {
        const std::string zip = content_of(kRecorded / name);
        AssetState s = read_container(c, bytes_of(zip), name);
        const AssetState shipped = s;
        CHECK(make_meshes(c, s, false) == 0 && s.mesh == shipped.mesh && s.states == shipped.states);  // they are right already

        // Without them the same come back: they are those the Java tool made, but for how the picture is packed.
        s.mesh = nullptr;
        for (State& state : s.states) state.mesh = nullptr;
        CHECK(make_meshes(c, s, false) == static_cast<int>(std::max<std::size_t>(s.states.size(), 1)));
        const std::string again = write_container(c, s);
        for (const std::string& entry : names_in(zip)) {
            if (entry.ends_with("mesh.omo")) CHECK(same_mesh(entry_in(again, entry), entry_in(zip, entry)) && entry_in(again, entry) != entry_in(zip, entry));
        }
        CHECK(names_in(again) == names_in(zip) && make_meshes(c, s, true) == 0);
    }
    // Another picture gets another mesh, one with nothing in it none; a damaged one is replaced.
    AssetState rod = game.read("files/sbo/items/SB_Fishing_Rod.sbo");
    const Blob before = rod.states[1].mesh;
    rod.states[1].content = game.read("files/sbo/items/SB_Torch.sbo").content;
    CHECK(make_meshes(c, rod, false) == 1 && !same_mesh(*before, *rod.states[1].mesh) && make_meshes(c, rod, false) == 0);
    rod.states[1].mesh = blob("broken");
    CHECK(make_meshes(c, rod, false) == 1 && part_ids(*rod.states[1].mesh).empty());
    namespace om = cenda::omformat::omo;
    om::omt::Texture empty;
    const std::string png = paint::write_png(paint::Pixels(16, 16));
    empty.layers.push_back({"a", true, 1, "layer_0.png", {bytes_of(png).begin(), bytes_of(png).end()}});
    rod.states[1].content.bytes = blob(text_of(om::omt::write(empty)));
    CHECK(make_meshes(c, rod, false) == 1 && !rod.states[1].mesh && !names_in(write_container(c, rod)).empty());
    AssetState model = game.read("sbo/blocks/SB_Clay.sbo");
    CHECK(make_meshes(c, model, true) == 0 && !model.mesh);
}

}  // namespace

int main() {
    try {
        const Game game;
        every_file_of_the_game(game);
        what_nobody_knows_stays(game);
    what_nobody_knows_in_lists_stays(game);
        what_cannot_be_read(game);
        sounds_and_fx(game);
        small_things();
        meshes(game);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "stopped: %s\n", e.what());
        ++failures;
    }
    if (failures == 0) std::puts("asset files: ok");
    return failures == 0 ? 0 : 1;
}
