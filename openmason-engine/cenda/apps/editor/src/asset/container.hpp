// Asset containers as files: what a plugin describes (AssetContainer in plugin/contributions.hpp), read into an AssetState and written from
// one. The Java editor's codecs (SBOParser, SBOSerializer, SBEParser, SBESerializer) for whatever has their shape: the manifest's fields in the
// same order, the same entries in the same order. Fields and entries nobody knows stay.
#pragma once

#include "asset/asset_state.hpp"
#include "core/instant.hpp"

#include <span>

namespace mason::editor::asset {

// Throws std::runtime_error, with the words of the Java parser. `forms` stay empty: whoever has the scripts fills them.
AssetState read_container(const AssetContainer& c, std::span<const std::byte> file, const std::string& name);
// Throws std::runtime_error. The forms are written into the manifest before (AssetDocument).
std::string write_container(const AssetContainer& c, const AssetState& s);
std::string write_manifest(const AssetContainer& c, const AssetState& s);  // that entry of it
// What its sounds are called in there, "" for one that is not embedded. They are named anew each time, by what they are for: "sounds/step_0.wav".
std::vector<std::string> sound_entries(const AssetContainer& c, const AssetState& s);
// FX bindings as a manifest has them. What cannot be read goes to `odd`, with the reason in the log.
std::vector<FxBinding> read_fx_bindings(const Value& list, Array* odd = nullptr);

std::string sha256(const std::string& bytes);  // lower-case hex

// What an animation clip says about itself.
struct ClipInfo {
    std::optional<std::string> name;
    float fps = 30, duration = 1;
    bool loop = true, says_loop = false;  // whether it says so itself
    std::vector<std::string> parts;  // it moves
};
ClipInfo clip_info(const std::string& omanim);  // the usual values where it cannot be read
// The ids of a model's parts and bones; empty when it cannot be read.
std::vector<std::string> part_ids(const std::string& omo);
// The parts a clip moves that a model does not have, "a, b"; "" = it fits.
std::string missing_parts(const std::vector<std::string>& wanted, const std::vector<std::string>& there);

// What stands where the target's folders are told apart (AssetContainer::folder_by).
std::string folder_part(const AssetContainer& c, const AssetState& s);

// "/a/b" of a manifest: the object that holds the last name, made when there is none; and that name.
Value& holder_of(Value& manifest, std::string_view pointer, std::string* last);

std::string trimmed(std::string_view text);  // as Java's String.trim
std::string human_bytes(std::size_t n);  // "512 B", "12.3 KB", "4.0 MB"
std::string shown(float v);              // a float as Java's JSON writer puts it
double as_written(float v);              // the number that reads the same again: 0.1f -> 0.1

}  // namespace mason::editor::asset
