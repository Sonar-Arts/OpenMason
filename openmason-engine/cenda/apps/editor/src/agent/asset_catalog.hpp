// The assets of the active game by what tools call them: an id, with or without its namespace, or a file. The Java plugin's AssetCatalog over the editor's
// index of the game's objects. On the editor's thread.
#pragma once

#include "agent/asset_tools.hpp"

namespace mason::editor::agent {

struct GameAsset {
    std::string id, name, type;  // type in lower case
    const AssetContainer* container = nullptr;
    std::string path;            // in the game's resources
    fs::path file;               // on disk; empty: only the plugin carries a copy
    std::shared_ptr<const Value> manifest;

    std::string folder() const { return path.substr(0, path.contains('/') ? path.rfind('/') : 0); }
    std::string shown() const { return file.empty() ? path : to_utf8(file); }
};

class AssetCatalog {
public:
    // Of these containers; of two objects with one id that of the first container counts.
    AssetCatalog(AssetDesk& desk, const std::vector<const AssetContainer*>& containers, bool refresh = false);

    const std::vector<GameAsset>& all() const { return all_; }  // by id
    const GameAsset* find(std::string_view name) const;         // null: there is none
    std::vector<const GameAsset*> search(std::string_view words, const AssetContainer* only, std::string_view type) const;  // best first
    std::vector<std::string> near(std::string_view name, std::size_t most) const;

private:
    std::vector<GameAsset> all_;
};

// One of the tool's assets. Throws Refusal, which says what there is.
GameAsset asset_named(const AssetScope& s, const std::string& name);
// The file as it is now. Throws std::runtime_error.
std::string bytes_of(const AssetScope& s, const GameAsset& a);

}  // namespace mason::editor::agent
