// Mason atmosphere (matm_fog_map, matm_fog_ground; OpenMason #187): fog lying on the ground where a map says,
// without GL. The same arithmetic as masonFogGround in the engine's /shaders/atmosphere/fog.glsl, which reads the
// block rows packed here: keep the two in step (ctest `atmosphere` checks this side against a fine march, the
// engine's GL test checks the shader against matm_fog_ground_eval).

#include "atmosphere_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace {

constexpr int32_t kMinCells = 4;
constexpr int32_t kMaxCells = 1024;
constexpr int64_t kFarthest = int64_t{1} << 40;  // cells

struct Rect {
    int64_t x, z;
    int32_t width, height;

    [[nodiscard]] size_t cells() const { return static_cast<size_t>(width) * static_cast<size_t>(height); }
};

struct Cell {
    float coverage = 0.0F;
    float height = 0.0F;
};

uint64_t next_contents() {
    static std::atomic<uint64_t> last{0};
    return ++last;
}

}  // namespace

struct matm_fog_map {
    int32_t cells = 0;
    double cell_size = 0;
    std::vector<Cell> window;  // cell (x, z) at (x mod cells, z mod cells)
    bool placed = false;
    int64_t x = 0, z = 0;
    uint64_t contents = next_contents();

    // Of the cells with coverage: their extent in cells, first to last, and their ground.
    bool covered = false;
    int64_t low_x = 0, low_z = 0, high_x = 0, high_z = 0;
    float low = 0, high = 0;
    // The height the texture's are counted from, so that half floats resolve them: near the ground first covered.
    bool has_base = false;
    float base = 0;

    // Handed out, not taken yet.
    std::vector<Rect> pending;
    std::vector<Cell> staging;
    int64_t next_x = 0, next_z = 0;
    bool refill = false;

    [[nodiscard]] size_t at(int64_t cx, int64_t cz) const {
        const auto wrap = [n = int64_t{cells}](int64_t v) { return static_cast<size_t>(((v % n) + n) % n); };
        return wrap(cz) * static_cast<size_t>(cells) + wrap(cx);
    }

    void measure() {
        covered = false;
        for (int64_t cz = z; cz < z + cells; cz++) {
            for (int64_t cx = x; cx < x + cells; cx++) {
                const Cell& c = window[at(cx, cz)];
                if (c.coverage <= 0.0F) continue;
                if (!covered) {
                    covered = true;
                    low_x = high_x = cx;
                    low_z = high_z = cz;
                    low = high = c.height;
                    continue;
                }
                low_x = std::min(low_x, cx);
                high_x = std::max(high_x, cx);
                high_z = cz;
                low = std::min(low, c.height);
                high = std::max(high, c.height);
            }
        }
    }

    // As the texture filters it: linear between the cells' centres.
    [[nodiscard]] Cell sample(double world_x, double world_z) const {
        const double fx = world_x / cell_size - 0.5, fz = world_z / cell_size - 0.5;
        const double x0 = std::floor(fx), z0 = std::floor(fz);
        const auto tx = static_cast<float>(fx - x0), tz = static_cast<float>(fz - z0);
        const auto cx = static_cast<int64_t>(x0), cz = static_cast<int64_t>(z0);
        Cell out;
        for (int dz = 0; dz < 2; dz++) {
            for (int dx = 0; dx < 2; dx++) {
                const Cell& c = window[at(cx + dx, cz + dz)];
                const float w = (dx == 0 ? 1.0F - tx : tx) * (dz == 0 ? 1.0F - tz : tz);
                out.coverage += w * c.coverage;
                out.height += w * c.height;
            }
        }
        return out;
    }
};

