// The parts of the volumetrics pass (cx_volume_*, include/cenda/render.h; OpenMason #112) that
// need no GL context, so ctest covers them: splicing the host's GLSL into the engine's stages,
// the light volume's addressing, and the schedule that spreads its bake over frames.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cenda::render::volume {

inline constexpr int kMaxCascades = 2;
inline constexpr int kMaxLights = 2;
// The light volume's channels: light 0, the sky, light 1 (r, g, b of a texel).
inline constexpr int kChannels = 3;
inline constexpr int kChannelLight0 = 0;
inline constexpr int kChannelSky = 1;
inline constexpr int kChannelLight1 = 2;

// Replaces the whole line that holds `marker` with `text` (a newline is added when `text` lacks
// one). False when the source has no such line.
bool splice(std::string& source, const char* marker, const char* text);

// A stage with `defines` at its "// @volume-defines" line (optional in the stage) and `module`
// at `marker` (required). Empty on failure, with `error` saying which marker is missing.
std::string assemble(const char* stage, const char* stage_name, const char* defines, const char* marker,
                     const char* module, std::string& error);

// `origin` modulo `span`, in [0, span): what turns a render-space coordinate into a cascade's
// own, whose texels are anchored to the world.
float grid_offset(int64_t origin, double span);

// `dir` with its slope held at least `min_slope` from level (the sign of dir.y kept; a level
// direction counts as climbing), unit length again.
void limit_slope(const float dir[3], float min_slope, float out[3]);

// Samples one layer-to-layer segment toward a light needs: its run over the ground in texels,
// rounded up, 1 .. max_steps.
int bake_steps(float layer_height, const float dir[3], float texel, int max_steps);

// One pass of the bake: a layer of a cascade, and which channels it computes.
struct BakeJob {
    int cascade = 0;
    int layer = 0;
    bool channel[kChannels] = {false, false, false};
};

// Spreads the light volume's bake over frames. Channels are swept layer by layer away from
// their light: those whose light is above (and the sky) from the top layer down, the others
// from the bottom up, each group in one pass per layer. A frame bakes as many layers as its
// budget pays for, finest cascade first in share; a group whose light has just appeared,
// changed side or jumped is swept whole at once.
class LightSchedule {
public:
    // Forgets everything: the next plan sweeps every group whole.
    void configure(int cascades, const int layers[kMaxCascades], const int texels[kMaxCascades]);

    // The passes to run this frame, in order. `dirs` are the slope-limited directions toward
    // the lights, `steps[c][i]` the samples a segment toward light i needs in cascade c.
    std::vector<BakeJob> plan(const float dirs[kMaxLights][3], int light_count, bool rebuild, int budget,
                              const int steps[kMaxCascades][kMaxLights]);

    // Layers one whole sweep of everything takes (for tests and sizing a budget).
    int layers_total() const;

private:
    struct Group {
        int cursor = -1;      // the next layer to bake; -1 = the sweep starts over
        double credit = 0.0;
    };
    int cascades_ = 0;
    int layers_[kMaxCascades] = {0, 0};
    int texels_[kMaxCascades] = {0, 0};
    Group groups_[kMaxCascades][2];        // [cascade][0 = from the top down, 1 = from the bottom up]
    int side_[kMaxLights] = {0, 0};        // the group each light was last in; -1 = it was off
    float last_dir_[kMaxLights][3] = {{0, 0, 0}, {0, 0, 0}};
    bool primed_ = false;
};

}  // namespace cenda::render::volume
