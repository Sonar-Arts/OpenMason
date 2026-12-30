// The tools a game's plugin brings (agent/asset_tools.hpp): Stonebreak's, call by call as the Java editor answered, and those of a small game that has nothing but
// its descriptions and a script. What a manifest may say of them is in editor_test.cpp.
#include "agent/asset_tools.hpp"
#include "agent/guide.hpp"
#include "agent/texture_desk.hpp"
#include "asset/container.hpp"
#include "asset/sprite_meshes.hpp"
#include "editor_agent_test.hpp"
#include "editor_asset_small_game.hpp"

#include <thread>

namespace {

using namespace agent_test;
using asset::AssetDocument;

const fs::path kFixtures = MASON_EDITOR_FIXTURES, kResources = MASON_GAME_FIXTURES;

// The windows for a game's containers, without them.
class HeadlessAssets final : public AssetDesk {
public:
    HeadlessAssets(const Contributions& known, const GameTargets& targets, fs::path project)
        : known_(known), targets_(targets), objects_(known, targets), forms_(known, objects_), project_(std::move(project)) {}

    const Contributions& known() override { return known_; }
    const GameTargets& targets() override { return targets_; }
    asset::ObjectIndex& objects() override { return objects_; }
    asset::Forms* forms() override { return &forms_; }
    fs::path project() override { return project_; }
    std::shared_ptr<AssetDocument> document(std::string_view type) override {
        const auto at = open_.find(std::string(type));
        return at == open_.end() ? nullptr : at->second;
    }
    bool open(const fs::path& file, std::string* error) override {
        const FileType* const type = known_.type_of(file);
        try {
            open_[type->id] = std::make_shared<AssetDocument>(*known_.asset_containers.find(type->id), file, forms_, objects_);
            return true;
        } catch (const std::exception& e) {
            *error = e.what();
            return false;
        }
    }
    void show(std::string_view type) override { shown = type; }
    void saved(const AssetDocument&) override { objects_.refresh(); }
    void files_changed() override { objects_.refresh(); }

    std::string shown;

private:
    const Contributions& known_;
    const GameTargets& targets_;
    asset::ObjectIndex objects_;
    asset::Forms forms_;
    fs::path project_;
    std::map<std::string, std::shared_ptr<AssetDocument>> open_;
};

// The Texture Editor, as far as an export needs it.
class HeadlessTextures final : public TextureDesk {
public:
    DocumentSet open_ones;
    DocumentSet& documents() override { return open_ones; }
    bool shown() override { return true; }
    bool busy() override { return false; }
    void settle() override {}
    void create(int width, int height) override { open_ones.add(std::make_shared<paint::TextureDocument>("New", width, height)); }
    bool open(const fs::path& omt, std::string*) override { return open_ones.add(std::make_shared<paint::TextureDocument>(omt)), true; }
    void open_face(const std::shared_ptr<MeshDocument>&, int) override {}
    void show() override {}
    void close(const Texture& texture) override { open_ones.close(texture.get()); }
    void saved(const Texture&) override { ++saves; }
    void flush() override {}
    void resize_face(const Texture&, int, int) override {}
    paint::Painter& painter() override { throw std::logic_error("nobody paints"); }
    void take_color(paint::Color) override {}
    const paint::Palettes& palettes() override { throw std::logic_error("nobody paints"); }
    void set_palettes(paint::Palettes) override {}

    int saves = 0;
};

// An editor's worth of them: a home, a game, and somebody who says yes or no.
struct Desk {
    fs::path home = fresh();
    Contributions known;
    GameTargets targets{known.targets};
    MainThread main;
    ApprovalGate approvals;
    FileWriter files{main, WriteSandbox(places()), [] { return WritePolicy::never_ask; }, nullptr, &approvals};
    HeadlessModels models;
    HeadlessTextures textures;
    std::optional<HeadlessAssets> assets;
    ToolBox box;

