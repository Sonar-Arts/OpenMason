// Mason lights (mlt_*): the handshake, the error text, the flicker, the selection and the block's
// packing. GL-free.

#include "lights_internal.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace mason::lights {

namespace {
thread_local std::string t_error;
}

void set_error(const std::string& text) { t_error = text; }
void clear_error() { t_error.clear(); }

int32_t bad(const std::string& text) {
    set_error(text);
    return MLT_ERR_ARG;
}

int32_t out_of_order(const std::string& text) {
    set_error(text);
    return MLT_ERR_STATE;
}

}  // namespace mason::lights

using namespace mason::lights;

namespace {

int32_t check_select_settings(const mlt_select_settings* s) {
    if (s == nullptr) return bad("null settings");
    if (s->near_capacity < 0 || s->near_capacity > MLT_MAX_NEAR)
        return bad("near_capacity must be 0.." + std::to_string(MLT_MAX_NEAR));
    if (s->far_capacity < 0 || s->far_capacity > MLT_MAX_FAR)
        return bad("far_capacity must be 0.." + std::to_string(MLT_MAX_FAR));
    if (!(s->local_reach > 0.0f) || !std::isfinite(s->local_reach)) return bad("local_reach must be > 0");
    return MLT_OK;
}

int32_t check_frame(const mlt_lights_frame* f) {
    if (f == nullptr) return bad("null frame");
    if (!(f->radius > 0.0f) || !std::isfinite(f->radius)) return bad("radius must be > 0");
    if (!(f->soft_cap > 0.0f) || !std::isfinite(f->soft_cap)) return bad("soft_cap must be > 0");
    if (!std::isfinite(f->night_ambient) || !std::isfinite(f->day_ambient) || !(f->day_ambient > f->night_ambient))
        return bad("day_ambient must be > night_ambient");
    return MLT_OK;
}

int32_t check_light(const mlt_light& l, int32_t index) {
    if (!finite3(l.position) || !finite3(l.color) || !std::isfinite(l.peak) || !std::isfinite(l.elapsed)
        || !(l.period > 0.0f) || !std::isfinite(l.period) || !(l.floor_ >= 0.0f && l.floor_ <= 1.0f)
        || (l.far != 0 && l.far != 1)) {
        return bad("light " + std::to_string(index) + " has a non-finite or out-of-range value");
    }
    return MLT_OK;
}

// The ranking key's order: distance, then the host's tie class and keys. Equal keys are left to
// the stable sort (the order passed).
bool ranks_before(const mlt_candidate& a, float da, const mlt_candidate& b, float db) {
    if (da != db) return da < db;
    if (a.tie_class != b.tie_class) return a.tie_class < b.tie_class;
    if (a.tie[0] != b.tie[0]) return a.tie[0] < b.tie[0];
    if (a.tie[1] != b.tie[1]) return a.tie[1] < b.tie[1];
    return a.tie[2] < b.tie[2];
}

void put_row(float* out, int row, float x, float y, float z, float w) {
    float* r = out + row * 4;
    r[0] = x;
    r[1] = y;
    r[2] = z;
    r[3] = w;
}

void put_int_row(float* out, int row, int32_t x, int32_t y, int32_t z, int32_t w) {
    const int32_t v[4] = {x, y, z, w};
    std::memcpy(out + row * 4, v, sizeof(v));
}

// Where the block's uint arrays hold entry `i`.
void put_uint(float* out, int first_row, int i, uint32_t v) { std::memcpy(out + first_row * 4 + i, &v, sizeof(v)); }

// The wrapped grid coordinate of a render coordinate along an axis of `size` cells (a power of two).
int grid_axis(float render, float cells_per_block, int size) {
    // Far past any drawable distance only the cast matters: it must stay defined.
    float c = std::clamp(std::floor(render * cells_per_block), -1.0e9f, 1.0e9f);
    return static_cast<int>(c) & (size - 1);
}

// Groups the packed far lights by grid cell (a counting sort, so a cell keeps their order).
void put_far_grid(float* out, int count, float cells_per_block) {
    int cell_of[MLT_MAX_FAR];
    int runs[MLT_FAR_GRID_CELLS] = {};
    for (int i = 0; i < count; i++) {
        const float* p = out + (kRowFarPos + i) * 4;
        int x = grid_axis(p[0], cells_per_block, MLT_FAR_GRID_X);
        int y = grid_axis(p[1], cells_per_block, MLT_FAR_GRID_Y);
        int z = grid_axis(p[2], cells_per_block, MLT_FAR_GRID_Z);
        cell_of[i] = x + MLT_FAR_GRID_X * (z + MLT_FAR_GRID_Z * y);
        runs[cell_of[i]]++;
    }
    int next[MLT_FAR_GRID_CELLS];
    int first = 0;
    for (int c = 0; c < MLT_FAR_GRID_CELLS; c++) {
        next[c] = first;
        if (runs[c] != 0)
            put_uint(out, kRowFarCells, c, (static_cast<uint32_t>(first) << 16) | static_cast<uint32_t>(runs[c]));
        first += runs[c];
    }
    for (int i = 0; i < count; i++) put_uint(out, kRowFarIndex, next[cell_of[i]]++, static_cast<uint32_t>(i));
}

}  // namespace

