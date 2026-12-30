// What the tests of asset containers without a window share: checks, a game with its plugin, and its files.
#pragma once

#include "asset/asset_document.hpp"
#include "asset/container.hpp"
#include "plugin/manifest.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace mason::editor::asset::test {

inline int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++mason::editor::asset::test::failures;                         \
        }                                                                   \
    } while (0)
// Two texts that must be the same; where they first differ, and in what.
#define CHECK_SAME(what, is, wanted) mason::editor::asset::test::same_text(__LINE__, what, is, wanted)

inline void same_text(int line, const std::string& what, const std::string& is, const std::string& wanted) {
    if (is == wanted) return;
    const auto at = static_cast<std::size_t>(std::ranges::mismatch(is, wanted).in1 - is.begin());
    const std::size_t from = at < 60 ? 0 : at - 60;
    std::fprintf(stderr, "line %d: %s differs at %zu:\n--- is\n%s\n--- wanted\n%s\n", line, what.c_str(), at, is.substr(from, 200).c_str(), wanted.substr(from, 200).c_str());
    ++failures;
}

template <typename What>
std::string refusal(const What& what) {
    try {
        what();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "(nothing was refused)";
}

inline const fs::path kFixtures = fs::path(MASON_EDITOR_FIXTURES), kRecorded = kFixtures / "assets", kResources = fs::path(MASON_GAME_FIXTURES);

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("mason-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

inline std::string content_of(const fs::path& file) {
    auto content = read_file(file);
    if (!content) throw std::runtime_error("no file " + to_utf8(file));
    return std::move(*content);
}
inline std::span<const std::byte> bytes_of(const std::string& s) { return std::as_bytes(std::span(s)); }
inline std::string text_of(std::span<const std::byte> b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

// "sbo/items/X.sbo" is one of the game's, "files/.." one that lies with what was recorded.
inline fs::path game_file(const std::string& name) { return (name.starts_with("files/") ? kRecorded : kResources) / from_utf8(name); }

inline std::string entry_in(const std::string& zip, std::string_view name) {
    for (const cenda::omformat::ZipEntry& e : cenda::omformat::read_zip(bytes_of(zip))) {
        if (e.name == name) return text_of(e.data);
    }
    throw std::runtime_error("no entry " + std::string(name));
}
inline std::vector<std::string> names_in(const std::string& zip) {
    std::vector<std::string> out;
    for (const cenda::omformat::ZipEntry& e : cenda::omformat::read_zip(bytes_of(zip))) out.push_back(e.name);
    return out;
}

// What the fixtures leave out: the game has this file, and there is nothing in it.
struct Rest : PluginSource {
    fs::path nowhere;
    std::optional<std::string> read(std::string_view path) const override { return path == "texture atlas/atlas_metadata.json" ? std::optional<std::string>("") : std::nullopt; }
    std::vector<std::string> list(std::string_view) const override { return {}; }
    const fs::path& location() const override { return nowhere; }
};

// The game's plugin, working on the files of the fixtures.
struct Game {
    Contributions known;
    GameTargets targets{known.targets};

    Game() {
        const auto plugin = open_folder(kFixtures / "plugins/stonebreak");
        const Manifest manifest = Manifest::parse(parse_json(plugin->read("plugin.json").value()).value());
        known.add_core_file_types();
        register_contributions(manifest, plugin, plugin, known);
        GameTarget& target = *known.targets.find("stonebreak");
        target.resources.environment.clear();
        target.resources.setting = [](std::string_view, std::string_view) { return to_utf8(kResources); };
        target.resources.packaged = std::make_shared<Rest>();
        targets.set_working_folder(fs::temp_directory_path());
        targets.project_opened("stonebreak");
    }
    const AssetContainer& container(std::string_view id) const { return *known.asset_containers.find(id); }
    const AssetContainer& container_of(const std::string& file) const { return container(file.substr(file.rfind('.') + 1)); }
    AssetState read(const std::string& file) const {
        const std::string content = content_of(game_file(file));
        return read_container(container_of(file), bytes_of(content), file);
    }
};

}  // namespace mason::editor::asset::test