    explicit Desk(const fs::path& plugin, const std::string& manifest = {}) {
        const std::shared_ptr<const PluginSource> source = open_folder(plugin);
        std::string error;
        const auto json = parse_json(manifest.empty() ? source->read("plugin.json").value() : manifest, &error);
        if (!json) throw std::runtime_error(error);
        known.add_core_file_types();
        register_contributions(Manifest::parse(*json), source, source, known);
        for (GameTarget* const t : known.targets.all()) {
            t->resources.environment.clear();
            t->resources.setting = [this](std::string_view, std::string_view) { return to_utf8(game()); };
            t->resources.settings_key = "resources";
            targets.project_opened(t->id);
        }
        targets.set_working_folder(home);
    }
    // Once the game's files are there.
    void start() {
        assets.emplace(known, targets, project());
        const Services s{.main = main, .files = files, .models = &models, .textures = &textures, .assets = &*assets};
        for (ToolGroup& g : plugin_tools(s, known)) box.add(std::move(g));
    }
    ~Desk() {
        std::error_code e;
        fs::remove_all(home, e);
    }
    Desk(const Desk&) = delete;
    Desk& operator=(const Desk&) = delete;

    fs::path project() const { return home / "projects/T"; }
    fs::path game() const { return home / "game"; }

    Value ask(const std::string& tool, const Value& args) { return call(box, tool, args); }
    // The same, while somebody gives this answer to whatever is asked.
    Value ask(const std::string& tool, const Value& args, Decision answer) {
        std::atomic<bool> over = false;
        std::thread somebody([&] {
            for (; !over; std::this_thread::sleep_for(std::chrono::milliseconds(1))) {
                if (approvals.pending()) approvals.answer(answer);
            }
        });
        Value out = call(box, tool, args);
        over = true;
        somebody.join();
        return out;
    }