extern "C" {

int32_t mlt_abi_version(void) { return MLT_ABI_VERSION; }

const char* mlt_last_error(void) { return t_error.c_str(); }

float mlt_light_pulse(float elapsed, float period) {
    float t = elapsed / period;
    t -= std::floor(t);
    float tri = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f;  // 0 -> 1 -> 0 across the loop
    return tri * tri * (3.0f - 2.0f * tri);             // ease-in-out
}

float mlt_light_intensity(float elapsed, float period, float floor_) {
    return floor_ + (1.0f - floor_) * mlt_light_pulse(elapsed, period);
}

int32_t mlt_select_settings_default(mlt_select_settings* out) {
    clear_error();
    if (out == nullptr) return bad("null out");
    *out = mlt_select_settings{};
    out->near_capacity = MLT_MAX_NEAR;
    out->far_capacity = MLT_MAX_FAR;
    out->local_reach = 64.0f;
    return MLT_OK;
}

int32_t mlt_select(const mlt_select_settings* settings, const double eye[3], int32_t reserved_near,
                   const mlt_candidate* candidates, int32_t count, mlt_selection* out, int32_t out_capacity,
                   int32_t* out_count) {
    clear_error();
    if (int32_t r = check_select_settings(settings); r != MLT_OK) return r;
    if (eye == nullptr || !finite3(eye)) return bad("eye must be finite");
    if (reserved_near < 0 || reserved_near > settings->near_capacity)
        return bad("reserved_near must be 0..near_capacity");
    if (count < 0 || (count > 0 && candidates == nullptr)) return bad("bad candidates");
    if (out_capacity < 0 || (out_capacity > 0 && out == nullptr) || out_count == nullptr) return bad("bad out");

    const float reach_sq = settings->local_reach * settings->local_reach;
    const int32_t near_limit = settings->near_capacity - reserved_near;
    const int32_t keep = near_limit + settings->far_capacity;

    thread_local std::vector<int32_t> order;
    thread_local std::vector<float> distance;
    order.clear();
    distance.resize(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; i++) {
        const mlt_candidate& c = candidates[i];
        double dx = c.position[0] - eye[0];
        double dy = c.position[1] - eye[1];
        double dz = c.position[2] - eye[2];
        float d = static_cast<float>(dx * dx + dy * dy + dz * dz);
        if (std::isnan(d)) return bad("candidate " + std::to_string(i) + " has a non-finite position");
        distance[static_cast<size_t>(i)] = d;
        if ((c.flags & MLT_CANDIDATE_LOCAL) != 0u && !(d <= reach_sq)) continue;
        order.push_back(i);
    }
    auto before = [&](int32_t a, int32_t b) {
        return ranks_before(candidates[a], distance[static_cast<size_t>(a)], candidates[b],
                            distance[static_cast<size_t>(b)]);
    };
    // Equal keys keep the order passed (stable); only the first `keep` are walked. Candidate lists
    // are small (the emitters within the loaded world), so a full sort is cheap.
    std::stable_sort(order.begin(), order.end(), before);
    if (static_cast<int32_t>(order.size()) > keep) order.resize(static_cast<size_t>(keep));

    int32_t written = 0;
    int32_t far_count = 0;
    for (int32_t i = 0; i < static_cast<int32_t>(order.size()); i++) {
        float d = distance[static_cast<size_t>(order[static_cast<size_t>(i)])];
        bool near = i < near_limit && d <= reach_sq;
        // Sorted by distance, so once the far tier is full every later light is far too.
        if (!near && far_count == settings->far_capacity) break;
        if (!near) far_count++;
        if (written < out_capacity) {
            mlt_selection& s = out[written];
            s.candidate = order[static_cast<size_t>(i)];
            s.near = near ? 1 : 0;
            s.distance_sq = d;
            s.reserved = 0;
        }
        written++;
    }
    *out_count = std::min(written, out_capacity);
    return MLT_OK;
}

int32_t mlt_lights_pack(const mlt_lights_frame* frame, const mlt_light* lights, int32_t count, int32_t shadows,
                        int32_t indirect, float out[MLT_BLOCK_FLOATS], mlt_published* published) {
    clear_error();
    if (int32_t r = check_frame(frame); r != MLT_OK) return r;
    if (count < 0 || (count > 0 && lights == nullptr)) return bad("bad lights");
    if (out == nullptr) return bad("null out");
    for (int32_t i = 0; i < count; i++) {
        if (int32_t r = check_light(lights[i], i); r != MLT_OK) return r;
    }
    std::memset(out, 0, sizeof(float) * MLT_BLOCK_FLOATS);
    int32_t near = 0;
    int32_t far = 0;
    for (int32_t i = 0; i < count; i++) {
        const mlt_light& l = lights[i];
        float pulse = mlt_light_pulse(l.elapsed, l.period);
        int32_t slot = -1;
        int pos_row = -1;
        int color_row = -1;
        float w = 0.0f;
        if (l.far == 0 && near < MLT_MAX_NEAR) {
            slot = near;
            pos_row = kRowNearPos + near;
            color_row = kRowNearColor + near;
            w = static_cast<float>(near);
            near++;
        } else if (l.far != 0 && far < MLT_MAX_FAR) {
            pos_row = kRowFarPos + far;
            color_row = kRowFarColor + far;
            far++;
        }
        if (pos_row >= 0) {
            put_row(out, pos_row, render_coord(l.position[0], frame->origin[0]),
                    render_coord(l.position[1], frame->origin[1]), render_coord(l.position[2], frame->origin[2]),
                    frame->radius);
            float k = l.peak * (l.floor_ + (1.0f - l.floor_) * pulse);
            put_row(out, color_row, l.color[0] * k, l.color[1] * k, l.color[2] * k, w);
        }
        if (published != nullptr) {
            published[i].slot = slot;
            published[i].pulse = pulse;
        }
    }
    const float cells_per_block = 1.0f / (2.0f * frame->radius);
    put_far_grid(out, far, cells_per_block);
    put_int_row(out, kRowHeader, near, far, shadows != 0 ? 1 : 0, indirect != 0 ? 1 : 0);
    put_row(out, kRowLook, frame->soft_cap, frame->night_ambient, frame->day_ambient, cells_per_block);
    return MLT_OK;
}

}  // extern "C"
