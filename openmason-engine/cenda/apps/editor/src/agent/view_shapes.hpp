// The shapes viewport_debug_draw marks places with.
#pragma once

#include "agent/tool.hpp"

#include "mason/debug_draw.h"

namespace mason::editor::agent {

using Mark = std::function<void(mdd_buffer*)>;
// All of them are read before any is drawn: a bad one adds nothing. Throws Refusal.
std::vector<Mark> marks_from(const Value& shapes);

}  // namespace mason::editor::agent