    // From a thread as tools are called on, while this one does what it does in every frame.
    Value ask_from_outside(const std::string& tool, const Value& args) {
        std::atomic<bool> over = false;
        Value out;
        std::thread caller([&] {
            out = call(box, tool, args);
            over = true;
        });
        for (; !over; std::this_thread::sleep_for(std::chrono::milliseconds(1))) main.pump();
        caller.join();
        return out;
    }

private:
    static fs::path fresh() {
        static int count = 0;
        const fs::path p = WriteSandbox::canonical(fs::temp_directory_path() / ("mason-agent-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(++count)));
        fs::create_directories(p / "projects/T/T");
        fs::create_directories(p / "game");
        return p;
    }
    WriteSandbox::Places places() {
        return {[this] { return project(); },
                [this]() -> std::optional<WriteGame> {
                    const GameTarget* const t = targets.active();
                    return t ? std::optional(WriteGame{t->id, t->name, t->name_space, {t->folders.begin(), t->folders.end()}, game(), t->confirm_writes}) : std::nullopt;
                },
                [this] { return home / ".openmason/exports"; }};
    }
};

std::string content_of(const fs::path& file) {
    auto content = read_file(file);
    if (!content) throw std::runtime_error("no file " + to_utf8(file));
    return *std::move(content);
}
std::span<const std::byte> bytes_of(const std::string& s) { return std::as_bytes(std::span(s)); }
std::vector<cenda::omformat::ZipEntry> entries_of(const std::string& zip) { return cenda::omformat::read_zip(bytes_of(zip)); }
std::string entry_in(const std::string& zip, std::string_view name) {
    for (const cenda::omformat::ZipEntry& e : entries_of(zip)) {
        if (e.name == name) return {reinterpret_cast<const char*>(e.data.data()), e.data.size()};
    }
    throw std::runtime_error("no entry " + std::string(name));
}
void put(const fs::path& file, std::string_view content) {
    fs::create_directories(file.parent_path());
    if (std::string error; !write_file(file, content, &error)) throw std::runtime_error(error);
}

// ---- Stonebreak

// What the recorded steps worked on: ~/.cache/om-9/steps/assets_fixtures.py made the same of the same files.
struct Stonebreak : Desk {
    Stonebreak() : Desk(kFixtures / "plugins/stonebreak") {
        for (const char* name : {"blocks/SB_Furnace", "blocks/SB_Oak_Door", "blocks/SB_Sand", "blocks/SB_Coal_Ore", "blocks/SB_Clay", "blocks/SB_Glass", "items/SB_Torch", "items/SB_Bow",
                                 "items/SB_Stick", "items/SB_Stone_Pickaxe", "items/SB_Bass", "items/SB_Wooden_Bucket"}) {
            take("sbo/" + std::string(name) + ".sbo");
        }
        for (const char* name : {"Mobs/SB_Cow", "Mobs/SB_Goblin", "Clothing/SB_Bandana", "Vehicles/SB_Dinghy"}) take("sbe/" + std::string(name) + ".sbe");
        const std::string furnace = content_of(game() / "sbo/blocks/SB_Furnace.sbo"), goblin = content_of(game() / "sbe/Mobs/SB_Goblin.sbe");
        put(project() / "furnace.omo", entry_in(furnace, "model.omo"));
        put(project() / "lit.omo", entry_in(furnace, "states/Lit/model.omo"));
        put(project() / "goblin.omo", entry_in(goblin, "model.omo"));
        put(project() / "walk.omanim", entry_in(goblin, "states/DrawBow/clip.omanim"));
        put(project() / "bucket.omt", entry_in(content_of(game() / "sbo/items/SB_Wooden_Bucket.sbo"), "texture.omt"));
        put(project() / "stick.omt", entry_in(content_of(game() / "sbo/items/SB_Stick.sbo"), "texture.omt"));
        put(project() / "a.wav", std::string_view("RIFF\x24\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\x44\xac\0\0\x88\x58\x01\0\x02\0\x10\0data\0\0\0\0", 44));
        put(project() / "finished.omchar", content_of(kFixtures / "characters/finished.omchar"));
        start();
        box.add(others());
    }

    void replay(const char* fixture) {
        Replay(box, home).run(fixtures() / fixture);
    }

private:
    void take(const std::string& file) { put(game() / from_utf8(file), content_of(kResources / from_utf8(file))); }

    // Of the tools that are the editor's own, those the steps also called.
    ToolGroup others() {
        ToolGroup g{"other", "", {}};
        g.tools.push_back({"project_open", "", {}, [](const Value&) -> Reply { return Object{}; }});
        g.tools.push_back({"model_open", "", {}, [this](const Value& a) -> Reply {
                               std::string error;
                               if (!models.open(files.sandbox().existing(a["file_path"].as_string()), &error)) throw Refusal(error);
                               return Object{};
                           }});
        return g;
    }
};

void as_in_java() {
    for (const char* fixture : {"assets_lens.json", "assets_drafts.json", "assets_export.json", "assets_mesh.json"}) Stonebreak().replay(fixture);
}

std::string error_of(const Value& answer) { return answer["error"].as_string(); }

// What a person sees of it, and what is asked.
void drafts_are_the_windows() {
    Stonebreak s;
    CHECK(s.ask("sbo_editor_open", Object{{"asset", "stonebreak:torch"}})["value"]["opened"].as_bool(false));
    const auto set = [&](Object patch) { return s.ask("sbo_editor_set", Object{{"patch", std::move(patch)}}); };
    (void)set({{"objectName", "Light"}, {"gameProperties", Object{{"hardness", 2}}}, {"fuel", 5}});
    const auto d = s.assets->document("sbo");
    CHECK(s.assets->shown == "sbo" && d->unsaved() && d->state().name == "Light" && d->history().undo_label() == "Set Fields");
    CHECK(d->history().undo() && d->state().name == "Torch" && !d->unsaved() && !d->history().undo());  // one step, whatever was in it
    CHECK(d->history().redo());
    // The same again is no step.
    (void)set({{"objectName", "Light"}});
    CHECK(d->history().undo() && !d->unsaved() && d->history().redo());

    const Object furnace{{"asset", "stonebreak:furnace"}, {"timeout_seconds", 5}};
    CHECK(s.ask("sbo_editor_open", furnace, Decision::declined)["value"]["reason"].as_string() == "user_declined" && s.assets->document("sbo") == d);
    CHECK(s.ask("sbo_editor_open", furnace, Decision::approved)["value"]["opened"].as_bool(false) && s.assets->document("sbo") != d);
    // The one that is open already keeps its steps.
    (void)set({{"author", "a"}});
    const auto now = s.assets->document("sbo");
    CHECK(now->history().undo() && s.ask("sbo_editor_open", furnace)["value"]["opened"].as_bool(false) && s.assets->document("sbo") == now && now->history().redo());

    CHECK(s.ask_from_outside("asset_check_winding", furnace) == s.ask("asset_check_winding", furnace) && s.ask_from_outside("sbo_editor_get", Object{}) == s.ask("sbo_editor_get", Object{}));

    // An export does not take the place of something unsaved.
    std::string error;
    CHECK(s.models.open(s.project() / "furnace.omo", &error));
    const Value exported = s.ask("sbo_export", Object{{"params", Object{{"objectName", "New"}}}, {"file_path", "project:New"}});
    CHECK(exported["value"]["exported"].as_bool(false) && exported["value"]["message"].as_string().contains("unsaved changes") && s.assets->document("sbo") == now);
    // The model is saved first when it has to be; without a file somebody would have to say where.
    CHECK(s.models.model()->edit("Rename", [](MeshDocument::Edit& e) { e.file().name = "Other"; }) && s.models.model()->unsaved());
    CHECK(s.ask("sbe_export", Object{{"params", Object{}}, {"file_path", "project:Other"}})["value"]["objectId"].as_string() == "stonebreak:other" && !s.models.model()->unsaved());
    s.models.create();
    const Value nowhere = s.ask_from_outside("sbe_export", Object{{"params", Object{}}, {"file_path", "project:Other"}});
    CHECK(!nowhere["value"]["exported"].as_bool(true) && nowhere["value"]["reason"].as_string() == "model_save_prompt_unavailable");
}

// Of what is open in the Texture Editor, saved first when it has to be.
void exports_of_textures() {
    Stonebreak s;
    std::string error;
    const auto make = [&](const std::string& name) { return s.ask("sbo_export", Object{{"params", Object{{"source", "texture"}}}, {"file_path", "project:" + name}}); };
    CHECK(error_of(make("A")).starts_with("No texture is open"));
    CHECK(s.textures.open(s.project() / "stick.omt", &error) && make("A")["value"]["objectId"].as_string() == "stonebreak:stick" && s.textures.saves == 0);
    s.textures.front()->add_layer("more");
    CHECK(make("B")["value"]["exported"].as_bool(false) && s.textures.saves == 1 && !s.textures.front()->unsaved());
    const std::string made = content_of(s.project() / "B.sbo");
    CHECK(entry_in(made, "texture.omt") == content_of(s.project() / "stick.omt") && !entry_in(made, "mesh.omo").empty());
    s.textures.open_ones.add(paint::TextureDocument::of_face(paint::Pixels(4, 4), 0, 1, {0, 0, 1, 1}, nullptr));
    CHECK(error_of(make("C")).starts_with("face_region_active: "));
    s.textures.create(4, 4);
    CHECK(make("D")["value"]["exported"].is_null() && !error_of(make("D")).empty());  // no file, and nobody can be asked on this thread
    CHECK(s.ask_from_outside("sbo_export", Object{{"params", Object{{"source", "texture"}}}})["value"]["reason"].as_string() == "texture_save_prompt_unavailable");
}

// Written once somebody agrees: only the meshes are other ones, and an old file keeps its layout.
void meshes_of_items() {
    Stonebreak s;
    const fs::path bow = s.game() / "sbo/items/SB_Bow.sbo";
    const std::string before = content_of(bow);
    const Object args{{"items", Array{"stonebreak:bow"}}, {"timeout_seconds", 5}};
    const Value declined = s.ask("sbo_item_mesh", args, Decision::declined)["value"];
    CHECK(declined["written"].as_integer(-1) == 0 && declined["declined"]["reason"].as_string() == "user_declined" && content_of(bow) == before);
    CHECK(s.ask("sbo_item_mesh", args, Decision::approved)["value"]["written"].as_integer(0) == 1);
    const std::string after = content_of(bow);
    const Value was = *parse_json(entry_in(before, "manifest.json")), is = *parse_json(entry_in(after, "manifest.json"));
    CHECK(was["gameProperties"] == is["gameProperties"] && is["version"].as_string() == "1.13" && is["extensions"].is_null() && is["createdAt"] == was["createdAt"]);
    CHECK(is["rendering"]["renderLayer"] == was["gameProperties"]["renderLayer"] && entry_in(after, "texture.omt") == entry_in(before, "texture.omt"));
    CHECK(asset::same_mesh(entry_in(after, "mesh.omo"), *asset::sprite_mesh(entry_in(before, "texture.omt"), is["objectName"].as_string())));
    const Value again = s.ask("sbo_item_mesh", args)["value"];
    CHECK(again["to_write"].as_integer(-1) == 0 && again["items"].at_pointer("/0/unchanged").as_bool(false) && again["items"].at_pointer("/0/sprites").array()->size() == 5);
}

// ---- A game that says nothing but what its objects are

constexpr const char* kTools = R"({"tools": [
  {"name": "things", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "list", "fileType": ["bst", "thg"]}},
  {"name": "thing_show", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "manifest", "fileType": ["thg", "bst"]}},
  {"name": "thing_open", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "draft_open", "fileType": "thg"}},
  {"name": "thing_get", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "draft_get", "fileType": "thg"}},
  {"name": "thing_set", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "draft_set", "fileType": "thg"}},
  {"name": "thing_save", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "draft_save", "fileType": "thg"}},
  {"name": "thing_make", "description": "d", "inputSchema": {"type": "object"}, "does": {"asset": "export", "fileType": "thg"}}
]})";

