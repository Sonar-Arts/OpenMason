// Mason lights (mlt_indirect): bounded diffuse-bounce volumes, one per near light, tiled in one
// R16F 3D texture.
//
// The volume model is ported operation for operation from the engine's Java IndirectLightVolume
// (engine-voxel, deleted with this port): directly lit solid faces seed the adjacent air, four
// attenuating propagation steps carry that light around corners, solids block both seed
// visibility and propagation. The scheduling is ported from Stonebreak's TorchIndirectLighting:
// quarter-block source cells, a host world revision, rebuild only when the cells or the source
// changed.

#include "lights_internal.hpp"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <limits>
#include <new>
#include <vector>

using namespace cenda;
using namespace mason::lights;

namespace {

constexpr int kSize = MLT_INDIRECT_SIZE;
constexpr int kHalf = kSize / 2;
constexpr int kCells = kSize * kSize * kSize;
constexpr int kNormals[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

class Volume {
public:
    explicit Volume(int size)
        : size_(size), solid_(static_cast<size_t>(size) * static_cast<size_t>(size) * static_cast<size_t>(size)), reflective_(solid_.size()),
          light_(solid_.size()), scratch_(solid_.size()) {}

    void set_cells(const uint8_t* cells) {
        for (size_t i = 0; i < solid_.size(); i++) {
            solid_[i] = cells[i] != MLT_CELL_OPEN ? 1 : 0;
            reflective_[i] = cells[i] == MLT_CELL_SOLID ? 1 : 0;
        }
    }

    const std::vector<float>& light() const { return light_; }

    void rebuild(float source_x, float source_y, float source_z, float radius) {
        std::fill(light_.begin(), light_.end(), 0.0f);
        int sx = static_cast<int>(std::floor(source_x));
        int sy = static_cast<int>(std::floor(source_y));
        int sz = static_cast<int>(std::floor(source_z));
        if (!inside(sx, sy, sz) || solid_[index(sx, sy, sz)] != 0) return;
        float radius_sq = radius * radius;
        for (int z = 1; z < size_ - 1; z++) {
            for (int y = 1; y < size_ - 1; y++) {
                for (int x = 1; x < size_ - 1; x++) {
                    size_t cell = index(x, y, z);
                    if (solid_[cell] != 0) continue;
                    for (const auto& n : kNormals) {
                        // n points from the reflecting solid into this air cell.
                        if (reflective_[index(x - n[0], y - n[1], z - n[2])] == 0) continue;
                        float px = static_cast<float>(x) + 0.5f - static_cast<float>(n[0]) * 0.48f;
                        float py = static_cast<float>(y) + 0.5f - static_cast<float>(n[1]) * 0.48f;
                        float pz = static_cast<float>(z) + 0.5f - static_cast<float>(n[2]) * 0.48f;
                        float dx = source_x - px;
                        float dy = source_y - py;
                        float dz = source_z - pz;
                        float dist_sq = dx * dx + dy * dy + dz * dz;
                        float cosine = dx * static_cast<float>(n[0]) + dy * static_cast<float>(n[1])
                                     + dz * static_cast<float>(n[2]);
                        if (cosine <= 0.0f || dist_sq >= radius_sq) continue;
                        if (!visible(source_x, source_y, source_z, px, py, pz)) continue;
                        float dist = static_cast<float>(std::sqrt(static_cast<double>(dist_sq)));
                        float t = 1.0f - dist / radius;
                        float falloff = t * t * (3.0f - 2.0f * t);
                        float seed = MLT_INDIRECT_REFLECTANCE * falloff * falloff * cosine / std::max(dist, 0.001f);
                        light_[cell] = std::max(light_[cell], seed);
                    }
                }
            }
        }
        for (int step = 0; step < MLT_INDIRECT_SPREAD_STEPS; step++) {
            std::fill(scratch_.begin(), scratch_.end(), 0.0f);
            for (int z = 1; z < size_ - 1; z++) {
                for (int y = 1; y < size_ - 1; y++) {
                    for (int x = 1; x < size_ - 1; x++) {
                        size_t cell = index(x, y, z);
                        if (solid_[cell] != 0) continue;
                        float value = light_[cell];
                        for (const auto& n : kNormals) {
                            value = std::max(value, light_[index(x + n[0], y + n[1], z + n[2])]
                                                        * MLT_INDIRECT_STEP_TRANSMISSION);
                        }
                        scratch_[cell] = value;
                    }
                }
            }
            std::swap(light_, scratch_);
        }
    }

private:
    // Supercover voxel traversal: a ray cannot slip through the edge of two touching solids.
    bool visible(float sx, float sy, float sz, float tx, float ty, float tz) const {
        int x = static_cast<int>(std::floor(sx));
        int y = static_cast<int>(std::floor(sy));
        int z = static_cast<int>(std::floor(sz));
        float dx = tx - sx, dy = ty - sy, dz = tz - sz;
        int ix = dx >= 0.0f ? 1 : -1, iy = dy >= 0.0f ? 1 : -1, iz = dz >= 0.0f ? 1 : -1;
        const float inf = std::numeric_limits<float>::infinity();
        float ax = dx == 0.0f ? inf : std::fabs(1.0f / dx);
        float ay = dy == 0.0f ? inf : std::fabs(1.0f / dy);
        float az = dz == 0.0f ? inf : std::fabs(1.0f / dz);
        float nx = dx == 0.0f ? ax : (dx > 0.0f ? static_cast<float>(x + 1) - sx : sx - static_cast<float>(x)) * ax;
        float ny = dy == 0.0f ? ay : (dy > 0.0f ? static_cast<float>(y + 1) - sy : sy - static_cast<float>(y)) * ay;
        float nz = dz == 0.0f ? az : (dz > 0.0f ? static_cast<float>(z + 1) - sz : sz - static_cast<float>(z)) * az;
        for (int steps = 0; steps < size_ * 3; steps++) {
            if (!inside(x, y, z) || solid_[index(x, y, z)] != 0) return false;
            float next = std::min(nx, std::min(ny, nz));
            if (next >= 1.0f) return true;
            bool cross_x = nx <= next + 1e-6f, cross_y = ny <= next + 1e-6f, cross_z = nz <= next + 1e-6f;
            // Check each side cell on ties before crossing the corner.
            if ((cross_x && blocked(x + ix, y, z)) || (cross_y && blocked(x, y + iy, z))
                || (cross_z && blocked(x, y, z + iz))) {
                return false;
            }
            if ((cross_x && cross_y && blocked(x + ix, y + iy, z)) || (cross_x && cross_z && blocked(x + ix, y, z + iz))
                || (cross_y && cross_z && blocked(x, y + iy, z + iz))) {
                return false;
            }
            if (cross_x) {
                x += ix;
                nx += ax;
            }
            if (cross_y) {
                y += iy;
                ny += ay;
            }
            if (cross_z) {
                z += iz;
                nz += az;
            }
        }
        return false;
    }

    bool blocked(int x, int y, int z) const { return !inside(x, y, z) || solid_[index(x, y, z)] != 0; }
    bool inside(int x, int y, int z) const {
        return x >= 0 && x < size_ && y >= 0 && y < size_ && z >= 0 && z < size_;
    }
    size_t index(int x, int y, int z) const {
        return (static_cast<size_t>(z) * static_cast<size_t>(size_) + static_cast<size_t>(y))
                   * static_cast<size_t>(size_)
             + static_cast<size_t>(x);
    }

    int size_;
    std::vector<uint8_t> solid_;
    std::vector<uint8_t> reflective_;
    std::vector<float> light_;
    std::vector<float> scratch_;
};

// One near light's volume and what it was built from.
struct Slot {
    int64_t revision = INT64_MIN;
    int32_t qx = INT32_MIN, qy = 0, qz = 0;  // quarter-block source cell
    int32_t origin[3] = {0, 0, 0};
    bool pending = false;        // a check asked for cells
    bool source_changed = false; // .. and the source cell had moved
    bool built = false;          // the volume holds a rebuild
    bool dirty = false;          // .. not uploaded to the atlas yet
    std::array<uint8_t, kCells> cells{};
    Volume volume{kSize};
};

}  // namespace

struct mlt_indirect {
    int32_t capacity = 0;
    std::vector<Slot*> slots;
    gl::GLuint atlas = 0;
    int64_t rebuilds = 0;
};

namespace {

// Java's (int) of a floor: saturating, never undefined.
int32_t floor_int(float v) {
    double f = std::floor(static_cast<double>(v));
    if (f >= 2147483647.0) return INT32_MAX;
    if (f <= -2147483648.0) return INT32_MIN;
    return static_cast<int32_t>(f);
}

int32_t check_slot(const mlt_indirect* indirect, int32_t slot) {
    if (indirect == nullptr) return bad("null indirect");
    if (slot < 0 || slot >= indirect->capacity) return bad("slot must be 0..capacity-1");
    return MLT_OK;
}

void forget(mlt_indirect* indirect, int32_t from) {
    for (size_t i = static_cast<size_t>(from); i < indirect->slots.size(); i++) {
        delete indirect->slots[i];
        indirect->slots[i] = nullptr;
    }
}

bool ensure_atlas(mlt_indirect* indirect) {
    if (indirect->atlas != 0) return true;
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::TEXTURE_BINDING_3D, &previous);
    g.glGenTextures(1, &indirect->atlas);
    if (indirect->atlas == 0) {
        set_error("glGenTextures failed");
        return false;
    }
    g.glBindTexture(gl::TEXTURE_3D, indirect->atlas);
    g.glTexImage3D(gl::TEXTURE_3D, 0, static_cast<gl::GLint>(gl::R16F), kSize * MLT_INDIRECT_GRID,
                   kSize * MLT_INDIRECT_GRID, kSize, 0, gl::RED, gl::FLOAT, nullptr);
    g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
    g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_WRAP_R, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    g.glBindTexture(gl::TEXTURE_3D, static_cast<gl::GLuint>(previous));
    return true;
}

bool upload(mlt_indirect* indirect, int32_t slot, const std::vector<float>& values) {
    if (!ensure_atlas(indirect)) return false;
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    gl::GLint alignment = 4;
    g.glGetIntegerv(gl::TEXTURE_BINDING_3D, &previous);
    g.glGetIntegerv(gl::UNPACK_ALIGNMENT, &alignment);
    g.glPixelStorei(gl::UNPACK_ALIGNMENT, 4);
    g.glBindTexture(gl::TEXTURE_3D, indirect->atlas);
    g.glTexSubImage3D(gl::TEXTURE_3D, 0, (slot % MLT_INDIRECT_GRID) * kSize, (slot / MLT_INDIRECT_GRID) * kSize, 0,
                      kSize, kSize, kSize, gl::RED, gl::FLOAT, values.data());
    g.glBindTexture(gl::TEXTURE_3D, static_cast<gl::GLuint>(previous));
    g.glPixelStorei(gl::UNPACK_ALIGNMENT, alignment);
    return true;
}

}  // namespace

