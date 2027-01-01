// The typed assets a C++ game uses (mason/host/assets.hpp, #224): a host whose "models" are texts that name their "textures"; the
// same cases as the Java binding's AssetRegistryTest. Then two hosts on one registry, whose assets depend on each other: how
// Stonebreak's C++ types and its Java ones live side by side during its port. Plain CHECKs.

#include "mason/host/assets.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

using mason::host::Asset;
using mason::host::Assets;
using mason::host::AssetSource;
using mason::host::AssetType;
using mason::host::Error;
using mason::host::Load;

template <class Call>
std::string refused(const Call& call) {
    try {
        call();
    } catch (const Error& e) {
        return e.what();
    }
    return "";
}

struct Files {
    std::mutex mutex;
    std::map<std::string, std::string> texts;

    void put(const std::string& path, const std::string& text) {
        const std::lock_guard lock(mutex);
        texts[path] = text;
    }

    AssetSource source() {
        return {[this](const std::string& path) -> std::optional<std::string> {
                    const std::lock_guard lock(mutex);
                    const auto it = texts.find(path);
                    return it == texts.end() ? std::nullopt : std::optional(it->second);
                },
                [this](const std::string& folder, const std::string& suffix) {
                    const std::lock_guard lock(mutex);
                    std::vector<std::string> out;
                    for (const auto& [path, text] : texts) {
                        if (path.starts_with(folder + "/") && path.ends_with(suffix)) out.push_back(path);
                    }
                    return out;
                }};
    }
};

std::atomic<int> textures_alive{0};

struct Texture {
    std::string pixels;
    bool uploaded = false;

    explicit Texture(std::string p) : pixels(std::move(p)) { textures_alive++; }
    Texture(Texture&& o) noexcept : pixels(std::move(o.pixels)), uploaded(o.uploaded) { textures_alive++; }
    ~Texture() { textures_alive--; }
};

struct Model {
    std::string name;
    std::vector<std::shared_ptr<const Texture>> textures;
};

struct Host {
    Files files;
    std::atomic<int> texture_loads{0};
    std::vector<std::string> warnings;
    std::mutex warned;
    Assets assets;
    AssetType<Texture> textures;
    AssetType<Model> models;

    explicit Host(int workers)
        : assets(files.source(), workers,
                 [this](const std::string& text) {
                     const std::lock_guard lock(warned);
                     warnings.push_back(text);
                 }),
          textures(assets.type<Texture>(
              "texture",
              [this](Load& load) {
                  texture_loads++;
                  return Texture(load.read(load.id()));
              },
              [](const std::string& id, Texture& t) {
                  if (t.pixels == "too big") throw Error("no room for " + id);
                  t.uploaded = true;
              })),
          models(assets.type<Model>("model", [this](Load& load) {
              const std::string text = load.read(load.id());
              Model m;
              size_t at = text.find(' ');
              m.name = text.substr(0, at);
              while (at != std::string::npos) {
                  const size_t end = text.find(' ', at + 1);
                  m.textures.push_back(load.require(textures, text.substr(at + 1, end == std::string::npos ? end : end - at - 1)));
                  at = end;
              }
              return m;
          })) {
        files.put("/skin.tex", "brown");
        files.put("/cow.mdl", "cow /skin.tex");
    }

    void change(const std::string& path, const std::string& text) {
        files.put(path, text);
        assets.changed(path);
    }

    template <class Done>
    void update_until(const Done& done) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!done() && std::chrono::steady_clock::now() < until) {
            assets.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(done());
    }
};

void test_loads_shares_and_unloads(int workers) {
    {
        Host h(workers);
        Asset<Model> a = h.assets.acquire(h.models, "/cow.mdl");
        Asset<Model> b = h.assets.acquire(h.models, "/cow.mdl");
        CHECK(workers > 0 || !a.get_if_ready());
        CHECK(a.get()->name == "cow" && a.get() == b.get() && a.get() == b.get_if_ready());
        CHECK(a.get()->textures.at(0)->uploaded);  // a model is ready after its textures' finish step
        CHECK(h.texture_loads == 1 && a.error().empty());
        a.release();
        a.release();  // a reference is given back once
        h.assets.update();
        CHECK(textures_alive == 1);
        b = {};
        h.assets.update();
        CHECK(textures_alive == 0 && h.assets.stats().assets == 0);

        const Asset<Model> none = h.assets.acquire(h.models, "/none.mdl");
        CHECK(refused([&] { none.get(); }) == "model '/none.mdl' failed to load: no file /none.mdl");
        CHECK(none.error() == "no file /none.mdl" && h.warnings.size() == 1);

        const Asset<Texture> kept = h.assets.acquire(h.textures, "/skin.tex");
        CHECK(kept.get()->pixels == "brown");
        const Asset<Texture> last = h.assets.acquire(h.textures, "/skin.tex");
    }
    CHECK(textures_alive == 0);
}