namespace mason::atmosphere {

namespace {

// ---- Mirrored in fog.glsl (GROUND_*) -------------------------------------------------------------------------

constexpr int kSteps = 10;          // map samples along a ray at most, beside the one it starts with
constexpr float kOpaque = 6.0F;     // optical depth the march stops at: e^-6 lets 0.25 % through, under 1/255
constexpr float kFullReach = 0.75F; // of the reach: from here on the layer thins out

// How thick the fog is `above` blocks over the ground, 0 .. 1.
float profile(float above, float depth, float below) {
    const float u = clamp01(above / depth), v = clamp01(1.0F + above / below);
    return (1.0F - u * u * (3.0F - 2.0F * u)) * (v * v * (3.0F - 2.0F * v));
}

// Its integral over the height, 0 at the ground.
float profile_sum(float above, float depth, float below) {
    const float u = clamp01(above / depth), v = clamp01(1.0F + above / below);
    return depth * u * (1.0F - u * u * (1.0F - 0.5F * u)) + below * (v * v * v * (1.0F - 0.5F * v) - 0.5F);
}

// --------------------------------------------------------------------------------------------------------------

bool good_place(int64_t x, int64_t z) { return std::max(std::abs(x), std::abs(z)) <= kFarthest; }

}  // namespace

void pack_ground(const matm_fog_ground& ground, const matm_fog_frame& f, const matm_fog_map& map, float* block) {
    const float density = ground.density * f.ground_strength;
    if (density <= 0.0F || !map.covered) return;
    const double size = map.cell_size, side = size * map.cells;
    // Where linear filtering sees any coverage: a cell past the outermost centres, inside the window's own.
    const auto from = [&](int64_t cell, int64_t window, double eye) {
        return static_cast<float>((static_cast<double>(std::max(cell, window + 1)) - 0.5) * size - eye);
    };
    const auto to = [&](int64_t cell, int64_t window, double eye) {
        return static_cast<float>((static_cast<double>(std::min(cell, window + map.cells - 2)) + 1.5) * size - eye);
    };
    const float reach = MATM_FOG_MAP_REACH * static_cast<float>(side);
    float* low = row(block, kRowGroundLow);
    float* high = row(block, kRowGroundHigh);
    low[0] = std::max(from(map.low_x, map.x, f.eye_x), -reach);
    low[1] = map.low - ground.below - f.eye_height;
    low[2] = std::max(from(map.low_z, map.z, f.eye_z), -reach);
    low[3] = ground.depth;
    high[0] = std::min(to(map.high_x, map.x, f.eye_x), reach);
    high[1] = map.high + ground.depth - f.eye_height;
    high[2] = std::min(to(map.high_z, map.z, f.eye_z), reach);
    high[3] = ground.below;
    if (low[0] >= high[0] || low[2] >= high[2]) {  // all of it out of reach
        std::fill_n(low, 4, 0.0F);
        std::fill_n(high, 4, 0.0F);
        return;
    }
    float* light = row(block, kRowGround);
    std::memcpy(light, f.ground_color, 3 * sizeof(float));
    light[3] = density;
    const double u = f.eye_x / side, v = f.eye_z / side;
    float* place = row(block, kRowGroundMap);
    place[0] = static_cast<float>(u - std::floor(u));
    place[1] = static_cast<float>(v - std::floor(v));
    place[2] = static_cast<float>(1.0 / side);
    place[3] = f.eye_height - map.base;
    float* eye = row(block, kRowGroundEye);
    if (low[0] <= 0.0F && high[0] >= 0.0F && low[2] <= 0.0F && high[2] >= 0.0F) {
        const Cell here = map.sample(f.eye_x, f.eye_z);
        eye[0] = here.coverage * profile(f.eye_height - here.height, ground.depth, ground.below);
    }
    eye[1] = ground.haze;
    eye[2] = reach;
    eye[3] = static_cast<float>(1.0 / size);
}

GroundMap ground_map(const matm_fog_map& map) { return {map.cells, map.x, map.z, map.contents}; }

void ground_texels(const matm_fog_map& map, int64_t x, int64_t z, int32_t width, int32_t height, float* out) {
    for (int64_t cz = z; cz < z + height; cz++) {
        for (int64_t cx = x; cx < x + width; cx++) {
            const Cell& c = map.window[map.at(cx, cz)];
            *out++ = c.coverage;
            *out++ = c.height - map.base;
        }
    }
}

}  // namespace mason::atmosphere

using namespace mason::atmosphere;

