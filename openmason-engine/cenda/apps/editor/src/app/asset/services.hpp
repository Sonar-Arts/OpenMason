// What the asset windows share: the scripts of their sections, the game's objects, files that are picked and folders to put them in.
#pragma once

#include "app/asset/asset_editors.hpp"
#include "app/asset/sound_preview.hpp"

namespace mason::editor::assetui {

struct Services {
    Services(const Contributions& known, const GameTargets& targets, SaveFlow& saving, FileDialog& dialog, AssetEditors::Around around);
    ~Services();
    Services(const Services&) = delete;
    Services& operator=(const Services&) = delete;

    // Asks for a file of the project and reads it.
    using Picked = std::function<void(asset::Part file, const fs::path& path)>;
    void pick(std::string title, std::vector<std::string> extensions, Picked picked);
    void pick_model(Picked picked) { pick("Open Model", {".omo"}, std::move(picked)); }
    void pick_texture(Picked picked) { pick("Open Texture", {".omt"}, std::move(picked)); }
    void pick_clip(Picked picked) { pick("Open Animation", {".omanim"}, std::move(picked)); }
    void pick_sound(Picked picked) { pick("Open Audio Sample", {".wav", ".ogg", ".flac", ".mp3"}, std::move(picked)); }

    // Where the game keeps objects of this subtype, or all of the type: "" when it is not there.
    fs::path game_folder(const AssetContainer& c, std::string_view subtype) const;
    std::string shown_folder(const AssetContainer& c, std::string_view subtype) const;  // "sbo/blocks", or why there is none
    std::string extension_of(const AssetContainer& c) const;                            // ".sbo"

    // The bytes of a model as a file, for as long as the editor runs. Throws std::runtime_error.
    fs::path as_file(const asset::Blob& omo);

    const Contributions& known;
    const GameTargets& targets;
    SaveFlow& saving;
    FileDialog& dialog;
    const AssetEditors::Around around;
    asset::ObjectIndex objects;
    ObjectIcons icons;
    std::unique_ptr<asset::Forms> forms;  // null until the plugins are there, and when their scripts do not run
    SoundPreview sounds;

private:
    fs::path files_;  // where as_file writes
};

// The tabs of a window: the editor's own among the sections.
struct AssetTab {
    std::string key, title;  // key: asset::Problem's names, or the section's id
    int order = 0;
    const AssetSection* section = nullptr;
};
std::vector<AssetTab> tabs_of(const AssetContainer& c, const asset::Forms& forms, bool exporting);
std::vector<std::string> titles_of(const std::vector<AssetTab>& tabs);
// Of the tab where a problem is mended: that with this key, else the first.
std::size_t tab_of(const std::vector<AssetTab>& tabs, std::string_view key);

// A section without a script, from its schema. The changed value.
std::optional<Value> draw_from_schema(const AssetSection& section, const asset::AssetState& s);

}  // namespace mason::editor::assetui
