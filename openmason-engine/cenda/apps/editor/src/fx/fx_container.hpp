// A game's own container for FX, as its plugin describes it (FxContainer in plugin/contributions.hpp), written and read by the
// engine's codec (omformat/omfx_container.hpp), which the game reads its FX with too.
#pragma once

#include "fx/names.hpp"
#include "omformat/omfx_container.hpp"
#include "plugin/contributions.hpp"

namespace mason::editor::fx {

using omfx::object_id;
using ShippedFx = omfx::ContainedFx;

// Both throw, saying why. name_space: the game's.
omfx::Bytes write_container(const FxContainer& c, const omfx::Document& document, const std::string& name_space);
ShippedFx read_container(const FxContainer& c, std::span<const std::byte> file);

}  // namespace mason::editor::fx