void a_small_game() {
    const small_game::Game files;  // its files and scripts
    put(files.folder / "plugin/tools.json", kTools);
    std::string manifest = small_game::kManifest;
    const auto replace = [&](const std::string& what, const std::string& with) { manifest.replace(manifest.find(what), what.size(), with); };
    replace("\"api\": \"1.5\"", "\"api\": \"1.7\"");
    replace("\"extension\": \".thg\"", "\"extension\": \".thg\", \"save\": {\"root\": \"target\", \"folder\": \"thg.block\", \"name\": \"thing\"}");
    replace("\"contributes\": {", "\"contributes\": {\"agentTools\": [{\"id\": \"small.things\", \"summary\": \"s\", \"file\": \"tools.json\"}],");
    Desk s(files.folder / "plugin", manifest);
    fs::copy(files.folder / "game", s.game(), fs::copy_options::recursive);
    s.start();
    CHECK(s.box.groups().size() == 1 && s.box.groups()[0].id == "small.things" && plugin_write_kinds(s.known).size() == 1 && s.files.sandbox().folder_of(plugin_write_kinds(s.known)[0]) == "things/blocks");

    // Of two with one name that of the first container counts, whatever the tool is.
    const Value all = s.ask("things", Object{{"query", "stick"}})["value"];
    CHECK(all["total"].as_integer(0) == 2 && all["assets"].at_pointer("/0/kind").as_string() == "bst");
    const Value shown = s.ask("thing_show", Object{{"asset", "OAK"}})["value"];
    CHECK(shown["kind"].as_string() == "thg" && shown["manifest"]["objectName"].as_string() == "Oak" && shown["inventory"]["states"].array()->empty() && !shown.find("gameplay"));
    CHECK(error_of(s.ask("thing_open", Object{{"asset", "small:cat"}})).contains("no_such_file"));  // nothing opens beasts
    CHECK(error_of(s.ask("thing_get", Object{})) == "nothing is loaded in the THG editor — call thing_open first");

    CHECK(s.ask("thing_open", Object{{"asset", "small:oak"}})["value"]["opened"].as_bool(false));
    const auto set = [&](Object patch) { return s.ask("thing_set", Object{{"patch", std::move(patch)}}); };
    const Value changed = set({{"objectName", "Oak 2"}, {"objectType", "ITEM"}, {"props", Object{{"number", 3}, {"weight", 1.0}}}})["value"];
    CHECK(changed["dirty"].as_bool(false) && changed["document"]["objectName"].as_string() == "Oak 2" && changed["document"]["objectType"].as_string() == "item");
    CHECK(changed["document"].at_pointer("/extensions/small:play/props/number").as_integer(0) == 3);
    CHECK(error_of(set({{"props", Object{{"number", -1}}}})) == "invalid_params: props/number: must be at least 0");
    CHECK(error_of(set({{"drops", Object{}}})).contains("does not say how agents change it") && error_of(set({{"prop", 1}})).contains("Did you mean 'props'?"));
    CHECK(error_of(set({{"objectType", "stone"}})) == "Unknown objectType 'stone'. Valid: block, item.");
    CHECK(set({{"props", Value()}})["value"]["document"].at_pointer("/extensions/small:play/props").is_null());
    (void)set({{"objectType", "block"}, {"props", Object{{"number", 1}}}});
    CHECK(error_of(s.ask("thing_save", Object{})) == "invalid_draft: numeric_id_conflict: 1 is taken by builtin:air; change props.number");
    (void)set({{"props", Object{{"number", 7}}}});
    const Value saved = s.ask("thing_save", Object{{"file_path", "Seven"}})["value"];
    CHECK(saved["saved"].as_bool(false) && saved["root"].as_string() == "target" && fs::exists(s.game() / "things/blocks/Seven.thg"));

    // A new one: what the schema describes goes in, what a script would have to say does not.
    s.models.create();
    std::string error;
    CHECK(s.models.model()->save_as(s.project() / "m.omo", &error) == SaveResult::saved);
    const Value made = s.ask("thing_make", Object{{"file_path", "project:Made"}, {"params", Object{{"objectName", "Made Up"}, {"props", Object{{"number", 8}}}}}})["value"];
    CHECK(made["exported"].as_bool(false) && made["objectId"].as_string() == "small:made_up");
    CHECK(s.ask("thing_get", Object{})["value"]["document"].at_pointer("/extensions/small:play/props/number").as_integer(0) == 8);
    CHECK(error_of(s.ask("thing_make", Object{{"params", Object{{"props", Object{{"number", 7}}}}}})).contains("7 is taken by small:oak — pass props.number (next free: 3)"));
}

