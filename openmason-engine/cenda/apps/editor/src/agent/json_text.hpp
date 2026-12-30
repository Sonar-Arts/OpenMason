// JSON as it goes over the wire: on one line. write_json (core/value.hpp) is for files.
#pragma once

#include "core/value.hpp"

namespace mason::editor::agent {

std::string compact_json(const Value& value);
// A float as the number somebody would write: 0.1, not 0.10000000149011612.
Value exact(float number);
Value exact(std::span<const float> numbers);

}  // namespace mason::editor::agent
