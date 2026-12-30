// Exporting FX without a window (apps/editor fx/; OpenMason #209): a game's own container, held to files the game's Java exporter
// made, the rules of "Export FX", and the list of FX that assets can use.
//
// fixtures/editor/fx/export: documents, and beside each what Stonebreak's Java exporter (SbfxExport, over SbfxCodec) made of it. Names,
// order and contents of the entries are the same here to the byte. The archives are not: Java's ZIP writer deflates with another library.

#include "fx/fx_catalog.hpp"
#include "fx/fx_container.hpp"
#include "fx/fx_document.hpp"
#include "fx/fx_export.hpp"
#include "fx/presets.hpp"
#include "plugin/host.hpp"
#include "plugin/manifest.hpp"

#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::fx;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

const fs::path kFixtures = fs::path(MASON_EDITOR_FIXTURES);

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("mason-fx-export-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

std::string read(const fs::path& file) { return read_file(file).value_or("(no " + to_utf8(file) + ")"); }
std::span<const std::byte> bytes_of(const std::string& s) { return std::as_bytes(std::span(s)); }
std::string text_of(std::span<const std::byte> b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

template <typename What>
std::string refusal(const What& what) {
    try {
        what();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "(nothing was refused)";
}

omfx::Document preset(const char* name) { return Presets::get().document(name); }
omfx::Document renamed(omfx::Document d, const char* name) {
    d.system.name = name;
    return d;
}
// An effect alone that shows this picture.
omfx::Document showing(const char* name, const char* texture) {
    omfx::Effect e;
    e.name = name;
    e.sprite = omfx::Sprite::texture;
    e.textures = {texture};
    omfx::Document d;
    d.system = omfx::single(e, 1);
    d.effects = {e};
    return d;
}
std::string picture() { return read(kFixtures / "textures/grey-7x7.png"); }

// What Stonebreak's plugin says.
struct Stonebreak {
    TempFolder folder;
    Contributions known;
    GameTargets targets{known.targets};
    PluginHost host{known, targets, folder.path / "settings"};
    Stonebreak() {
        known.add_core_file_types();
        targets.set_working_folder(folder.path);
        host.load({kFixtures / "plugins"});
    }
    const FxContainer& container() const { return *known.fx_containers.find("stonebreak.sbfx"); }
};

// --- The container ---

void containers_are_the_games() {
    const Stonebreak game;
    CHECK(game.known.fx_containers.size() == 1);
    if (game.known.fx_containers.size() != 1) return;
    const FxContainer& c = game.container();
    CHECK(c.target == "stonebreak" && c.folder == "sbfx" && c.self_contained && c.extension == ".sbfx" && c.name == "Stonebreak FX");
    int compared = 0;
    for (const char* name : {"campfire", "glint", "extras", "namespaced"}) {
        const std::string source = read(kFixtures / "fx/export" / (std::string(name) + ".omfx")), theirs = read(kFixtures / "fx/export" / (std::string(name) + ".sbfx"));
        const omfx::Document d = omfx::read(bytes_of(source), check_effect);
        const omfx::Bytes made = write_container(c, d, "stonebreak");
        const auto mine = cenda::omformat::read_zip(made), wanted = cenda::omformat::read_zip(bytes_of(theirs));
        CHECK(mine.size() == wanted.size());
        for (std::size_t i = 0; i < std::min(mine.size(), wanted.size()); ++i) {
            const bool same = mine[i].name == wanted[i].name && mine[i].data == wanted[i].data;
            CHECK(same);
            if (!same) std::fprintf(stderr, "%s, entry %zu, %s:\n%s\nJava: %s\n%s\n", name, i, mine[i].name.c_str(), text_of(mine[i].data).c_str(), wanted[i].name.c_str(), text_of(wanted[i].data).c_str());
            ++compared;
        }
        // Both read back as what they were made from.
        for (const std::string& file : {theirs, text_of(made)}) {
            const ShippedFx back = read_container(c, bytes_of(file));
            CHECK(back.document == d && back.object_id == object_id(d.system.name, "stonebreak"));
        }
    }
    CHECK(compared == 10);
}

void containers_are_checked() {
    const Stonebreak game;
    const FxContainer& c = game.container();
    const std::string file = read(kFixtures / "fx/export/glint.sbfx");
    const auto changed = [&](const char* entry, const std::string& from, const std::string& to) {
        auto entries = cenda::omformat::read_zip(bytes_of(file));
        for (auto& e : entries) {
            if (e.name != entry) continue;
            std::string text = text_of(e.data);
            const std::size_t at = text.find(from);
            CHECK(at != std::string::npos);
            text.replace(at, from.size(), to);
            const auto b = bytes_of(text);
            e.data.assign(b.begin(), b.end());
        }
        const auto zip = cenda::omformat::write_zip(entries);
        return refusal([&] { read_container(c, zip); });
    };
    CHECK(changed("system.json", "spark", "sperk").contains("checksum mismatch"));
    CHECK(changed("manifest.json", "stonebreak.fx", "othergame.fx").contains("'format' must be \"stonebreak.fx\", not \"othergame.fx\""));
    CHECK(changed("manifest.json", "\"version\" : 1", "\"version\" : 2").contains("'version' must be 1, not 2"));
    CHECK(changed("manifest.json", "\"engineVersion\" : 2", "\"engineVersion\" : 3").contains("newer than this editor reads"));
    CHECK(changed("manifest.json", "stonebreak:spark", " ").contains("'objectId' must be a non-blank string"));
    CHECK(refusal([&] { read_container(c, bytes_of(read(kFixtures / "fx/export/glint.omfx"))); }).contains("'format' must be"));
    CHECK(refusal([&] { read_container(c, bytes_of(std::string("not an archive"))); }) != "(nothing was refused)");

    CHECK(object_id("Torch Fire-2", "game") == "game:torch_fire_2" && object_id("other:Torch", "game") == "other:Torch");
    CHECK(object_id("gl\xC3\xBCt", "game") == "game:gl_t");
    CHECK(refusal([] { object_id("a:b:c", "game"); }).contains("must be '<namespace>:<name>'"));
}

void manifests_are_checked() {
    const std::shared_ptr<const PluginSource> files = open_folder(kFixtures);
    const auto wrong = [&](const std::string& contributes) {
        Contributions known;
        known.add_core_file_types();
        return refusal([&] {
            const auto json = parse_json(R"({"id": "p", "version": "1", "api": "1.3", "contributes": )" + contributes + "}");
            register_contributions(Manifest::parse(*json), files, files, known);
        });
    };
    const auto container = [&](const std::string& more) { return wrong(R"({"fxContainers": [{"id": "p.fx", "title": "P", "extension": ".pfx")" + more + "}]}"); };
    CHECK(container(R"(, "manifest": {"a": "$id", "n": 1.5, "on": true, "$b": "x"})") == "(nothing was refused)");
    CHECK(container("").contains("manifest must be an object with fields"));
    CHECK(container(R"(, "manifest": {"a": "$name"})").contains("manifest/a: nothing is called $name"));
    CHECK(container(R"(, "manifest": {"a": [1]})").contains("manifest/a must be a text"));
    CHECK(container(R"(, "manifest": {"extensions": "x"})").contains("comes from the FX itself"));
    CHECK(container(R"(, "manifest": {"a": 1}, "colour": 1)").contains("unknown field colour"));
    const auto section = [&](const char* pointer) {
        return wrong(std::string(R"({"assetSections": [{"id": "p.s", "title": "S", "fileType": "omfx", "schema": {"type": "object"}, "pointer": ")") + pointer + "\"}]}");
    };
    CHECK(section("/extensions/p:fx") == "(nothing was refused)");
    CHECK(section("/system").contains("must be /extensions/<key>") && section("/extensions/p:fx/more").contains("must be /extensions/<key>"));
}

// --- Exporting ---

// A small game with a container of its own.
struct TestGame {
    TempFolder folder;
    fs::path game = folder.path / "game";
    Contributions known;
    GameTargets targets{known.targets};

    TestGame() {
        fs::create_directories(game);
        known.add_core_file_types();
        for (const char* id : {"testgame", "othergame"}) {
            GameTarget t;
            t.id = t.name = t.name_space = id;
            if (t.id == "testgame") t.folders["tfx"] = "assets/fx";
            t.resources.search = {"game"};
            known.targets.add("test", std::move(t));
        }
        FxContainer c;
        c.id = "testgame.tfx";
        c.title = "Test FX (.tfx)";
        c.name = "Test FX";
        c.extension = ".tfx";
        c.target = "testgame";
        c.folder = "tfx";
        c.self_contained = true;
        c.manifest = {{"format", "test.fx"}, {"id", "$objectId"}};
        known.fx_containers.add("test", std::move(c));
        targets.set_working_folder(folder.path);
        targets.project_opened("testgame");
    }
    fs::path file(const char* name) const { return normalized(game / "assets/fx" / name); }
    ShippedFx shipped(const char* name) const { return read_container(*known.fx_containers.find("testgame.tfx"), bytes_of(read(file(name)))); }
};

void plans() {
    TestGame t;
    const FxExporter exporter(t.known, t.targets);
    const auto formats = exporter.formats();
    CHECK(formats.size() == 2 && formats[0].id == "openmason.omfx" && formats[0].title == "Open Mason FX (.omfx v2)" && formats[1].title == "Test FX (.tfx)");
    CHECK(!formats[0].deploys() && formats[1].deploys());

    omfx::Document puff = showing("puff", "dot");
    const auto refused = exporter.plan(formats[1], puff);
    CHECK(!refused.ok() && refused.bytes.empty() && refused.problems.size() == 1);
    CHECK(refused.problems[0] == "sprite 'dot' is not embedded: an .tfx is self-contained, embed the image (FX Sprites panel or fx_sprite) before exporting");
    CHECK(refusal([&] { exporter.deploy(refused, true); }).starts_with("not exported: sprite 'dot'"));
    CHECK(exporter.plan(formats[0], puff).ok());  // the engine's own keeps the name
    const std::string png = picture();
    const auto b = bytes_of(png);
    puff.sprites = {{"dot", {b.begin(), b.end()}}};
    const auto plan = exporter.plan(formats[1], puff);
    CHECK(plan.ok() && plan.file_name == "puff.tfx" && !plan.bytes.empty());
    CHECK(exporter.plan(formats[1], renamed(preset("smoke"), "a:b:c")).problems.front().contains("must be '<namespace>:<name>'"));

    // What does not work is no plan at all.
    puff.sprites[0].bytes.resize(40);
    CHECK(refusal([&] { exporter.plan(formats[1], puff); }).starts_with("puff: sprite 'dot' cannot be decoded: "));
    omfx::Document broken = preset("smoke");
    broken.effects[0].graph = omfx::Graph{};
    broken.effects[0].graph->stages = {{omfx::Stage::particle_update, {{"m", std::nullopt, {{"r", omfx::Op::read, {}, {}, "nobody"}}}}}};
    CHECK(refusal([&] { exporter.plan(formats[0], broken); }).starts_with("smoke does not compile: "));

    CHECK(export_file_name(formats[0], "Rune Glow/2") == "Rune_Glow_2.omfx" && export_file_name(formats[0], "..") == "particles.omfx");
    CHECK(export_file_name(formats[1], ".x\xC3\xBCy") == "x_y.tfx" && export_file_name(formats[1], "a.TFX") == "a.TFX");
    CHECK(refusal([&] { export_file_name(formats[1], "a.b"); }) == "wrong_extension: a.b must end in .tfx for a tfx write");
}

void deploying_needs_the_game() {
    TestGame t;
    const FxExporter exporter(t.known, t.targets);
    const auto formats = exporter.formats();
    CHECK(exporter.deployment(formats[1]).possible && exporter.deployment(formats[1]).folder == t.file("x").parent_path());
    CHECK(exporter.deployment(formats[0]).reason == "Open Mason FX (.omfx v2) is an export format (saves to the project folder), not a game deploy");
    t.known.targets.find("testgame")->writable = false;
    CHECK(exporter.deployment(formats[1]).reason == "the game target's resource folder is not available or not writable");
    t.targets.project_opened("othergame");
    CHECK(exporter.deployment(formats[1]).reason == "Test FX (.tfx) belongs to game target 'testgame' (the project targets 'othergame')");
    t.targets.project_opened("");
    CHECK(exporter.deployment(formats[1]).reason == "Test FX (.tfx) belongs to game target 'testgame' (the project has no game target)");
}

void deploying_replaces_nothing_unasked() {
    TestGame t;
    const FxExporter exporter(t.known, t.targets);
    const auto plan = exporter.plan(exporter.formats()[1], preset("sparks"));
    const auto first = exporter.deploy(plan, false);
    CHECK(first.written && !first.conflict && first.file == t.file("sparks.tfx") && t.shipped("sparks.tfx").object_id == "testgame:sparks");
    const auto again = exporter.deploy(plan, false);
    CHECK(!again.written && !again.conflict);
    CHECK(write_file(t.file("sparks.tfx"), "the game's own edit"));
    const auto conflict = exporter.deploy(plan, false);
    CHECK(conflict.conflict && !conflict.written && read(t.file("sparks.tfx")) == "the game's own edit");
    CHECK(exporter.deploy(plan, true).written && read(t.file("sparks.tfx")) == plan.bytes);
}

// The state of the window, from opening it to every way it ends.
void the_window() {
    TestGame t;
    t.known.asset_sections.add("test", {"testgame.fx.data", "Game Data", "omfx", 100, {"/extensions/testgame:fx"},
                                        Schema::parse(*parse_json(R"({"type": "object", "properties": {"heat": {"type": "number", "default": 1, "maximum": 5}}})"))});
    FxExport e(t.known, t.targets);
    e.open(preset("sparks"), {"a note"});
    CHECK(e.is_open() && e.id() == "sparks" && e.notes().size() == 1 && e.formats().size() == 2);
    CHECK(e.format()->id == "testgame.tfx" && e.file_name() == "sparks.tfx");  // the one that can be deployed
    CHECK(e.sections().size() == 1 && e.sections()[0].title == "Game Data" && e.sections()[0].value["heat"].as_number(0) == 1);

    // What nobody touched is not written; what was is, and checked before.
    e.deploy();
    CHECK(!e.failed() && e.message() == "Deployed sparks to " + to_utf8(t.file("sparks.tfx")) && t.shipped("sparks.tfx").document.extensions.empty());
    e.deploy();
    CHECK(!e.failed() && e.message() == "Already deployed: " + to_utf8(t.file("sparks.tfx")) + " is up to date");
    e.sections()[0].value.set("heat", 9);
    e.sections()[0].there = true;
    e.deploy();
    CHECK(e.failed() && e.message().starts_with("Game Data: /heat"));
    e.sections()[0].value.set("heat", 3);

    e.deploy();
    CHECK(e.has_conflict() && e.conflict_file() == t.file("sparks.tfx") && e.message().empty());
    e.resolve_conflict(false);
    CHECK(!e.has_conflict() && !e.failed() && e.message() == "Not deployed: kept the game's sparks.tfx" && t.shipped("sparks.tfx").document.extensions.empty());
    e.deploy();
    e.resolve_conflict(true);
    const auto data = [&](const omfx::Document& d) { return d.extensions.size() == 1 && d.extensions[0].first == "testgame:fx" && (*parse_json(d.extensions[0].second))["heat"].as_number(0) == 3; };
    CHECK(!e.failed() && data(t.shipped("sparks.tfx").document));

    e.select(0);
    CHECK(e.message().empty() && e.file_name() == "sparks.omfx" && !e.deployment().possible);
    const fs::path picked = t.folder.path / "picked/sparks.omfx";
    e.export_to(picked);
    CHECK(!e.failed() && e.message() == "Exported sparks to " + to_utf8(picked) && data(*FxDocument(picked).content()));

    // Data that is there is shown, and keeps its text while nobody changes it.
    omfx::Document with = preset("sparks");
    with.extensions = {{"testgame:fx", R"({"heat":2.50,  "other":[1]})"}};
    e.open(with, {});
    CHECK(e.sections()[0].there && e.sections()[0].value["heat"].as_number(0) == 2.5 && e.document() == with);

    e.open(showing("puff", "gone"), {});
    e.deploy();
    CHECK(e.failed() && e.message().starts_with("Test FX (.tfx) cannot carry this system: sprite 'gone'"));
    e.close();
    CHECK(!e.is_open());
    e.export_to(picked);  // the dialog answered too late
    CHECK(e.failed() && e.message() == "Nothing to export");
}

void picture_files_come_along() {
    const TempFolder folder;
    CHECK(write_file(folder.path / "dot.png", picture()) && write_file(folder.path / "torn.png", "no picture"));
    omfx::Document d = showing("smoke", "dot.png");
    d.effects[0].textures = {"dot.png", "gone.png", "torn.png"};
    const ExportSource source = export_source(d, folder.path);
    CHECK(source.missing == std::vector<std::string>({"gone.png", "torn.png"}));
    CHECK(source.document.sprites.size() == 1 && source.document.sprites[0].name == "dot.png" && external_textures(source.document) == source.missing);
    CHECK(export_source(d, {}).missing.size() == 3);  // a document without a file has no folder
}

// --- The FX assets can use ---

void the_catalog() {
    const TestGame t;
    const auto scan = [&](const fs::path& project) { return FxCatalog::scan(project, t.known, t.targets); };
    using Source = FxCatalog::Source;
    const FxCatalog none = scan({});
    const FxCatalog::Entry* const campfire = none.find("campfire");
    CHECK(campfire && campfire->source == Source::preset && campfire->origin == "engine preset" && campfire->params.size() == preset("campfire").system.parameters.size());
    CHECK(none.find("smoke") && !none.find("no-such-fx") && !none.find(" ") && !FxCatalog().find("campfire"));
    CHECK(none.find("mygame:campfire") == campfire && !none.find("mygame:"));

    const fs::path project = t.folder.path / "project";
    const auto put = [](const fs::path& file, const omfx::Document& d) { CHECK(write_file(file, text_of(omfx::write(d)))); };
    omfx::Document sparkle = renamed(preset("magic"), "sparkle");
    sparkle.system.parameters = {{"intensity", omfx::ParameterType::scalar, {0.5f}}, {"tint", omfx::ParameterType::color, {1, 0.5f, 0.25f, 1}}, {"wind", omfx::ParameterType::vector, {1, 0, 0}}};
    put(project / "Particles/sparkle.omfx", sparkle);
    omfx::Effect chimney = *Presets::get().effect("smoke");
    chimney.name = "chimney";
    CHECK(write_file(project / "Particles/legacy.omfx", omfx::write_effects({chimney})));
    CHECK(write_file(project / "Particles/broken.omfx", "not an fx file") && write_file(project / "Particles/notes.txt", "x"));
    put(project / ".cache/ghost.omfx", renamed(preset("fire"), "ghost"));
    put(project / "1/2/3/4/5/6/7/deep.omfx", renamed(preset("fire"), "deep"));
    put(project / "1/2/3/4/5/6/7/8/deeper.omfx", renamed(preset("fire"), "deeper"));
    put(project / "torch.omfx", renamed(preset("fire"), "testgame:torch"));

    // What the game has.
    const FxContainer& c = *t.known.fx_containers.find("testgame.tfx");
    const auto ship = [&](const char* name, const omfx::Document& d) { CHECK(write_file(t.file(name), text_of(write_container(c, d, "testgame")))); };
    omfx::Document fire = renamed(preset("fire"), "torch_fire");
    fire.system.parameters = {{"pulse", omfx::ParameterType::scalar, {0.5f}}};
    ship("torch_fire.tfx", fire);
    ship("torch.tfx", renamed(preset("fire"), "torch"));
    ship("sub/below.tfx", renamed(preset("fire"), "below"));
    CHECK(write_file(t.file("broken.tfx"), "no archive") && write_file(t.file("notes.txt"), "x"));

    const FxCatalog all = scan(project);
    const FxCatalog::Entry* const e = all.find("sparkle");
    CHECK(e && e->source == Source::project && e->origin == "Particles/sparkle.omfx");
    CHECK(e && e->param("intensity")->components == 1 && e->param("tint")->components == 4 && e->param("wind")->components == 3 && !e->param("heat"));
    CHECK(e && e->param("tint")->usual[1] == 0.5f && FxCatalog::kind_name(4) == "colour" && FxCatalog::kind_name(3) == "vector" && FxCatalog::kind_name(1) == "scalar");
    CHECK(all.find("chimney") && !all.find("ghost") && all.find("deep") && !all.find("deeper"));
    CHECK(all.problems().size() == 1 && all.problems()[0].starts_with("Particles/broken.omfx: "));
    const FxCatalog::Entry* const shipped = all.find("testgame:torch_fire");
    CHECK(shipped && shipped->source == Source::plugin && shipped->origin == "testgame: assets/fx/torch_fire.tfx" && shipped->param("pulse"));
    CHECK(all.find("testgame:torch")->source == Source::project && !all.find("testgame:below"));

    GameTargets others(const_cast<Registry<GameTarget>&>(t.known.targets));  // another game is the active one
    others.set_working_folder(t.folder.path);
    others.project_opened("othergame");
    CHECK(!FxCatalog::scan(project, t.known, others).find("testgame:torch_fire"));

    const FxCatalog made = FxCatalog::of({{"campfire", Source::plugin, "x", {}}, {"campfire", Source::project, "y", {}}});
    CHECK(made.find("campfire")->origin == "x" && made.entries().size() == none.entries().size());
}

}  // namespace

int main() {
    containers_are_the_games();
    containers_are_checked();
    manifests_are_checked();
    plans();
    deploying_needs_the_game();
    deploying_replaces_nothing_unasked();
    the_window();
    picture_files_come_along();
    the_catalog();
    if (failures == 0) std::puts("FX exports: all passed");
    return failures == 0 ? 0 : 1;
}
