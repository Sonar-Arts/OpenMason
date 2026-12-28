// An effect's graph compiled into programs: float instructions over registers, which the CPU runs a chunk of particles
// at a time (particle_system.cpp) and the kernel generator turns into GLSL (particle_gpu.cpp).
#pragma once

#include "mason/particle_gpu.h"
#include "omformat/omfx.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mason::particles {

namespace omfx = cenda::omformat::omfx;

// What LOAD and STORE name; a graph's own attributes follow.
enum Column : int32_t {
    kPx, kPy, kPz, kVx, kVy, kVz, kAge, kInvLife, kRot, kSpin, kSize0, kSize1, kBuiltinColumns
};
static_assert(kBuiltinColumns == MPG_COLUMNS);

struct Program {
    omfx::Stage stage = omfx::Stage::particle_update;
    std::vector<int32_t> uniform_code;  // once a run: what is the same for every particle
    std::vector<int32_t> lane_code;     // over the particles
    std::vector<float> constants;
    std::vector<std::vector<float>> curves;  // t0, v0, t1, v1, ...
    int32_t uniform_registers = 1;
    int32_t lane_registers = 0;
    bool operator==(const Program&) const = default;
};

struct Programs {
    std::optional<Program> spawn;    // none: only the built-in `initialize`
    Program update;
    std::optional<Program> emitter;  // none: the effect's rate
    std::vector<std::string> custom_names;  // "heat", "swirl.x": the attributes something reads
    std::vector<float> custom_defaults;
};

// Throws std::invalid_argument for a graph that cannot run.
//
// Built-in modules become operators like any other, a stage's modules run in one pass, what nothing reads is left out,
// constants fold, and what is the same for every particle moves out of the loop. Float expressions keep the order the
// graph spells.
Programs compile(const omfx::Effect& effect);

// One instruction a line.
std::string disassemble(const Program& program);
int32_t instruction_count(const std::vector<int32_t>& code);

// Single operations, for folding and for the VM alike.
float unary(int32_t op, float a);
float binary(int32_t op, float a, float b);
float curve(const std::vector<float>& keys, float t);

}  // namespace mason::particles
