// The fields agents give for an asset of a game, read as the Java editor read them: a number may be a text, what is of another kind counts as left out.
#pragma once

#include "agent/args.hpp"
#include "agent/asset_tools.hpp"
#include "asset/asset_state.hpp"

namespace mason::editor::agent {

std::string field_text(const Value& v, std::string_view key, std::string_view usual);  // without the space around it; a blank one is left out
double field_number(const Value& v, std::string_view key, double usual);
bool field_flag(const Value& v, std::string_view key, bool usual);

// The type of that name. One nobody knows is "other", where there is such a type.
std::string type_named(const AssetContainer& c, const std::string& name);

// The sounds of an open asset as a patch gives them: a file it embeds already ("filename"), or one of the game ("resource"). Throws Refusal.
std::vector<asset::Sound> patched_sounds(const AssetContainer& c, const asset::AssetState& s, const Value& list);
// Of a new one: a file ("file"), or one of the game.
std::vector<asset::Sound> new_sounds(const FileWriter& files, const Value& list);

// "gameProperties.numericId", for "/gameProperties/numericId".
std::string number_field(const NumericIds& n);

// What came of writing: {<verb>: true, status, path, ..}.
Fields outcome(const WriteOutcome& o, std::string_view verb);

}  // namespace mason::editor::agent
