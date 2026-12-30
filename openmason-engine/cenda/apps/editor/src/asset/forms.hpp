// The scripts a plugin draws asset sections with (AssetForms, docs/plugins.md "Asset forms"). A form is a table of functions over plain values:
//
//   mason.form("drops", {
//     load  = function(all, asset) return form end,          -- all: the object that holds the section's field
//     draw  = function(ui, form, asset) end,                  -- changes `form` and says so: ui.edit()
//     check = function(form, asset) return "why not" end,     -- nil: it can be saved
//     write = function(form, all, asset) end,                 -- changes `all`
//   })
//
// What is in a form is the document's (AssetState::forms), so undo has it too; a script keeps nothing of it. `asset` is {id, type, model, states,
// opened, exporting}. Sections without a form go by their schema: the form is the field itself.
//
// Agents do not draw. What they read and write of a game's objects is the plugin's too, for a file type as a whole:
//
//   mason.agent("sbo", {
//     manifest = function(read, now, asset) return manifest, {more = ..} end,  -- a file as a tool shows it; read: its manifest, now: as a save writes it
//     describe = function(now, read, asset) return document end,               -- the same for one that is open
//     patch    = function(patch, forms, asset) end,                            -- changes `forms`, by the id of their section
//     export   = function(params, asset) return manifest end,                  -- what a new one begins with
//   })
//
// Null is mason.null there. error("why", 0) refuses.
#pragma once

#include "asset/asset_state.hpp"
#include "asset/lua_script.hpp"

namespace mason::editor::asset {

class ObjectIndex;

// What a script draws with: Dear ImGui in the editor (app/asset/form_ui), nothing in a test. The names are those of plugins.md.
class FormUi {
public:
    virtual ~FormUi() = default;
    virtual Value call(std::string_view what, const std::vector<Value>& arguments) = 0;
};

class Forms {
public:
    // Throws std::runtime_error when a script does not load or a section names a form there is not.
    Forms(const Contributions& known, ObjectIndex& objects);
    ~Forms();

    // Of this file type and window, in their order.
    std::vector<const AssetSection*> sections(std::string_view file_type, bool exporting) const;

    // Whether its script has something to draw: some only read and write.
    bool draws(const AssetSection& section) const;

    // Every section's form from the manifest, into s.forms. One that fails is logged and has none.
    void load(const AssetContainer& c, AssetState& s, bool exporting = false);
    // And back into the manifest, all of them, as the Java editor did with each save. Returns those whose script failed: their data is as it was loaded.
    std::vector<const AssetSection*> write(const AssetContainer& c, AssetState& s, bool exporting = false);
    // "" = it can be saved.
    std::string check(const AssetContainer& c, const AssetSection& section, const AssetState& s, bool exporting = false);
    // Draws one that has a script. The changed form, when the script said it changed something. Throws std::runtime_error when the script fails (it is
    // logged); one that takes too long is not run again until a file is loaded.
    struct Edit {
        Value form;
        std::string label;  // of the step; "" = usual
    };
    std::optional<Edit> draw(const AssetContainer& c, const AssetSection& section, const AssetState& s, FormUi& ui, bool exporting = false);

    // For agents: what the file type's scripts say. Without such a function: nothing. Throws std::runtime_error with what a script refuses.
    bool tells(std::string_view file_type, std::string_view what) const;
    std::vector<Value> tell(const AssetContainer& c, std::string_view what, const std::vector<Value>& arguments, const AssetState& s, bool exporting = false);

    int opened = 0;  // the last number that load gave (AssetState::opened)

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mason::editor::asset
