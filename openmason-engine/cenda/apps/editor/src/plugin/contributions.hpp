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
    // Where one goes that an agent writes and names no folder for. Without a root agents write none, but for Open Mason's own (agent/write_sandbox.hpp).
    struct Save {
        std::string root, folder, name;  // "project", "target", "exports"; a folder there, or in the target a key of its folders; of a file without a name
    } save = {};
};

// How to find the models in a game's own container: a ZIP with a JSON manifest that names .omo models and .omanim clips.
// Strings that begin with '/' are JSON pointers into the manifest, others are names of entries.
struct ModelContainer {
    std::string id;  // the file type's
    std::string manifest = "manifest.json";
    std::string object_id, title;    // pointers
    std::vector<std::string> model;  // the first one that names an entry there is
    std::vector<std::string> character;  // the same for an .omchar, whose roles its clips may address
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
    std::vector<std::string> pointers;  // where in the manifest: the first that is there; written to the last
    Schema schema;
    std::string form = {};    // the name of a form (AssetForms) that draws it; "" = the editor draws it from the schema
    bool metadata = false;    // on the "Metadata" tab instead of one of its own
    bool in_editor = true, in_export = false;  // the windows it is in
};

// A game's asset container that can be made, opened and edited: a ZIP of a JSON manifest and what it names. src/asset reads and writes
// it, src/app/asset has its windows. What Java's editors for SBO and SBE did, told apart by what is described here.
struct AssetContainer {
    std::string id;    // the file type's
    std::string name;  // "SBO": in titles and menus
    std::string noun = "Object";  // "Object ID", "Object Name"
    std::string manifest = "manifest.json";
    std::string model, texture;   // entries for what it is about, an .omo or an .omt; with both described a file has one of them
    std::string mesh;             // of a texture: the entry with the model made of its picture; "" = none
    std::string character;        // the entry for a character definition; "" = none
    std::string sounds;           // the folder of its embedded sounds; "" = none

    // Its fields in their order. A text that begins with '$' is one of the words below, with '?' at its end left out when there is
    // nothing (else it is null); {"keep": x} is whatever stands there, x at first; anything else always says the same.
    using Fields = std::vector<std::pair<std::string, Value>>;
    Fields fields;
    static constexpr std::string_view kWords[] = {"$id", "$name", "$type", "$pack", "$author", "$description", "$created", "$checksum", "$model",
                                                  "$texture", "$mesh", "$meshChecksum", "$states", "$defaultState", "$variants", "$sounds", "$fx", "$character"};
    struct Rows {
        std::string folder;  // "states/": each has one below it, by its name
        std::string model, texture, mesh, clip;  // the names of its entries there
        Fields fields;       // of an element, with words of its own
        bool choose_loop = false;  // whether a clip repeats is said here; else the clip says it
        bool there() const { return !fields.empty(); }
        // "$file": each has what it is about for itself, and the default one's is the container's. Else "$model": it may replace the model.
        bool own() const;
    };
    static constexpr std::string_view kRowWords[] = {"$name", "$file", "$isModel", "$checksum", "$mesh", "$meshChecksum", "$model", "$clip"};
    Rows states, variants;

    // Fields that older files have at the top: read as if they were in this object, and moved into it with an edit, in this order.
    std::string gather_into;            // a pointer: "/extensions/mygame:data"
    std::vector<std::string> gathered;

    struct Type {
        std::string id, title;
        bool needs_model = false;
    };
    std::vector<Type> types;     // what "$type" can be; empty = it has none
    std::string texture_type;    // of an export of a texture at first
    std::string folder_by;       // a pointer: the part of the target's folder key ("sbo" + "." + what stands there)
    std::string open_in;         // the subtype whose folder the dialogs for a file begin in
    std::string file_name = "object";     // of a new one without a name
    std::string example_id, example_name;  // "oak_planks", "Oak Planks": shown in empty fields
    std::string id_list;         // "entities": a button beside the id lists those of the game, called so; "" = none
    // Where the tabs that are the editor's own stand among the sections; below 0: there is none. "Metadata" has 0.
    int states_tab = -1, variants_tab = -1, sounds_tab = -1, fx_tab = -1, character_tab = -1;
    // Places in "Tools", and in that of the Texture Editor; below 0: no entry.
    int export_order = -1, editor_order = -1, texture_export_order = -1, texture_editor_order = -1;
};

