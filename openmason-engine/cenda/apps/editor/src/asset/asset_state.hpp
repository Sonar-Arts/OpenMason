// What an asset container holds while it is edited (OpenMason #211): what is in the file (omformat/container.hpp), and the forms of its sections.
#pragma once

#include "omformat/container.hpp"
#include "plugin/contributions.hpp"

#include <map>
#include <string>

namespace mason::editor::asset {

using namespace cenda::omformat::container;

struct AssetState : Contents {
    std::map<std::string, Value> forms;  // what is in the form of each section, by its id (Forms::load)
    int opened = 0;  // another number for each file that was opened (Forms::load), so that a script can tell what it remembers about one
};

// Why it cannot be saved, and the tab where that is mended.
struct Problem {
    static constexpr const char *kMetadata = "core.metadata", *kStates = "core.states", *kVariants = "core.variants", *kSounds = "core.sounds", *kFx = "core.fx",
                                *kCharacter = "core.character";
    std::string tab;  // one of these, or a section's id
    std::string text;
};

}  // namespace mason::editor::asset
