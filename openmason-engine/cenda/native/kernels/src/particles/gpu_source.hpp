// A compiled effect handed to the kernel generator (mason/particle_gpu.h).
#pragma once

#include <string>

namespace mason::particles {

struct Compiled;

// The GLSL of one kernel of the effect's pool. Throws std::invalid_argument for what the GPU cannot run.
std::string kernel_source(const Compiled& effect, const char* kernel);
// Of the sort all pools share.
std::string merged_source(const char* kernel);

}  // namespace mason::particles
