// The volumetrics pass without GL (volume_plan.hpp).

#include "volume_plan.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cenda::render::volume {

bool splice(std::string& source, const char* marker, const char* text) {
    size_t at = source.find(marker);
    if (at == std::string::npos) return false;
    size_t line = source.rfind('\n', at);
    line = line == std::string::npos ? 0 : line + 1;
    size_t end = source.find('\n', at);
    end = end == std::string::npos ? source.size() : end + 1;
    std::string in = text != nullptr ? text : "";
    if (!in.empty() && in.back() != '\n') in.push_back('\n');
    source.replace(line, end - line, in);
    return true;
}

std::string assemble(const char* stage, const char* stage_name, const char* defines, const char* marker,
                     const char* module, std::string& error) {
    std::string source = stage;
    // Optional: a stage with nothing to switch has no defines line.
    splice(source, "// @volume-defines", defines);
    if (!splice(source, marker, module)) {
        error = std::string(stage_name) + " has no line '" + marker + "'";
        return {};
    }
    return source;
}

float grid_offset(int64_t origin, double span) {
    double r = std::fmod(static_cast<double>(origin), span);
    if (r < 0.0) r += span;
    // A residue that rounds up to the span itself is the same cell as 0.
    float f = static_cast<float>(r);
    return f >= static_cast<float>(span) ? 0.0f : f;
}

void limit_slope(const float dir[3], float min_slope, float out[3]) {
    double y = static_cast<double>(dir[1]);
    double slope = y >= 0.0 ? std::fmax(y, static_cast<double>(min_slope))
                            : std::fmin(y, -static_cast<double>(min_slope));
    double x = static_cast<double>(dir[0]);
    double z = static_cast<double>(dir[2]);
    double length = std::sqrt(x * x + slope * slope + z * z);
    out[0] = static_cast<float>(x / length);
    out[1] = static_cast<float>(slope / length);
    out[2] = static_cast<float>(z / length);
}

int bake_steps(float layer_height, const float dir[3], float texel, int max_steps) {
    double rise = std::fabs(static_cast<double>(dir[1]));
    if (rise < 1e-6) return max_steps;
    double run = static_cast<double>(layer_height) / rise
                 * std::hypot(static_cast<double>(dir[0]), static_cast<double>(dir[2]));
    double steps = std::ceil(run / static_cast<double>(texel));
    return static_cast<int>(std::clamp(steps, 1.0, static_cast<double>(max_steps)));
}

void LightSchedule::configure(int cascades, const int layers[kMaxCascades], const int texels[kMaxCascades]) {
    cascades_ = cascades;
    for (int c = 0; c < kMaxCascades; c++) {
        layers_[c] = c < cascades ? layers[c] : 0;
        texels_[c] = c < cascades ? texels[c] : 0;
        groups_[c][0] = Group{};
        groups_[c][1] = Group{};
    }
    side_[0] = side_[1] = -1;
    primed_ = false;
}

int LightSchedule::layers_total() const {
    int total = 0;
    for (int c = 0; c < cascades_; c++) total += layers_[c];
    return total;
}

std::vector<BakeJob> LightSchedule::plan(const float dirs[kMaxLights][3], int light_count, bool rebuild,
                                         int budget, const int steps[kMaxCascades][kMaxLights]) {
    std::vector<BakeJob> jobs;
    if (cascades_ <= 0) return jobs;

    // Which group each light sweeps with, and which groups must start over, whole.
    int side[kMaxLights] = {-1, -1};
    bool whole[2] = {rebuild || !primed_, rebuild || !primed_};
    // 2 degrees between frames is a jump (a set clock), not the light's own motion.
    const double kJump = std::cos(2.0 * 3.14159265358979323846 / 180.0);
    for (int i = 0; i < kMaxLights; i++) {
        if (i < light_count) {
            side[i] = dirs[i][1] > 0.0f ? 0 : 1;
            bool moved = side_[i] != side[i];
            if (!moved) {
                double dot = 0.0;
                for (int k = 0; k < 3; k++) {
                    dot += static_cast<double>(dirs[i][k]) * static_cast<double>(last_dir_[i][k]);
                }
                moved = dot < kJump;
            }
            if (moved) whole[side[i]] = true;
            std::memcpy(last_dir_[i], dirs[i], sizeof(last_dir_[i]));
        }
        side_[i] = side[i];
    }
    primed_ = true;

    auto job_for = [&](int cascade, int group, int layer) {
        BakeJob job;
        job.cascade = cascade;
        job.layer = layer;
        job.channel[kChannelSky] = group == 0;
        job.channel[kChannelLight0] = side[0] == group;
        job.channel[kChannelLight1] = side[1] == group;
        return job;
    };
    auto active = [&](int group) { return group == 0 || side[0] == 1 || side[1] == 1; };
    auto first_layer = [&](int cascade, int group) { return group == 0 ? layers_[cascade] - 1 : 0; };
    auto advance = [&](int cascade, int group, int layer) {
        int next = group == 0 ? layer - 1 : layer + 1;
        return next < 0 || next >= layers_[cascade] ? -1 : next;
    };

    // The finest cascade takes the larger share: it is what the eye is in.
    const double share[kMaxCascades] = {cascades_ > 1 ? 0.65 : 1.0, 0.35};
    for (int c = 0; c < cascades_; c++) {
        double texels = static_cast<double>(texels_[c]) * static_cast<double>(texels_[c]);
        double cost[2] = {texels, 0.0};  // the sky's one sample
        for (int i = 0; i < kMaxLights; i++) {
            if (side[i] >= 0) cost[side[i]] += texels * static_cast<double>(std::max(steps[c][i], 1));
        }
        int groups = active(1) ? 2 : 1;
        for (int gi = 0; gi < 2; gi++) {
            Group& group = groups_[c][gi];
            if (!active(gi)) {
                group = Group{};
                continue;
            }
            if (whole[gi]) {
                for (int layer = first_layer(c, gi); layer >= 0; layer = advance(c, gi, layer)) {
                    jobs.push_back(job_for(c, gi, layer));
                }
                group.cursor = -1;
                group.credit = 0.0;
                continue;
            }
            group.credit += static_cast<double>(budget) * share[c] / static_cast<double>(groups);
            // Credit carries over a frame that cannot pay for a layer, but never piles up
            // past a few: a long pause must not turn into a burst.
            group.credit = std::min(group.credit, std::max(4.0 * cost[gi], static_cast<double>(budget)));
            // At most one whole sweep a frame, whatever the budget.
            for (int baked = 0; baked < layers_[c] && group.credit >= cost[gi]; baked++) {
                if (group.cursor < 0) group.cursor = first_layer(c, gi);
                jobs.push_back(job_for(c, gi, group.cursor));
                group.cursor = advance(c, gi, group.cursor);
                group.credit -= cost[gi];
            }
        }
    }
    return jobs;
}

}  // namespace cenda::render::volume
