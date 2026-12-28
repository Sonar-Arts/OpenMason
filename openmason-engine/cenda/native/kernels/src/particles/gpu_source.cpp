#include "gpu_source.hpp"

#include "particle_system.hpp"

#include "mason/particle_gpu.h"

#include <stdexcept>

namespace mason::particles {

namespace {

// An mpg_program and what it points to that a Program keeps in another form.
struct ProgramView {
    explicit ProgramView(const Program& p) {
        for (const std::vector<float>& c : p.curves) {
            curve_keys.insert(curve_keys.end(), c.begin(), c.end());
            curve_lengths.push_back(static_cast<int32_t>(c.size()));
        }
        view = {p.uniform_code.data(), p.lane_code.data(), p.constants.data(), curve_keys.data(), curve_lengths.data(),
                static_cast<int32_t>(p.uniform_code.size()), static_cast<int32_t>(p.lane_code.size()),
                static_cast<int32_t>(p.constants.size()), static_cast<int32_t>(p.curves.size()), p.uniform_registers,
                p.lane_registers};
    }
    std::vector<float> curve_keys;
    std::vector<int32_t> curve_lengths;
    mpg_program view;
};

std::string text(const char* source) {
    if (source == nullptr) throw std::invalid_argument(mpg_last_error());
    return source;
}

}  // namespace

std::string kernel_source(const Compiled& c, const char* kernel) {
    const omfx::Effect& e = c.source;
    const ProgramView update(c.programs.update);
    std::optional<ProgramView> spawn;
    if (c.programs.spawn) spawn.emplace(*c.programs.spawn);
    std::vector<int32_t> triggers, counts;
    std::vector<float> rates, inherits;
    for (const omfx::SubEmitter& s : e.sub_emitters) {
        triggers.push_back(static_cast<int32_t>(s.trigger));
        counts.push_back(s.count);
        rates.push_back(s.rate);
        inherits.push_back(s.inherit);
    }
    mpg_effect g{};
    g.name = e.name.c_str();
    g.color_t = c.color_t.data();
    g.color_rgba = c.color_rgba.data();
    g.size_t_keys = c.size_t_keys.empty() ? nullptr : c.size_t_keys.data();
    g.size_v = c.size_t_keys.empty() ? nullptr : c.size_v.data();
    g.sub_trigger = triggers.data();
    g.sub_count = counts.data();
    g.sub_rate = rates.data();
    g.sub_inherit = inherits.data();
    g.custom_defaults = c.programs.custom_defaults.data();
    g.update = &update.view;
    g.spawn = spawn ? &spawn->view : nullptr;
    g.color_count = static_cast<int32_t>(c.color_t.size());
    g.size_count = static_cast<int32_t>(c.size_t_keys.size());
    g.sub_emitters = static_cast<int32_t>(triggers.size());
    g.custom_count = static_cast<int32_t>(c.programs.custom_defaults.size());
    g.capacity = c.gpu_capacity;
    g.shape = static_cast<int32_t>(e.shape);
    g.radius = e.radius;
    std::copy(e.half.begin(), e.half.end(), g.half);
    g.direction[0] = c.direction.x;
    g.direction[1] = c.direction.y;
    g.direction[2] = c.direction.z;
    g.cos_spread = c.cos_spread;
    g.speed_min = e.speed.min;
    g.speed_span = c.speed_span;
    g.life_min = e.lifetime.min;
    g.life_span = c.life_span;
    g.start_size_min = e.start_size.min;
    g.start_size_span = c.start_span;
    g.end_size_min = e.end_size.min;
    g.end_size_span = c.end_span;
    g.rotation_min = c.rot_min;
    g.rotation_span = c.rot_span;
    g.spin_min = c.spin_min;
    g.spin_span = c.spin_span;
    g.color_jitter = e.color_jitter;
    g.fade_in = e.fade_in;
    g.fade_out = e.fade_out;
    g.inv_fade_in = c.inv_fade_in;
    g.inv_fade_out = c.inv_fade_out;
    g.additive = e.additive;
    g.softness = e.softness;
    g.stretch = e.stretch;
    g.stretched = c.stretched ? 1 : 0;
    g.flags = (e.emissive ? MFX_FLAG_EMISSIVE : 0) | (static_cast<int32_t>(e.orientation) << MFX_ORIENTATION_SHIFT);
    g.textured = c.textured ? 1 : 0;
    g.animate = c.animate ? 1 : 0;
    g.frame_count = static_cast<int32_t>(c.frames.size());
    g.first_frame = c.frames[0];
    g.collides = e.collides ? 1 : 0;
    g.bounce = e.bounce;
    g.friction = e.friction;
    g.collision_step = kCollisionStep;
    g.impact_speed = kImpactSpeed;
    return text(mpg_source(&g, kernel));
}

std::string merged_source(const char* kernel) { return text(mpg_merged_source(kernel)); }

}  // namespace mason::particles
