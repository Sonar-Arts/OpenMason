// What a plugin adds to the editor, as its manifest describes it (openmason-engine/docs/plugins.md is the reference). The editor's own
// features are in the same registries, owned by kCoreId.
#pragma once

#include "core/keybinds.hpp"
#include "core/theme.hpp"
#include "plugin/schema.hpp"
#include "plugin/target.hpp"

#include <array>

namespace mason::editor {

struct FileType {
    std::string id;         // "sbe"
    std::string name;       // "Stonebreak Entity"
    std::string extension;  // ".sbe"
    int order = 100;        // among the types in the project browser
    bool browse = true;     // whether that lists it
    std::string document = {};  // what an open one is called where that is not its name: "FX", an "FX document"
};

// How to find the models in a game's own container: a ZIP with a JSON manifest that names .omo models and .omanim clips.
// Strings that begin with '/' are JSON pointers into the manifest, others are names of entries.
struct ModelContainer {
    std::string id;  // the file type's
    std::string manifest = "manifest.json";
    std::string object_id, title;    // pointers
    std::vector<std::string> model;  // the first one that names an entry there is
    struct List {
        std::string list;              // pointer to an array; "" = none
        std::string name;               // a pointer into one of its elements, as these are:
        std::vector<std::string> model, clip;  // the first that names an entry there is
    };
    List variants, states;
};

struct TemplateModel {
    std::string name;
    std::string shape;                // "cube" .. ; or
    std::string asset;                // a container in the target's resources whose model is copied
};
struct ProjectTemplate {
    std::string id, name, description, category = "General", target;
    std::vector<std::pair<std::string, std::string>> facts;  // shown beside it
    std::vector<TemplateModel> models;
    std::string open;  // the model shown first
};

struct PreferencePage {
    std::string id, title;
    int order = 1000;
    std::string file;  // in the plugin settings folder
    Schema schema;
};

// A part of an asset container's manifest that a game understands.
struct AssetSection {
    std::string id, title, file_type;
    int order = 0;
    std::vector<std::string> pointers;  // where in the manifest: the first that is there
    Schema schema;
};

// A place in some frame: moved, turned in degrees about X, then Y, then Z, scaled.
struct HeldPlace {
    std::array<float, 3> position{}, rotation{}, scale{1, 1, 1};
};

// The items of a game that a character can hold, for previews. A grip is {socket, position, rotation, scale}: where the frame the
// game holds things in lies on a socket.
struct HeldItemSource {
    std::string id, title;
    std::string folder;             // of the target's: "sbo.item"
    HeldPlace frame;                // of an item's model, in the frame that is held
    std::vector<std::string> grip;  // pointers into an item's manifest: the first that is there
    // For an item without one: from a file in the resources, by the first rule that fits.
    std::string defaults_file;
    struct Default {
        std::vector<std::string> when;  // pointers into the item's manifest, one of which must be there; empty: always
        std::string grip;               // a pointer into the file
    };
    std::vector<Default> defaults;
};

struct MenuEntry {
    std::string id;
    std::string menu;  // "Tools"
    std::string command;
    int order = 0;
    bool separator = false;  // above it
    std::function<void()> draw = {};  // instead of a command: items of its own
};

// An entry of the Texture Editor's own "Tools" menu: exporting what is open there, say.
struct TextureAction {
    std::string id;
    std::string command;
    int order = 0;
    bool separator = false;      // above it
    bool needs_texture = true;   // it can be chosen only while a texture with a file is open
};

// A game's own container for FX: a ZIP of a JSON manifest and what an .omfx has besides its own. "Export FX" writes them, and
// those the game has are among the FX assets can use.
struct FxContainer {
    std::string id;
    std::string title;      // in the list of formats: "Stonebreak FX (.sbfx)"
    std::string name;       // of such a file: "Stonebreak FX"
    std::string extension;  // ".sbfx"
    std::string target;     // the game it belongs to; "" = any
    std::string folder;     // of the target's: "sbfx". Files are deployed there; "" = only exported
    bool self_contained = false;  // every picture must lie in it
    // Its fields in their order: a text, a number, true or false. A text that begins with '$' is one of these words:
    static constexpr std::string_view kWords[] = {"$id", "$objectId", "$author", "$format", "$formatVersion", "$checksum"};
    std::vector<std::pair<std::string, Value>> manifest;
};

// A game's own file for textures: a ZIP with a JSON manifest and an .omt in it. Everything that shows or measures textures reads the
// .omt; the Texture Editor edits it as a file beside the container.
struct TextureContainer {
    std::string id;
    std::string extension;                  // ".sbt"
    std::string texture = "texture.omt";    // the entry
    std::string manifest = "manifest.json";
    // Fields to bring up to date when another .omt is put in, by pointer: the SHA-256 of it, and the time.
    std::string checksum = {}, written = {};
};

// What the UI documents of a game run on, as far as an editor needs it: data in place of the game's code, and a script that paints what
// the game paints itself (uidoc/game_ui.hpp reads them).
struct UiHost {
    std::string id;
    std::string target;
    std::shared_ptr<const PluginSource> files;  // where the next three are: beside the manifest
    std::string host;     // JSON: contracts, data roots, actions and draw providers
    std::string widgets;  // JSON: those the game adds; "" = none
    std::string looks;    // Lua: surfaces, symbols, widgets and draw providers; "" = none
    std::string fixture;  // JSON in the game's resources: data for a preview
    std::string font;     // in the game's resources; "" = the editor's own
};

struct Contributions {
    Registry<Command> commands{"command"};
    Registry<MenuEntry> menu_entries{"menu entry"};
    Registry<FileType> file_types{"file type"};
    Registry<ModelContainer> containers{"model container"};
    Registry<GameTarget> targets{"game target"};
    Registry<ProjectTemplate> templates{"project template"};
    Registry<Theme> themes{"theme"};
    Registry<PreferencePage> preference_pages{"preference page"};
    Registry<AssetSection> asset_sections{"asset section"};
    Registry<HeldItemSource> held_items{"held item source"};
    Registry<TextureAction> texture_actions{"texture action"};
    Registry<FxContainer> fx_containers{"FX container"};
    Registry<TextureContainer> texture_containers{"texture container"};
    Registry<UiHost> ui_hosts{"UI host"};

    // By the extension; null for a file nobody knows.
    const FileType* type_of(const fs::path& file) const;
    // Open Mason's own file types, with the ids they have in the Java editor.
    void add_core_file_types();
    void remove_owner(std::string_view owner);
};

}  // namespace mason::editor