extern "C" {

matm_fog_map* matm_fog_map_create(int32_t cells, float cell_size) {
    clear_error();
    if (cells < kMinCells || cells > kMaxCells) {
        bad("a fog map needs 4 .. 1024 cells a side");
        return nullptr;
    }
    if (!(cell_size > 0.0F) || !std::isfinite(cell_size)) {
        bad("a fog map's cell_size must be > 0");
        return nullptr;
    }
    try {
        auto map = std::make_unique<matm_fog_map>();
        map->cells = cells;
        map->cell_size = cell_size;
        map->window.resize(static_cast<size_t>(cells) * static_cast<size_t>(cells));
        return map.release();
    } catch (const std::exception&) {
        set_error("out of memory");
        return nullptr;
    }
}

void matm_fog_map_destroy(matm_fog_map* map) { delete map; }

int32_t matm_fog_map_move(matm_fog_map* map, int64_t x, int64_t z, int32_t refill,
                          matm_fog_map_fill out[MATM_FOG_MAP_FILLS]) {
    clear_error();
    if (map == nullptr || out == nullptr) return bad("null argument");
    if (!good_place(x, z)) return bad("a fog map cannot move there");
    try {
        const int32_t n = map->cells;
        const int64_t dx = x - map->x, dz = z - map->z;
        map->pending.clear();
        map->refill = refill != 0 || !map->placed || std::abs(dx) >= n || std::abs(dz) >= n;
        if (map->refill) {
            map->pending.push_back({x, z, n, n});
        } else {
            // The new columns over the whole height, then the new rows of the columns both have.
            const auto columns = static_cast<int32_t>(std::abs(dx)), rows = static_cast<int32_t>(std::abs(dz));
            if (columns != 0) map->pending.push_back({dx > 0 ? map->x + n : x, z, columns, n});
            if (rows != 0) map->pending.push_back({std::max(map->x, x), dz > 0 ? map->z + n : z, n - columns, rows});
        }
        map->next_x = x;
        map->next_z = z;
        size_t cells = 0;
        for (const Rect& r : map->pending) cells += r.cells();
        map->staging.assign(cells, Cell{});
        size_t first = 0;
        for (const Rect& r : map->pending) {
            *out++ = {r.x, r.z, r.width, r.height, &map->staging[first].coverage};
            first += r.cells();
        }
        return static_cast<int32_t>(map->pending.size());
    } catch (const std::exception&) {
        map->pending.clear();
        set_error("out of memory");
        return MATM_ERR_ALLOC;
    }
}

int32_t matm_fog_map_commit(matm_fog_map* map) {
    clear_error();
    if (map == nullptr) return bad("null fog map");
    if (map->pending.empty()) return MATM_OK;
    for (const Cell& c : map->staging) {
        if (c.coverage >= 0.0F && c.coverage <= 1.0F && std::isfinite(c.height)) continue;
        map->pending.clear();
        return bad("a fog map's cells need a coverage of 0 .. 1 and a finite height");
    }
    const Cell* from = map->staging.data();
    for (const Rect& r : map->pending) {
        for (int64_t cz = r.z; cz < r.z + r.height; cz++) {
            for (int64_t cx = r.x; cx < r.x + r.width; cx++) map->window[map->at(cx, cz)] = *from++;
        }
    }
    map->pending.clear();
    map->x = map->next_x;
    map->z = map->next_z;
    map->placed = true;
    map->measure();
    if (map->refill) map->has_base = false;
    if (map->covered && !map->has_base) {
        map->has_base = true;
        map->base = std::floor(map->low);
        map->refill = true;  // the texture's heights count from another base now
    }
    if (map->refill) map->contents = next_contents();
    return MATM_OK;
}

int32_t matm_fog_ground_eval(const matm_fog_settings* settings, const matm_fog_frame* frame, const matm_fog_map* map,
                             const float dir[3], float dist, float* out_transmittance, float out_light[3]) {
    clear_error();
    if (int32_t r = check_fog_settings(settings); r != MATM_OK) return r;
    if (int32_t r = check_fog_frame(frame); r != MATM_OK) return r;
    if (dir == nullptr || out_transmittance == nullptr || out_light == nullptr) return bad("null argument");
    if (!finite3(dir) || !(dist >= 0.0F)) return bad("dir must be finite and dist >= 0");
    float block[MATM_FOG_BLOCK_FLOATS] = {};
    if (map != nullptr) pack_ground(settings->ground, *frame, *map, block);
    const float* light = row(block, kRowGround);
    const float* low = row(block, kRowGroundLow);
    const float* high = row(block, kRowGroundHigh);
    const float* eye = row(block, kRowGroundEye);
    float depth = 0.0F;
    if (light[3] > 0.0F) {
        depth = eye[0] * std::min(dist, eye[1]);
        const float level = std::sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
        float t0 = 0.0F, t1 = std::min(dist, eye[2] / std::max(level, 1e-6F));
        for (int i = 0; i < 3; i++) {
            const float inverse = 1.0F / ((dir[i] >= 0.0F ? 1.0F : -1.0F) * std::max(std::fabs(dir[i]), 1e-6F));
            const float a = low[i] * inverse, b = high[i] * inverse;
            t0 = std::max(t0, std::min(a, b));
            t1 = std::min(t1, std::max(a, b));
        }
        if (t1 > t0) {
            const auto sample = [&](float t) {
                Cell c = map->sample(frame->eye_x + static_cast<double>(dir[0] * t), frame->eye_z + static_cast<double>(dir[2] * t));
                c.height = frame->eye_height + dir[1] * t - c.height;  // from here on: over the ground
                c.coverage *= 1.0F - smoothstep(kFullReach * eye[2], eye[2], t * level);
                return c;
            };
            const float span = t1 - t0;
            const int steps = std::clamp(static_cast<int>(std::ceil(span * level * eye[3])), 1, kSteps);
            Cell last = sample(t0);
            float last_sum = profile_sum(last.height, low[3], high[3]), last_t = t0, layer = 0.0F;
            for (int i = 1; i <= steps; i++) {
                const float u = static_cast<float>(i) / static_cast<float>(steps);
                const float t = t0 + span * 0.5F * u * (1.0F + u);
                const Cell c = sample(t);
                const float sum = profile_sum(c.height, low[3], high[3]);
                const float climb = c.height - last.height;
                const float mean = std::fabs(climb) > 0.05F ? (sum - last_sum) / climb
                                                            : profile(0.5F * (c.height + last.height), low[3], high[3]);
                layer += 0.5F * (c.coverage + last.coverage) * mean * (t - last_t);
                if (layer * light[3] > kOpaque) break;
                last = c;
                last_sum = sum;
                last_t = t;
            }
            depth = std::max(depth, layer);
        }
    }
    const float t = std::exp(-light[3] * depth);
    *out_transmittance = t;
    for (int i = 0; i < 3; i++) out_light[i] = light[i] * (1.0F - t);
    return MATM_OK;
}

}  // extern "C"
