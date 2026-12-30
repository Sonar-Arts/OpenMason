// An FX document played without a picture, on the engine's own runtime: what lives when and where, what the game is told, and what never
// shows. The same seed gives the same run.
#pragma once

#include "agent/tool.hpp"
#include "fx/player.hpp"

namespace mason::editor::agent {

struct FxRunOptions {
    float seconds = 3;
    std::array<double, 3> at{};
    std::optional<float> floor = 0.f;  // particles that collide land on it
    Value parameters = {};             // by name: a number, [x, y, z], "#RRGGBB[AA]" or [r, g, b, a]
    struct Raise {
        float time;
        std::string event;
    };
    std::vector<Raise> raises = {};
    std::optional<float> stop_at = {};
    float stop_fade = 0;
    int samples = 8;
    std::uint64_t seed = 1;

    // Of the arguments of fx_simulate and fx_capture. Throws Refusal.
    static FxRunOptions of(const Value& args, float usual_seconds);
};

struct FxRun {
    std::shared_ptr<mfx_system> particles;  // as they are at the end
    Value report;
};
FxRun run_fx(const fx::omfx::Document& d, const FxRunOptions& options);

double thousandths(double v);  // rounded to them, as reports have their numbers

}  // namespace mason::editor::agent