void test_owner_thread() {
    Host h(2);
    h.assets.update();  // this thread is the owner
    const Asset<Texture> skin = h.assets.acquire(h.textures, "/skin.tex");
    std::future<bool> waiting = std::async(std::launch::async, [&] { return skin.get()->uploaded; });
    h.update_until([&] { return waiting.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    CHECK(waiting.get());
    CHECK(!std::async(std::launch::async, [&] { return refused([&] { h.assets.update(); }); }).get().empty());
}

void test_reloads(int workers) {
    Host h(workers);
    const Asset<Model> cow = h.assets.acquire(h.models, "/cow.mdl");
    const std::shared_ptr<const Model> before = cow.get();
    std::vector<std::string> heard;
    h.assets.on_reload<Texture>(h.textures, [&](const std::string& id, const Texture* old, const Texture& now) {
        heard.push_back(id);
        CHECK(old == before->textures[0].get() && now.uploaded);
        CHECK(cow.get()->textures[0].get() == &now);  // everything has landed when listeners run
    });
    h.assets.on_reload<Model>(h.models, [&](const std::string& id, const Model* old, const Model&) {
        heard.push_back(id);
        CHECK(old == before.get());
        throw Error("a listener's failure stays its own");
    });
    h.change("/skin.tex", "black");
    h.update_until([&] { return heard.size() == 2; });
    CHECK((heard == std::vector<std::string>{"/skin.tex", "/cow.mdl"}));
    CHECK(cow.get()->textures[0]->pixels == "black" && before->textures[0]->pixels == "brown");
    CHECK(h.assets.stats().reloads == 1 && h.assets.stats().reloaded == 2 && h.warnings.size() == 1);
}

void test_failed_reloads() {
    Host h(1);
    const Asset<Model> cow = h.assets.acquire(h.models, "/cow.mdl");
    const auto before = cow.get();
    h.change("/cow.mdl", "cow /none.tex");
    h.update_until([&] { return !cow.error().empty(); });
    CHECK(cow.get() == before && cow.error() == "texture '/none.tex' failed to load: no file /none.tex");

    h.change("/skin.tex", "too big");  // the finish step refuses it
    const Asset<Texture> skin = h.assets.acquire(h.textures, "/skin.tex");
    h.update_until([&] { return !skin.error().empty(); });
    CHECK(skin.get()->pixels == "brown");

    h.files.put("/none.tex", "white");  // the missing file appears
    h.assets.changed("/none.tex", MAS_FILE_CREATED);
    h.update_until([&] { return cow.get() != before; });
    CHECK(cow.get()->textures[0]->pixels == "white" && cow.error().empty());
}

void test_refusals() {
    Host h(0);
    const auto wrong = h.assets.type<std::string>("wrong", [&](Load&) { return h.assets.acquire(h.models, "/cow.mdl").get()->name; });
    const Asset<std::string> w = h.assets.acquire(wrong, "w");
    CHECK(refused([&] { w.get(); }).find("require model '/cow.mdl' from the load") != std::string::npos);

    std::vector<AssetType<std::string>> pair;
    pair.push_back(h.assets.type<std::string>("a", [&](Load& load) { return *load.require(pair[1], "x"); }));
    pair.push_back(h.assets.type<std::string>("b", [&](Load& load) { return *load.require(pair[0], "x"); }));
    const Asset<std::string> a = h.assets.acquire(pair[0], "x");
    CHECK(refused([&] { a.get(); }).find("depend on each other") != std::string::npos);
}

void test_folders_and_watching() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / u8"mason_h\u00F6st_assets";
    fs::remove_all(root);
    const auto put = [&](const char* path, const std::string& text) {
        fs::create_directories((root / path).parent_path());
        std::ofstream(root / path, std::ios::binary) << text;
    };
    put("tree/mobs/cow.mdl", "new");
    put("packed/mobs/cow.mdl", "old");
    put("packed/mobs/ox.mdl", "ox");
    put("packed/mobs/notes.txt", "x");
    const AssetSource source = mason::host::folders({root / "tree", root / "packed"});
    CHECK((source.list("/mobs", ".mdl") == std::vector<std::string>{"/mobs/cow.mdl", "/mobs/ox.mdl"}));
    CHECK(source.read("/mobs/cow.mdl") == "new" && source.read("/mobs/ox.mdl") == "ox" && !source.read("/mobs") && source.list("/none", "").empty());
    {
        Assets assets(source, 1);
        const auto names = assets.type<std::vector<std::string>>("catalog", [](Load& load) {
            std::vector<std::string> out;
            for (const std::string& path : load.list(load.id(), ".mdl")) out.push_back(load.read(path));
            return out;
        });
        const auto mobs = assets.acquire(names, "/mobs");
        CHECK((*mobs.get() == std::vector<std::string>{"new", "ox"}));
        assets.watch(root / "tree", "/", 20);
        put("tree/mobs/pig.mdl", "pig");
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (mobs.get()->size() < 3 && std::chrono::steady_clock::now() < until) {
            assets.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK((*mobs.get() == std::vector<std::string>{"new", "ox", "pig"}));
    }
    fs::remove_all(root);
}

// The first host runs the loop and has textures and "scenes" (what Java would keep); the second has "blocks", made of a texture of the
// first, and the first's scenes are made of blocks.
void test_two_hosts(int workers) {
    Host first(workers);
    first.files.put("/stone.blk", "stone /skin.tex");
    first.files.put("/hill.scn", "hill /stone.blk");

    struct Block {
        std::string name;
        std::string pixels;
        bool finished = false;
    };
    std::atomic<int> updates{0};
    Assets second(first.assets.registry(), first.files.source(),
                  {.run = [&](const mas_job& job) { CHECK(first.assets.run(job)); },
                   .handle = {},
                   .update = [&] { updates++; first.assets.update(); }});
    const auto split = [](const std::string& text) { return std::pair(text.substr(0, text.find(' ')), text.substr(text.find(' ') + 1)); };
    const auto blocks = second.type<Block>(
        "block",
        [&](Load& load) {
            const auto [name, texture] = split(load.read(load.id()));
            // Another host's: this one knows its number, the other one its value. In a reload that is the one that has not landed.
            const mason::host::Required required = load.require(first.textures.number(), texture);
            return Block{name, first.assets.value(first.textures, required)->pixels};
        },
        [](const std::string&, Block& b) { b.finished = true; });
    first.assets.set_others({.run = [&](const mas_job& job) { CHECK(second.run(job)); },
                             .handle = [&](const mas_event& event) { CHECK(second.handle(event)); },
                             .update = {}});
    const auto scenes = first.assets.type<std::string>("scene", [&](Load& load) {
        const auto [name, block] = split(load.read(load.id()));
        load.require(blocks.number(), block);
        return name;
    });

    CHECK(!refused([&] { second.update(); }).empty());
    {
        // Asked for by the first host only: the second learns the block's id from the registry.
        const Asset<std::string> hill = first.assets.acquire(scenes, "/hill.scn");
        CHECK(*hill.get() == "hill");
        const int64_t number = mas_find(first.assets.registry(), blocks.number(), "/stone.blk");
        const auto stone = second.value(blocks, number);
        CHECK(stone && stone->name == "stone" && stone->pixels == "brown" && stone->finished);

        // One file changes, both hosts' assets land together.
        std::vector<std::string> heard;
        first.assets.on_reload<Texture>(first.textures, [&](const std::string& id, const Texture*, const Texture&) {
            heard.push_back(id);
            CHECK(second.value(blocks, number)->pixels == "black");
        });
        second.on_reload<Block>(blocks, [&](const std::string& id, const Block* old, const Block& now) {
            heard.push_back(id);
            CHECK(old->pixels == "brown" && now.pixels == "black" && now.finished);
        });
        first.assets.on_reload<std::string>(scenes, [&](const std::string& id, const std::string*, const std::string&) { heard.push_back(id); });
        first.change("/skin.tex", "black");
        first.update_until([&] { return heard.size() == 3; });
        CHECK((heard == std::vector<std::string>{"/skin.tex", "/stone.blk", "/hill.scn"}));
        CHECK(first.assets.stats().reloads == 1);

        // And the second host asks for one of its own, whose finish step waits for the loop.
        first.files.put("/dirt.blk", "dirt /earth.tex");
        first.files.put("/earth.tex", "dark");
        const Asset<Block> dirt = second.acquire(blocks, "/dirt.blk");
        CHECK(dirt.get()->pixels == "dark" && dirt.get()->finished && updates > 0);
    }
    first.assets.update();
    CHECK(first.assets.stats().assets == 0);
}

}  // namespace

int main() {
    for (const int workers : {0, 1, 3}) {
        test_loads_shares_and_unloads(workers);
        test_reloads(workers);
        test_two_hosts(workers);
    }
    test_owner_thread();
    test_failed_reloads();
    test_refusals();
    test_folders_and_watching();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("host_assets ok");
    return 0;
}
