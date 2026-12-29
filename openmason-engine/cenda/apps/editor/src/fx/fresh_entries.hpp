// The JSON a new entry of a system begins with, as the engine writes it.
#pragma once

#include "core/value.hpp"
#include "fx/names.hpp"

namespace mason::editor::fx {

Value fresh_binding(const omfx::System& s);  // of its first parameter
Value fresh_event(const std::string& emitter);
Value fresh_cue();
Value fresh_light();

}  // namespace mason::editor::fx