// Only the plugin has the game, in a copy: that can be read.
void a_packaged_game() {
    Desk s(kFixtures / "plugins/stonebreak");
    put(s.home / "jar/sbo/items/SB_Torch.sbo", content_of(kResources / "sbo/items/SB_Torch.sbo"));
    GameTarget& t = *s.known.targets.find("stonebreak");
    t.resources.setting = {};
    t.resources.packaged = open_folder(s.home / "jar");
    s.start();
    const Object torch{{"asset", "stonebreak:torch"}};
    CHECK(s.ask("asset_list", Object{})["value"]["assets"].at_pointer("/0/sizeBytes").as_integer(0) > 0 && s.ask("asset_manifest", torch)["value"]["file"].as_string() == "sbo/items/SB_Torch.sbo");
    CHECK(s.ask("asset_texture_describe", torch)["value"]["textureSize"].as_string() == "16x16" && error_of(s.ask("sbo_editor_open", torch)).starts_with("read_only_asset: "));
    CHECK(s.ask("sbo_item_mesh", Object{})["value"]["errors"].at_pointer("/0/message").as_string().contains("read only"));
}

// ---- Functions of a plugin, its pages

void functions_and_pages() {
    MainThread main;
    ApprovalGate approvals;
    FileWriter files(main, WriteSandbox({}), [] { return WritePolicy::never_ask; }, nullptr, &approvals);
    Contributions known;
    AgentTools group{"p.tools", "s", {}};
    group.tools.push_back({"p_words", "d", Object{{"type", "object"}}, "", {}, "", [](const Value& a) -> Value { return "hello " + a["name"].as_string(); }});
    group.tools.push_back({"p_value", "d", Object{{"type", "object"}}, "", {}, "", [](const Value&) -> Value { return Object{{"n", 1}}; }});
    group.tools.push_back({"p_fails", "d", Object{{"type", "object"}}, "", {}, "", [](const Value&) -> Value { throw std::runtime_error("no\nstack traceback:\n\tx"); }});
    known.agent_tools.add("p", std::move(group));
    ToolBox box;
    for (ToolGroup& g : plugin_tools({.main = main, .files = files}, known)) box.add(std::move(g));
    const Reply words = box.find("p_words")->run(Object{{"name", "you"}});
    CHECK(words.plain && words.value->as_string() == "hello you" && call(box, "p_value", Object{})["value"]["n"].as_integer(0) == 1);
    CHECK(error_of(call(box, "p_fails", Object{})) == "no");

    ToolGroup meta = contract_group("core.meta");
    Pages guides = Pages::guides();
    guides.pages.push_back({"assets", "# Of a plugin"});
    handle_guide(meta, guides);
    CHECK(meta.tool("describe_api").description.ends_with("Plugin topics: assets.") && meta.tool("describe_api").run(Object{{"topic", "assets"}}).value->as_string() == "# Of a plugin");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 3) {  // the meshes of all items, to be held against Java's: editor_agent_assets <folder with .sbo files> <folder to put them>
            Desk s(kFixtures / "plugins/stonebreak");
            fs::create_directories(s.game() / "sbo/items");
            fs::copy(argv[1], s.game() / "sbo/items", fs::copy_options::recursive);
            s.start();
            std::puts(compact_json(s.ask("sbo_item_mesh", Object{}, Decision::approved)["value"]["errors"]).c_str());
            fs::copy(s.game() / "sbo/items", argv[2], fs::copy_options::recursive);
            return 0;
        }
        as_in_java();
        drafts_are_the_windows();
        exports_of_textures();
        meshes_of_items();
        a_small_game();
        a_packaged_game();
        functions_and_pages();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "stopped: %s\n", e.what());
        ++failures;
    }
    if (failures == 0) std::puts("asset tools: ok");
    return failures == 0 ? 0 : 1;
}