extern "C" {

int32_t mlt_indirect_rebuild(int32_t size, const uint8_t* cells, const float source[3], float radius, float* out) {
    clear_error();
    if (size < 3 || size > 256) return bad("size must be 3..256");
    if (cells == nullptr || source == nullptr || out == nullptr) return bad("null argument");
    if (!finite3(source) || !(radius > 0.0f) || !std::isfinite(radius)) return bad("bad source or radius");
    size_t n = static_cast<size_t>(size) * static_cast<size_t>(size) * static_cast<size_t>(size);
    for (size_t i = 0; i < n; i++) {
        if (cells[i] > MLT_CELL_UNKNOWN) return bad("cells hold MLT_CELL_* values");
    }
    Volume volume(size);
    volume.set_cells(cells);
    volume.rebuild(source[0], source[1], source[2], radius);
    std::memcpy(out, volume.light().data(), n * sizeof(float));
    return MLT_OK;
}

mlt_indirect* mlt_indirect_create(int32_t capacity) {
    clear_error();
    if (capacity < 1 || capacity > MLT_INDIRECT_GRID * MLT_INDIRECT_GRID) {
        bad("capacity must be 1.." + std::to_string(MLT_INDIRECT_GRID * MLT_INDIRECT_GRID));
        return nullptr;
    }
    mlt_indirect* indirect = new (std::nothrow) mlt_indirect();
    if (indirect == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    indirect->capacity = capacity;
    indirect->slots.assign(static_cast<size_t>(capacity), nullptr);
    return indirect;
}

int32_t mlt_indirect_retain(mlt_indirect* indirect, int32_t count) {
    clear_error();
    if (indirect == nullptr) return bad("null indirect");
    if (count < 0 || count > indirect->capacity) return bad("count must be 0..capacity");
    forget(indirect, count);
    return MLT_OK;
}

int32_t mlt_indirect_check(mlt_indirect* indirect, int32_t slot, const float source[3], int64_t revision,
                           int32_t origin[3]) {
    clear_error();
    if (int32_t r = check_slot(indirect, slot); r != MLT_OK) return r;
    if (source == nullptr || origin == nullptr || !finite3(source)) return bad("bad source");
    Slot*& entry = indirect->slots[static_cast<size_t>(slot)];
    if (entry == nullptr) {
        entry = new (std::nothrow) Slot();
        if (entry == nullptr) {
            set_error("out of memory");
            return MLT_ERR_ALLOC;
        }
    }
    // Quarter-block probes keep carried-light updates bounded and avoid jitter.
    int32_t nx = floor_int(source[0] * 4.0f);
    int32_t ny = floor_int(source[1] * 4.0f);
    int32_t nz = floor_int(source[2] * 4.0f);
    bool source_changed = nx != entry->qx || ny != entry->qy || nz != entry->qz;
    if (!source_changed && revision == entry->revision) {
        entry->pending = false;
        return 0;
    }
    entry->revision = revision;
    entry->qx = nx;
    entry->qy = ny;
    entry->qz = nz;
    entry->origin[0] = floor_int(source[0]) - kHalf;
    entry->origin[1] = floor_int(source[1]) - kHalf;
    entry->origin[2] = floor_int(source[2]) - kHalf;
    entry->pending = true;
    entry->source_changed = source_changed;
    origin[0] = entry->origin[0];
    origin[1] = entry->origin[1];
    origin[2] = entry->origin[2];
    return 1;
}

int32_t mlt_indirect_submit(mlt_indirect* indirect, int32_t slot, const uint8_t* cells, float radius) {
    clear_error();
    if (int32_t r = check_slot(indirect, slot); r != MLT_OK) return r;
    if (cells == nullptr || !(radius > 0.0f) || !std::isfinite(radius)) return bad("bad cells or radius");
    Slot* entry = indirect->slots[static_cast<size_t>(slot)];
    if (entry == nullptr || !entry->pending) return out_of_order("no mlt_indirect_check asked for this slot's cells");
    for (int i = 0; i < kCells; i++) {
        if (cells[i] > MLT_CELL_UNKNOWN) return bad("cells hold MLT_CELL_* values");
    }
    entry->pending = false;
    // A fresh slot's stored cells mean nothing: it always differs by its source (qx was INT32_MIN).
    bool changed = entry->source_changed || std::memcmp(entry->cells.data(), cells, kCells) != 0;
    std::memcpy(entry->cells.data(), cells, kCells);
    // Water flow, material swaps and edits outside this volume need no radiance rebuild/upload.
    if (!changed) return 0;
    entry->volume.set_cells(cells);
    float source_x = (static_cast<float>(entry->qx) + 0.5f) / 4.0f - static_cast<float>(entry->origin[0]);
    float source_y = (static_cast<float>(entry->qy) + 0.5f) / 4.0f - static_cast<float>(entry->origin[1]);
    float source_z = (static_cast<float>(entry->qz) + 0.5f) / 4.0f - static_cast<float>(entry->origin[2]);
    entry->volume.rebuild(source_x, source_y, source_z, radius);
    entry->built = true;
    entry->dirty = true;
    indirect->rebuilds++;
    return 1;
}

int32_t mlt_indirect_bind(mlt_indirect* indirect, int32_t unit) {
    clear_error();
    if (indirect == nullptr) return bad("null indirect");
    if (unit < 0 || unit > 79) return bad("unit must be 0..79");
    if (!require_gl()) return MLT_ERR_GL;
    mason::StateGuard guard("indirect light bind");
    guard.leaves_unit(unit);
    for (size_t i = 0; i < indirect->slots.size(); i++) {
        Slot* entry = indirect->slots[i];
        if (entry == nullptr || !entry->dirty) continue;
        if (!upload(indirect, static_cast<int32_t>(i), entry->volume.light())) return MLT_ERR_GL;
        entry->dirty = false;
    }
    if (indirect->atlas == 0) return out_of_order("nothing built yet");
    const gl::Api& g = gl::api();
    gl::GLint active = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
    g.glBindTexture(gl::TEXTURE_3D, indirect->atlas);
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    return MLT_OK;
}

int32_t mlt_indirect_volume(const mlt_indirect* indirect, int32_t slot, float* out) {
    clear_error();
    if (int32_t r = check_slot(indirect, slot); r != MLT_OK) return r;
    if (out == nullptr) return bad("null out");
    const Slot* entry = indirect->slots[static_cast<size_t>(slot)];
    if (entry == nullptr || !entry->built) return out_of_order("the slot holds no volume");
    std::memcpy(out, entry->volume.light().data(), sizeof(float) * kCells);
    return MLT_OK;
}

void mlt_indirect_reset(mlt_indirect* indirect) {
    if (indirect != nullptr) forget(indirect, 0);
}

int64_t mlt_indirect_rebuilds(const mlt_indirect* indirect) { return indirect == nullptr ? 0 : indirect->rebuilds; }

void mlt_indirect_destroy(mlt_indirect* indirect) {
    if (indirect == nullptr) return;
    forget(indirect, 0);
    if (indirect->atlas != 0 && gl::loaded()) gl::api().glDeleteTextures(1, &indirect->atlas);
    delete indirect;
}

}  // extern "C"
