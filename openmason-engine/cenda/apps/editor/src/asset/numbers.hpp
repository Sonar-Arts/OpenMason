// The number a file has among the objects of its type, and who has it already.
#pragma once

#include "asset/objects.hpp"

namespace mason::editor::asset {

// written: with the forms in its manifest.
std::optional<ObjectIndex::Taken> holder_of_number(const AssetContainer& c, const AssetState& written, ObjectIndex& objects);

}  // namespace mason::editor::asset
