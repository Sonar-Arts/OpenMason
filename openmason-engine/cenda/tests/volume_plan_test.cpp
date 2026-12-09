// The volumetrics pass without GL (native/kernels/src/render/volume_plan.hpp, OpenMason #112):
// splicing the host's module into the engine's stages, the light volume's world-anchored
// addressing, and the schedule that spreads its bake over frames. Linked against the plan's
// object file directly (its functions are internal to the library). Plain CHECKs.

#include "render/volume_plan.hpp"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vol = cenda::render::volume;

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

void test_splice() {
    std::string s = "a\n  // @volume-module  \nb\n";
    CHECK(vol::splice(s, "// @volume-module", "float x;"));
    CHECK(s == "a\nfloat x;\nb\n");
    // The marker's whole line goes, wherever the marker sits in it, and at the end of the text.
    s = "#version 330 core\n// @volume-entry";
    CHECK(vol::splice(s, "// @volume-entry", "e();\n"));
    CHECK(s == "#version 330 core\ne();\n");
    s = "nothing here\n";
    CHECK(!vol::splice(s, "// @volume-module", "x"));
    CHECK(s == "nothing here\n");
    // Null text removes the line.
    s = "a\n// @volume-defines\nb\n";
    CHECK(vol::splice(s, "// @volume-defines", nullptr));
    CHECK(s == "a\nb\n");
}

void test_assemble() {
    std::string error;
    const char* stage = "#version 330 core\n// @volume-defines\nuniform int u;\n// @volume-module\nvoid main() {}\n";
    std::string out = vol::assemble(stage, "the march stage", "#define FAST 1", "// @volume-module", "int m;", error);
    CHECK(out == "#version 330 core\n#define FAST 1\nuniform int u;\nint m;\nvoid main() {}\n");
    // The defines must land before the module: a module switches on them.
    CHECK(out.find("#define FAST") < out.find("int m;"));
    // No defines line is fine; no module line is not.
    out = vol::assemble("#version 330 core\n// @volume-module\n", "s", "#define X", "// @volume-module", "m;", error);
    CHECK(out == "#version 330 core\nm;\n");
    out = vol::assemble("#version 330 core\n", "the light bake stage", nullptr, "// @volume-module", "m;", error);
    CHECK(out.empty());
    CHECK(error.find("the light bake stage") != std::string::npos);
    CHECK(error.find("@volume-module") != std::string::npos);
}

void test_grid_offset() {
    const double span = 2048.0;
    CHECK(vol::grid_offset(0, span) == 0.0f);
    CHECK(vol::grid_offset(100, span) == 100.0f);
    CHECK(vol::grid_offset(-100, span) == 1948.0f);
    CHECK(vol::grid_offset(2048 * 7 + 5, span) == 5.0f);
    // A world point's cascade coordinate must not depend on the origin it is measured from:
    // (world - origin) + offset(origin) is the same residue for any origin, far from zero too.
    const int64_t world = (int64_t{1} << 41) + 12345;
    const int64_t origins[] = {world - 10, world - 5000, world + 300, world - (int64_t{1} << 20)};
    double first = -1.0;
    for (int64_t origin : origins) {
        double render = static_cast<double>(world - origin);
        double cell = std::fmod(render + static_cast<double>(vol::grid_offset(origin, span)), span);
        if (cell < 0.0) cell += span;
        if (first < 0.0) first = cell;
        CHECK(std::fabs(cell - first) < 1e-3);
    }
    // Spans that are not powers of two (48-block texels) too.
    CHECK(vol::grid_offset(-1, 12288.0) == 12287.0f);
}

void test_limit_slope() {
    float out[3];
    const float up[3] = {0.0f, 1.0f, 0.0f};
    vol::limit_slope(up, 0.05f, out);
    CHECK(out[0] == 0.0f && out[1] == 1.0f && out[2] == 0.0f);
    // A grazing light is lifted to the limit and stays unit, on its own side of level.
    const float low[3] = {0.9999f, 0.01f, 0.0f};
    vol::limit_slope(low, 0.05f, out);
    CHECK(std::fabs(std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]) - 1.0f) < 1e-5f);
    CHECK(out[1] > 0.049f && out[1] < 0.051f);
    const float below[3] = {0.9999f, -0.01f, 0.0f};
    vol::limit_slope(below, 0.05f, out);
    CHECK(out[1] < -0.049f && out[1] > -0.051f);
    const float level[3] = {1.0f, 0.0f, 0.0f};
    vol::limit_slope(level, 0.05f, out);
    CHECK(out[1] > 0.0f);
}

