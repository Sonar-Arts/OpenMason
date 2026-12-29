// The plugin host: finds plugins, checks them against the contract, registers what they add in the order they need each
// other, and runs their code. A plugin that fails is taken back whole and reported; the editor starts regardless.
#pragma once

#include "plugin/logic.hpp"
#include "plugin/manifest.hpp"

namespace mason::editor {

// What the host functions reach in the editor.
struct HostServices {
    std::function<void(std::string_view text)> show_status;
    std::function<Value()> project;                            // {name, path, target}, or null
    std::function<bool(std::string_view path)> open_file;
    std::function<Value()> texture;                            // of the Texture Editor: {path, name, width, height}, or null
};

class PluginHost {
public:
    enum class State {
        active,
        failed,        // its registration or its code failed; everything of it was taken back
        blocked,       // it needs a plugin that is missing, failed or part of a circle
        duplicate,     // another plugin has its id
        incompatible,  // made for another version of the contract
        unreadable     // no readable plugin.json
    };
    struct Status {
        std::string id, name, version, api;
        fs::path location;
        State state = State::active;
        std::string detail;
    };

    PluginHost(Contributions& into, GameTargets& targets, fs::path settings_folder);
    ~PluginHost();

    void set_services(HostServices services) { services_ = std::move(services); }

    // Where a plugin's manifest is in its folder or archive: the first of these.
    static constexpr std::string_view kManifests[] = {"plugin.json", "META-INF/openmason/plugin.json"};
    // Every plugin in these folders: a folder with a plugin.json, or a .zip / .jar with one. A .jar without one is a plugin
    // for the Java editor alone and is only noted.
    void load(const std::vector<fs::path>& folders);
    // $OPENMASON_PLUGINS_DIR (several, separated like a PATH), else the given folder.
    static std::vector<fs::path> plugin_folders(const fs::path& standard);

    const std::vector<Status>& statuses() const { return statuses_; }

    // To every plugin with code, in the order they registered (stopping: backwards).
    void event(std::string_view name, const Value& payload = Object{});
    void stopping();

    // The saved values of a preference page over its defaults.
    Value settings(const PreferencePage& page) const;
    std::string setting(std::string_view page, std::string_view key) const;
    // False with the reason when they do not fit the schema, or name a game's folder that is none.
    bool save_settings(const PreferencePage& page, const Value& values, std::string* error);

private:
    struct Plugin {
        Manifest manifest;
        std::shared_ptr<PluginSource> files, whole;  // beside its manifest, and all
        std::unique_ptr<PluginLogic> logic;
    };
    std::optional<Plugin> read(const fs::path& location);
    State start(Plugin& plugin, std::string& detail);
    void note(const Plugin& plugin, State state, std::string detail = {});
    Value call(const Plugin& plugin, std::string_view function, const Value& arguments);

    Contributions& into_;
    GameTargets& targets_;
    fs::path settings_folder_;
    HostServices services_;
    std::vector<std::unique_ptr<Plugin>> active_;
    std::vector<Status> statuses_;
};

}  // namespace mason::editor
