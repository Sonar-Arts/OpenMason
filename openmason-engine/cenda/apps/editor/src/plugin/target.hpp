// The games the editor can work for, as plugins describe them, and which one it works for now.
#pragma once

#include "core/registry.hpp"
#include "plugin/source.hpp"

#include <functional>
#include <map>
#include <utility>

namespace mason::editor {

// A game's resources: its source tree when one is found, else the copy the plugin carries (read only).
class ResourceRoot {
public:
    std::string environment;                // names the tree, above everything else
    std::string settings_page, settings_key;  // a preference that names it
    std::vector<std::string> search;        // looked for from the working folder upwards
    std::vector<std::string> within;        // where the tree may lie inside a folder somebody picked ("" = itself)
    std::string marker;                     // a folder every such tree has
    std::shared_ptr<const PluginSource> packaged;  // or null
    std::function<std::string(std::string_view page, std::string_view key)> setting;

    enum class Origin { environment, setting, search, packaged, none };
    struct Place {
        Origin origin = Origin::none;
        fs::path tree;  // empty for packaged and none
    };
    Place locate(const fs::path& working_folder) const;
    // The tree in a folder somebody picked, or nothing.
    std::optional<fs::path> tree_in(const fs::path& picked) const;

    std::optional<std::string> read(std::string_view path, const fs::path& working_folder) const;
    std::vector<std::string> list(std::string_view folder, const fs::path& working_folder) const;
};

struct GameTarget {
    std::string id;
    std::string name;
    std::string name_space;                      // of the ids of its assets
    std::string file_prefix;                     // "SB_"
    std::map<std::string, std::string> folders;  // "sbo", "sbo.block" -> folder in the resources
    bool writable = true;
    bool confirm_writes = true;
    bool legacy_default = false;  // projects from before targets existed are this game's
    std::string ui_content;       // where its UI documents live, "" = none
    ResourceRoot resources;

    std::string folder(std::string_view type, std::string_view subtype = {}) const;
    std::vector<std::string> folders_of(std::string_view type) const;
};

class GameTargets {
public:
    explicit GameTargets(Registry<GameTarget>& registry) : registry_(registry), working_folder_(fs::current_path()) {}

    std::string legacy_id() const;
    void project_opened(std::string_view target);
    void project_closed();
    // With a project open its target, else the first there is. Null when there is none.
    const GameTarget* active() const;
    // The open project names a game no plugin brought.
    bool missing() const { return project_open_ && !project_target_.empty() && !registry_.find(project_target_); }

    ResourceRoot::Place place(const GameTarget& t) const { return t.resources.locate(working_folder_); }
    std::optional<std::string> read(const GameTarget& t, std::string_view path) const {
        return t.resources.read(path, working_folder_);
    }
    std::vector<std::string> list(const GameTarget& t, std::string_view folder) const {
        return t.resources.list(folder, working_folder_);
    }
    void set_working_folder(fs::path folder) { working_folder_ = std::move(folder); }

    std::function<void()> on_change;

private:
    Registry<GameTarget>& registry_;
    fs::path working_folder_;
    bool project_open_ = false;
    std::string project_target_;
};

}  // namespace mason::editor