void test_bake_steps() {
    const float up[3] = {0.0f, 1.0f, 0.0f};
    CHECK(vol::bake_steps(4.0f, up, 8.0f, 8) == 1);
    // 45 degrees: a 4-block layer runs 4 blocks over the ground, half an 8-block texel.
    const float diagonal[3] = {0.70710678f, 0.70710678f, 0.0f};
    CHECK(vol::bake_steps(4.0f, diagonal, 8.0f, 8) == 1);
    // Slope 0.05: 3.9 / 0.05 = 78 blocks, 10 texels begun; capped.
    float low[3];
    const float grazing[3] = {1.0f, 0.0f, 0.0f};
    vol::limit_slope(grazing, 0.05f, low);
    CHECK(vol::bake_steps(4.0f, low, 8.0f, 8) == 8);
    CHECK(vol::bake_steps(3.9f, low, 8.0f, 16) == 10);
    // The coarse cascade needs fewer.
    CHECK(vol::bake_steps(4.0f, low, 48.0f, 8) == 2);
}

struct Sweep {
    vol::LightSchedule schedule;
    int layers[2] = {8, 4};
    int texels[2] = {16, 16};
    int steps[2][2] = {{1, 1}, {1, 1}};
    Sweep() { schedule.configure(2, layers, texels); }
};

