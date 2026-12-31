// What the C++ helpers over the engine's C headers throw. Header only; for games and tools, the engine itself uses none of it.
#pragma once

#include <stdexcept>

namespace mason::host {

struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

}  // namespace mason::host
