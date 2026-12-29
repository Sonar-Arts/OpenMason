// plugin.json: who a plugin is, and what it adds.
#pragma once

#include "plugin/contributions.hpp"

namespace mason::editor {

// The version of the plugin contract: the manifest, the host functions and the events. A plugin names the one it was made
// for. The same major number and no higher minor number loads; a new minor only adds.
struct ApiVersion {
    int major = 1, minor = 0;
    std::string text() const { return std::to_string(major) + "." + std::to_string(minor); }
    static std::optional<ApiVersion> parse(std::string_view text);
    bool serves(const ApiVersion& wanted) const { return wanted.major == major && wanted.minor <= minor; }
};
inline constexpr ApiVersion kPluginApi{1, 3};

struct Manifest {
    std::string id, name, version;
    ApiVersion api;
    std::vector<std::string> requires_ids;
    std::string logic;  // a script in the plugin, "" = none
    Value contributes;

    // The head alone. Throws std::invalid_argument.
    static Manifest parse(const Value& json);
};

// Registers everything under "contributes" for its plugin. Throws std::invalid_argument on the first thing that is wrong;
// the caller then removes the owner. The files the manifest names are `beside` it; `whole` is everything the plugin has, where
// a game's packaged resources lie.
void register_contributions(const Manifest& manifest, std::shared_ptr<const PluginSource> beside,
                            std::shared_ptr<const PluginSource> whole, Contributions& into);

}  // namespace mason::editor