void test_schedule_first_frame_is_whole() {
    Sweep s;
    const float dirs[2][3] = {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    std::vector<vol::BakeJob> jobs = s.schedule.plan(dirs, 1, false, 1, s.steps);
    // Every layer of both cascades, each cascade from the top layer down (away from the light),
    // light 0 and the sky together, light 1 never.
    CHECK(jobs.size() == 12);
    CHECK(s.schedule.layers_total() == 12);
    int expect = 7;
    for (size_t i = 0; i < 8 && i < jobs.size(); i++) {
        CHECK(jobs[i].cascade == 0 && jobs[i].layer == expect--);
        CHECK(jobs[i].channel[vol::kChannelLight0] && jobs[i].channel[vol::kChannelSky]);
        CHECK(!jobs[i].channel[vol::kChannelLight1]);
    }
    expect = 3;
    for (size_t i = 8; i < jobs.size(); i++) CHECK(jobs[i].cascade == 1 && jobs[i].layer == expect--);
}

void test_schedule_amortises() {
    Sweep s;
    const float dirs[2][3] = {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    s.schedule.plan(dirs, 1, false, 1, s.steps);
    // A layer of cascade 0 costs 16 * 16 * (1 light sample + 1 sky sample) = 512. A budget whose
    // near share (65%) pays for exactly one a frame bakes one a frame, in order, and wraps.
    const int budget = static_cast<int>(std::ceil(512.0 / 0.65));
    std::vector<int> near_layers;
    int far_layers = 0;
    for (int frame = 0; frame < 16; frame++) {
        for (const vol::BakeJob& job : s.schedule.plan(dirs, 1, false, budget, s.steps)) {
            if (job.cascade == 0) {
                near_layers.push_back(job.layer);
            } else {
                far_layers++;
            }
        }
    }
    CHECK(near_layers.size() == 16);
    for (size_t i = 0; i < near_layers.size(); i++) CHECK(near_layers[i] == 7 - static_cast<int>(i % 8));
    // The far cascade gets the rest: slower, but it keeps moving.
    CHECK(far_layers >= 6 && far_layers <= 10);

    // A budget too small for a layer a frame still gets there: credit carries over.
    Sweep slow;
    slow.schedule.plan(dirs, 1, false, 1, slow.steps);
    int baked = 0;
    for (int frame = 0; frame < 40; frame++) {
        baked += static_cast<int>(slow.schedule.plan(dirs, 1, false, budget / 4, slow.steps).size());
    }
    CHECK(baked >= 12 && baked <= 16);

    // A huge budget bakes at most one whole sweep a frame.
    Sweep fast;
    fast.schedule.plan(dirs, 1, false, 1, fast.steps);
    CHECK(fast.schedule.plan(dirs, 1, false, 1 << 30, fast.steps).size() == 12);
}

void test_schedule_slope_costs_more() {
    // A low light needs more samples per segment, so the same budget bakes fewer layers.
    Sweep s;
    const float dirs[2][3] = {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    s.schedule.plan(dirs, 1, false, 1, s.steps);
    s.steps[0][0] = 7;  // (7 + 1) * 256 = 2048 a layer, four times as much
    const int budget = static_cast<int>(std::ceil(512.0 / 0.65));
    int near_layers = 0;
    for (int frame = 0; frame < 16; frame++) {
        for (const vol::BakeJob& job : s.schedule.plan(dirs, 1, false, budget, s.steps)) {
            if (job.cascade == 0) near_layers++;
        }
    }
    CHECK(near_layers == 4);
}

void test_schedule_light_from_below() {
    Sweep s;
    // The light under the horizon lights the slab from below: its sweep runs bottom up, in its
    // own passes, while the sky's still runs top down.
    const float dirs[2][3] = {{0.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    std::vector<vol::BakeJob> jobs = s.schedule.plan(dirs, 1, false, 1, s.steps);
    CHECK(jobs.size() == 24);
    int sky = 7, light = 0;
    for (const vol::BakeJob& job : jobs) {
        if (job.cascade != 0) continue;
        if (job.channel[vol::kChannelSky]) {
            CHECK(!job.channel[vol::kChannelLight0]);
            CHECK(job.layer == sky--);
        } else {
            CHECK(job.channel[vol::kChannelLight0]);
            CHECK(job.layer == light++);
        }
    }
    CHECK(sky == -1 && light == 8);
}

void test_schedule_two_lights() {
    Sweep s;
    // One above, one below (a host cross-fading a flat deck's light as the sun sets): each in
    // the pass of its side.
    const float dirs[2][3] = {{0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}};
    for (const vol::BakeJob& job : s.schedule.plan(dirs, 2, false, 1, s.steps)) {
        CHECK(job.channel[vol::kChannelLight0] == job.channel[vol::kChannelSky]);
        CHECK(job.channel[vol::kChannelLight1] != job.channel[vol::kChannelSky]);
    }
    // Both above: one pass a layer bakes all three channels.
    Sweep both;
    const float above[2][3] = {{0.0f, 1.0f, 0.0f}, {0.6f, 0.8f, 0.0f}};
    std::vector<vol::BakeJob> jobs = both.schedule.plan(above, 2, false, 1, both.steps);
    CHECK(jobs.size() == 12);
    for (const vol::BakeJob& job : jobs) CHECK(job.channel[0] && job.channel[1] && job.channel[2]);
}

void test_schedule_resweeps_on_change() {
    Sweep s;
    const float noon[2][3] = {{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    s.schedule.plan(noon, 1, false, 1, s.steps);
    // The light's own motion (a tenth of a degree a frame) is amortised...
    const float drift[2][3] = {{0.0017453f, 0.9999985f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    CHECK(s.schedule.plan(drift, 1, false, 1, s.steps).empty());
    // ...a jump (a set clock) sweeps its side whole at once...
    const float jumped[2][3] = {{0.5f, 0.8660254f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    CHECK(s.schedule.plan(jumped, 1, false, 1, s.steps).size() == 12);
    CHECK(s.schedule.plan(jumped, 1, false, 1, s.steps).empty());
    // ...so does the light changing side, and a second light appearing, and a rebuild...
    const float set[2][3] = {{0.5f, -0.8660254f, 0.0f}, {0.0f, 1.0f, 0.0f}};
    CHECK(s.schedule.plan(set, 1, false, 1, s.steps).size() == 12);
    const float pair[2][3] = {{0.5f, -0.8660254f, 0.0f}, {0.5f, 0.8660254f, 0.0f}};
    CHECK(s.schedule.plan(pair, 2, false, 1, s.steps).size() == 12);
    CHECK(s.schedule.plan(pair, 2, true, 1, s.steps).size() == 24);
    // ...and configure forgets everything.
    s.schedule.configure(2, s.layers, s.texels);
    CHECK(s.schedule.plan(noon, 1, false, 1, s.steps).size() == 12);
}

}  // namespace

int main() {
    test_splice();
    test_assemble();
    test_grid_offset();
    test_limit_slope();
    test_bake_steps();
    test_schedule_first_frame_is_whole();
    test_schedule_amortises();
    test_schedule_slope_costs_more();
    test_schedule_light_from_below();
    test_schedule_two_lights();
    test_schedule_resweeps_on_change();
    if (failures != 0) {
        std::fprintf(stderr, "volume_plan: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("volume_plan: ok\n");
    return 0;
}
