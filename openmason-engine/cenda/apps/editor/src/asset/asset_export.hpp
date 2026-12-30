// A new asset container of a model or a texture: what the "Export" windows ask for, the checks, and the file. The Java editor's
// SBOExportWindow, SBEExportWindow and SBTExportWindow with their ExportParameters, without a window.
#pragma once

#include "asset/forms.hpp"
#include "asset/objects.hpp"

namespace mason::editor::asset {

struct AssetExport {
    struct Row {
        std::string name, file, clip;  // paths
        Loop loop = Loop::clip;
    };
    const AssetContainer* container = nullptr;
    bool model = true;   // of a model, else of a texture
    std::string source;  // the .omo or .omt; "" = it is not saved yet
    AssetState form;     // id, name, type, pack, author, description, and the sections' forms
    bool with_states = false;
    std::vector<Row> states, variants;
    int default_state = 0;

    // Empty but for what the source's name gives. qualify: "oak" -> "mygame:oak".
    static AssetExport of(const AssetContainer& c, bool model, const std::string& source, const std::string& source_name, const GameTarget* target, Forms& forms);
    void enable_states(bool on);  // the source is the first, beside an empty one

    bool possible() const { return (container->states.there() && container->states.own() && with_states) || !source.empty(); }
    std::string subtype(Forms& forms) const;  // for the target's folder
    // None: it can be written. A problem without a tab is no field's: the window stays where it is.
    std::optional<Problem> problem(Forms& forms) const;
    std::optional<Problem> section_problem(Forms& forms) const;  // the first part of it: what the sections say
    // Somebody else has its number: can be written all the same.
    std::optional<ObjectIndex::Taken> conflict(Forms& forms, ObjectIndex& objects) const;
    // Throws std::runtime_error, saying why.
    std::string bytes(Forms& forms) const;

    std::string clips_problem() const;  // that move parts their model does not have; "" = none

private:
    bool uses_states() const;                // where they have content of their own only when that is switched on
    // The form with the rows' names, and with the sections in the manifest. strict: throws when a script fails to write one.
    AssetState settled(Forms& forms, bool strict = false) const;
    std::string states_problem() const;
    std::string variants_problem() const;
};

std::string qualified(const GameTarget* target, const std::string& name);                         // "oak_planks" -> "mygame:oak_planks"
std::string file_name_for(const GameTarget* target, const std::string& name, const AssetContainer& c);  // "SB_Oak_Planks.sbo"

}  // namespace mason::editor::asset
