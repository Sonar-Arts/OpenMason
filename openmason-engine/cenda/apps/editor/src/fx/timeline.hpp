// When the emitters of a system run, as the bars of their tracks, and which of them a preview lets run. The engine's own schedule
// (mason/particles.h): cycle k begins at delay + k * (duration + interval), bursts there and emits for `duration`.
#pragma once

#include "fx/names.hpp"

#include <set>
#include <vector>

namespace mason::editor::fx {

struct Cycle {
    int index = 0;
    double start = 0, end = 0;  // seconds; the same for one that only bursts
    bool burst = false;
    bool operator==(const Cycle&) const = default;
};

// Those that begin before `horizon`, 256 at most. What goes on for ever ends there.
std::vector<Cycle> cycles_of(const omfx::Emitter& e, double horizon);
// When the last cycle of the system ends; infinity when an emitter runs until it is stopped.
double length_of(const omfx::System& s);

// The system with some emitters silent: those muted, or while any is soloed all that are not. They keep their time and stay what
// events spawn into. Names that are not there count for nothing.
omfx::System filtered(const omfx::System& s, const std::set<std::string>& muted, const std::set<std::string>& soloed);

}  // namespace mason::editor::fx
