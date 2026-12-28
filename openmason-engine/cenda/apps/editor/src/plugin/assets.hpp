// What the project browser lists: the files of a project's folder, and of the game it is made for.
#pragma once

#include "plugin/contributions.hpp"

namespace mason::editor {

struct Asset {
    std::string name;    // "Fence"
    std::string folder;  // below the project or the resources, "" = right in it
    fs::path path;       // on disk; or, with `packed`, inside the copy of the game a plugin carries
    bool packed = false;
    std::string type, type_name;  // the file type's id and name
    int type_order = 0;

    std::string label() const { return name + " (" + type_name + ")"; }
};

enum class AssetOrder { name, type };

// Files of the types the browser lists, in all folders but those of backups and hidden ones.
std::vector<Asset> assets_in(const fs::path& project_folder, const Contributions& known);
// Files in the folders the target names for its types, as far as `opens` says that something opens the type.
std::vector<Asset> assets_of(const GameTarget& target, const GameTargets& targets, const Contributions& known,
                             const std::function<bool(std::string_view type)>& opens);
// Those whose name contains `search`, sorted.
std::vector<const Asset*> arranged(const std::vector<Asset>& assets, std::string_view search, AssetOrder order, bool descending);

}  // namespace mason::editor
