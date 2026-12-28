// The engine's own effects and FX systems. Sizes assume one world unit is about a block (1 m).
#pragma once

#include "omformat/omfx.hpp"

#include <vector>

namespace mason::particles {

namespace omfx = cenda::omformat::omfx;

// What sub-emitters spawn before what spawns it.
const std::vector<omfx::Effect>& effect_presets();
const std::vector<omfx::Document>& system_presets();

}  // namespace mason::particles
