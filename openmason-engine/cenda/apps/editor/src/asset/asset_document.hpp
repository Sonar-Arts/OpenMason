// An asset container that is open: a file, its AssetState and its undo history, without a window. The tools of agents (#9) are to edit through it too.
#pragma once

#include "asset/forms.hpp"
#include "asset/objects.hpp"
#include "core/document.hpp"
#include "fx/fx_catalog.hpp"

namespace mason::editor::asset {

class AssetDocument : public Document {
public:
    // Opens a file. Throws std::runtime_error.
    AssetDocument(const AssetContainer& c, const fs::path& file, Forms& forms, ObjectIndex& objects);

    const AssetContainer& container() const { return container_; }
    const AssetState& state() const { return *state_; }
    std::uint64_t revision() const { return revision_; }  // another one after each edit, undo and redo

    // One step to undo; none when nothing is another afterwards. Steps in a row with the same merge_key are one, until seal().
    void edit(const std::string& label, const std::string& merge_key, const std::function<void(AssetState&)>& change);
    void seal();

    // The FX its bindings are checked against as well; null: none is known.
    void know(std::shared_ptr<const fx::FxCatalog> catalog) { catalog_ = std::move(catalog); }
    // The first thing that keeps it from being saved.
    std::optional<Problem> problem() const;
    // Somebody else has its number (NumericIds): can be saved all the same.
    std::optional<ObjectIndex::Taken> conflict() const;

    std::string_view type() const override { return container_.id; }
    // As it was read while nothing was edited. Else written anew; a sprite whose mesh is missing or of another picture gets one. Throws
    // std::runtime_error with the text of problem().
    std::string bytes() const override;

    // What a save would write into the manifest, forms and all.
    Value manifest() const;
    // What the last bytes() could not do and wrote all the same: sprites without a mesh of their own. "" = nothing.
    const std::string& note() const { return note_; }

private:
    // With the forms in the manifest. strict: throws when a script fails to write what was edited.
    AssetState written(bool strict = false) const;

    const AssetContainer container_;
    Forms& forms_;
    ObjectIndex& objects_;
    std::string read_;
    std::shared_ptr<const AssetState> state_, original_;
    std::shared_ptr<const fx::FxCatalog> catalog_;
    std::uint64_t revision_ = 1;
    mutable std::string note_;
};

// The checks of its parts, also for the lines below each row. "" = nothing.
std::string state_problem(const AssetContainer& c, const AssetState& s, std::size_t row);
std::string variant_problem(const AssetState& s, std::size_t row);
std::string sound_problem(const AssetState& s, std::size_t row);
std::string character_problem(const AssetState& s);

// The embedded character: what it defines and whether it fits the model.
struct CharacterReport {
    std::string profile, unreadable;
    int roles = 0;
    float height = 0, eye_height = 0, width = 0, hip_height = 0;
    std::vector<std::string> sockets, errors, warnings;
};
CharacterReport check_character(const Blob& omchar, const Blob& omo);

}  // namespace mason::editor::asset