// Numbers a game gives its objects, unique among those of one type.
struct NumericIds {
    std::string id, title;       // "Blocks"
    std::string file_type, type;  // of the objects: "sbo", "block"
    std::string folder;          // of the target's: "sbo.block"; the files right in it count
    bool textures_only = false;  // only files about a texture, and of that type
    std::vector<std::string> number;  // pointers into a manifest: the first that is there
    int first = 1;               // where new ones begin
    struct Reserved {
        int number = 0;
        std::string object, name;
    };
    std::vector<Reserved> reserved;  // held by something that has no file
    std::string warning;             // what comes of one that two have, for the question before saving; "" = the editor's words
};

// Sets of objects: an object names those it is in, and where a game asks for an object it also takes a set, by its name after the prefix.
struct ObjectGroups {
    std::string id;
    std::string title;   // "Dictionaries"
    std::string label;   // of one, short: "dict"
    std::string prefix;  // "#"
    std::vector<std::string> pointers;  // to a list of names, in a manifest: the first that is there
};

// Scripts that draw asset sections a schema cannot (asset/forms.hpp). They run together, in this order.
struct AssetForms {
    std::string id;
    std::vector<std::pair<std::string, std::string>> scripts;  // file and text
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
    bool fit = false;               // before that: its middle on the origin, its longest side 1
    std::vector<std::string> grip;  // pointers into an item's manifest: the first that is there
    // For an item without one: from a file in the resources, by the first rule that fits.
    std::string defaults_file;
    struct Default {
        std::vector<std::string> when;  // pointers into the item's manifest, one of which must be there; empty: always
        std::vector<std::pair<std::string, std::string>> is;  // and what such pointers must all say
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

// A tool for agents (src/agent). What it does is an operation the editor has for the asset containers of any game (agent/asset_tools.hpp), or a function
// of the plugin's logic: mason.tool(name, function(arguments) .. end).
struct AgentTool {
    std::string name, description;
    Value schema;           // of its arguments, JSON Schema
    std::string operation;  // one of these; "" = the plugin's own function
    static constexpr std::string_view kAboutAll[] = {"list", "manifest", "mesh_summary", "face_data", "texture_describe", "texture_export", "check_winding", "open"};
    static constexpr std::string_view kAboutOne[] = {"export", "draft_open", "draft_get", "draft_set", "draft_save", "item_mesh"};
    std::vector<std::string> file_types;  // the containers it is about, in the order they count; one alone for the second kind
    std::string type;                     // "item_mesh": the objects it is about, by their type
    std::function<Value(const Value& arguments)> run;  // of a function
};
struct AgentTools {
    std::string id, summary;
    std::vector<AgentTool> tools;
};

// What agents can read (agent/guide.hpp): a topic of describe_api, or a pack of knowledge.
struct AgentPage {
    std::string id, text;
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
    Registry<AssetContainer> asset_containers{"asset container"};
    Registry<NumericIds> numeric_ids{"set of numeric ids"};
    Registry<ObjectGroups> object_groups{"kind of object group"};
    Registry<AssetForms> asset_forms{"set of asset forms"};
    Registry<AgentTools> agent_tools{"group of tools"};
    Registry<AgentPage> guides{"guide"};
    Registry<AgentPage> knowledge{"pack of knowledge"};

    // By the extension; null for a file nobody knows.
    const FileType* type_of(const fs::path& file) const;
    // Open Mason's own file types, with the ids they have in the Java editor.
    void add_core_file_types();
    void remove_owner(std::string_view owner);
};

}  // namespace mason::editor
