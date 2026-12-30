// Octree LOD: what a surface grid (cv_generator.lod_surface) looks like - the heightfield mesh of an unexplored footprint and
// the cells of a node that fills its unknown parts from one (voxel_world.h "UNEXPLORED LAND").
#include "lod_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace cenda::voxel::lod {

namespace {

constexpr int kRow = kEdge + 2;                // a grid row with its margin
constexpr int kCorners = kEdge + 1;
constexpr int kWallDepth = 32;                 // how far the unlit walls on a footprint's edges reach down
constexpr int kMouthDepth = 24;                // a cave mouth is cut at most this deep: deeper reads as a needle's shaft
constexpr float kMouthMin = 0.30f, kMouthMax = 0.80f;   // side of the notch: visible from afar, but a rim always stays
constexpr uint32_t kFine = 1u << 30;           // word1: y and heights in fine units
constexpr uint32_t kFineAll = 0xFFFFFFFFu;     // word2: x, z and widths in fine units too, in word3
constexpr int kFineBias = 64;                  // of x and z in word3

const cv_lod_column& column(const SurfaceGrid& g, int x, int z) {
    return g.columns[static_cast<size_t>((z + 1) * kRow + x + 1)];
}

int64_t mouth_floor(const cv_lod_column& c) { return std::max<int64_t>(c.mouth_floor, int64_t{c.top} - kMouthDepth); }
bool has_mouth(const cv_lod_column& c, int cell) { return cell > 1 && c.mouth_floor != CV_LOD_NONE && c.mouth_floor < c.top; }
bool under_water(const cv_lod_column& c) { return c.water != CV_LOD_NONE && c.water > c.top; }

// Octahedral normal of an upward slope, two bytes of 0..254 (254 steps: straight up comes back exactly).
uint32_t slope_normal(float gx, float gz) {
    const float nx = -gx, nz = -gz;
    const auto scale = static_cast<float>(1.0 / std::sqrt(static_cast<double>(nx * nx) + 1.0 + static_cast<double>(nz * nz)));
    const float x = nx * scale, y = scale, z = nz * scale;
    const float sum = std::fabs(x) + y + std::fabs(z);
    const auto step = [&](float v) {
        const float s = (v / sum * 0.5f + 0.5f) * 254.0f;
        return static_cast<uint32_t>(std::floor(static_cast<double>(s) + 0.5));
    };
    return step(x) | (step(z) << 8);
}

class SurfaceMesher {
public:
    SurfaceMesher(const SurfaceGrid& grid, const NodeKey& k, int64_t min_y, uint16_t fill, uint16_t fluid, const FaceLookup& faces,
                  MeshBuild& out)
        : grid_(grid), faces_(faces), out_(out), min_y_(min_y), oy_(node_origin(k.y, k.level)), cell_(1 << k.level),
          unit_(k.level > 5 ? 1 << (k.level - 5) : 1), fill_(fill), fluid_(fluid) {}

    void run() {
        tops();
        sides();
        for (const cv_lod_box& b : grid_.boxes) box(b);
        water();
    }

private:
    struct Side {
        int64_t top = 0, bottom = 0;
        uint32_t layer = 0;
        bool lit = false;
        bool operator==(const Side&) const = default;
    };

    uint32_t layer(uint16_t id, int face) {
        const uint32_t key = (static_cast<uint32_t>(id) << 3) | static_cast<uint32_t>(face);
        const auto it = layers_.find(key);
        if (it != layers_.end()) return it->second;
        uint32_t l = 0;
        bool alpha = false;
        faces_.face(id, face, &l, &alpha);
        l &= 0xFFFu;
        layers_.emplace(key, l);
        return l;
    }

    // y in fine units above the node's origin, inside what the record holds.
    int fine(int64_t y) const { return static_cast<int>(std::clamp<int64_t>(floor_div64(y - oy_, unit_), -kNodeYBias, kNodeYBias - 1)); }

    void put(std::vector<uint8_t>& to, int32_t& count, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        for (const uint32_t w : {a, b, c, d}) {
            for (int i = 0; i < 4; ++i) to.push_back(static_cast<uint8_t>(w >> (8 * i)));
        }
        ++count;
    }

    // Blocks, relative to the footprint's corner; y absolute.
    void bounds(int64_t x0, int64_t y0, int64_t z0, int64_t x1, int64_t y1, int64_t z1) {
        const int64_t lo[3] = {x0, y0 - oy_, z0}, hi[3] = {x1, y1 - oy_, z1};
        const auto cell = static_cast<float>(cell_);
        for (size_t a = 0; a < 3; ++a) {
            const float l = static_cast<float>(lo[a]) / cell, h = static_cast<float>(hi[a]) / cell;
            out_.aabb_min[a] = any_ ? std::min(out_.aabb_min[a], l) : l;
            out_.aabb_max[a] = any_ ? std::max(out_.aabb_max[a], h) : h;
        }
        any_ = true;
    }

    // An upright or flat rectangle in blocks: w along x (faces 0..3) or z (4, 5), h along z (0, 1) or y.
    void blocks(std::vector<uint8_t>& to, int32_t& count, int face, int64_t x, int64_t y, int64_t z, int64_t w, int64_t h, uint32_t l,
                bool alpha) {
        const int64_t u = unit_;
        const auto wide = [u](int64_t v) { return static_cast<int>(std::max<int64_t>(1, v / u)); };
        const uint32_t at = static_cast<uint32_t>(floor_div64(x, u) + kFineBias) | (static_cast<uint32_t>(floor_div64(z, u) + kFineBias) << 16);
        put(to, count, node_word0(0, fine(y), 0, face), node_word1(wide(w), wide(h), l, alpha, true) | kFine, kFineAll, at);
        bounds(x, y, z, x + (face <= 3 ? w : 0), y + (face <= 1 ? 0 : h), z + (face >= 4 ? w : face <= 1 ? h : 0));
    }
    void solid(int face, int64_t x, int64_t y, int64_t z, int64_t w, int64_t h, uint32_t l, bool alpha = false) {
        if (w > 0 && h > 0) blocks(out_.quads, out_.quad_count, face, x, y, z, w, h, l, alpha);
    }

    // The bands of a wall from `top` down to `bottom`: the top block, three blocks of what is under it, rock.
    template <class F>
    void strata(const cv_lod_column& c, int64_t bottom, int face, F&& band) {
        const int64_t y[4] = {c.top, std::max<int64_t>(bottom, int64_t{c.top} - 1), std::max<int64_t>(bottom, int64_t{c.top} - 4), bottom};
        const uint16_t id[3] = {c.top_id, c.under_id, fill_};
        for (int i = 0; i < 3; ++i) {
            if (y[i] > y[i + 1]) band(i, y[i], y[i + 1], layer(id[i], face));
        }
    }

    // Each cell's top at its exact height, its corners' normals from the four heights around them.
    void tops() {
        std::vector<uint32_t> normal(static_cast<size_t>(kCorners) * kCorners);
        const float inv = 1.0f / (2.0f * static_cast<float>(cell_));
        for (int z = 0; z < kCorners; ++z) {
            for (int x = 0; x < kCorners; ++x) {
                const auto h = [&](int dx, int dz) { return static_cast<float>(column(grid_, x + dx, z + dz).top); };
                const float gx = (h(0, -1) + h(0, 0) - h(-1, -1) - h(-1, 0)) * inv;
                const float gz = (h(-1, 0) + h(0, 0) - h(-1, -1) - h(0, -1)) * inv;
                normal[static_cast<size_t>(z * kCorners + x)] = slope_normal(gx, gz);
            }
        }
        const auto at = [&](int x, int z) { return normal[static_cast<size_t>(z * kCorners + x)]; };
        const auto even = [&](int x, int z) { return at(x, z) == at(x + 1, z) && at(x, z) == at(x, z + 1) && at(x, z) == at(x + 1, z + 1); };
        merge([&](int x, int z) { return !has_mouth(column(grid_, x, z), cell_); },
              [&](int x, int z, int u, int v) {   // one normal all over, so that merging loses nothing
                  const cv_lod_column& a = column(grid_, x, z);
                  const cv_lod_column& b = column(grid_, u, v);
                  return a.top == b.top && a.top_id == b.top_id && even(x, z) && even(u, v) && at(x, z) == at(u, v) && !has_mouth(b, cell_);
              },
              [&](int x, int z, int w, int h) {
                  const cv_lod_column& c = column(grid_, x, z);
                  put(out_.quads, out_.quad_count, node_word0(x, fine(c.top), z, 0), node_word1(w, h, layer(c.top_id, 0), false, true) | kFine,
                      at(x, z + h) | (at(x + w, z + h) << 16), at(x + w, z) | (at(x, z) << 16));
                  sheet_bounds(x, z, w, h, c.top);
              });
        for (int z = 0; z < kEdge; ++z) {
            for (int x = 0; x < kEdge; ++x) {
                if (has_mouth(column(grid_, x, z), cell_)) mouth(x, z);
            }
        }
    }

    void sheet_bounds(int x, int z, int w, int h, int64_t y) {
        bounds(int64_t{x} * cell_, y, int64_t{z} * cell_, int64_t{x + w} * cell_, y, int64_t{z + h} * cell_);
    }

    // Rectangles of cells that `same` allows to share one record.
    template <class Want, class Same, class Emit>
    void merge(Want&& want, Same&& same, Emit&& emit) {
        std::vector<uint8_t> done(static_cast<size_t>(kEdge) * kEdge, 0);
        const auto free = [&](int x, int z) { return done[static_cast<size_t>(z * kEdge + x)] == 0; };
        for (int z = 0; z < kEdge; ++z) {
            for (int x = 0; x < kEdge; ++x) {
                if (!free(x, z) || !want(x, z)) continue;
                int w = 1, h = 1;
                while (x + w < kEdge && free(x + w, z) && same(x, z, x + w, z)) ++w;
                for (; z + h < kEdge; ++h) {
                    bool row = true;
                    for (int i = 0; i < w && row; ++i) row = free(x + i, z + h) && same(x, z, x + i, z + h);
                    if (!row) break;
                }
                for (int v = z; v < z + h; ++v) std::fill_n(done.begin() + (v * kEdge + x), w, uint8_t{1});
                emit(x, z, w, h);
            }
        }
    }

    // A cave mouth inside a cell: a square pit as large as the mouth's share, the top as a rim around it.
    void mouth(int x, int z) {
        const cv_lod_column& c = column(grid_, x, z);
        const auto share = static_cast<float>(std::sqrt(static_cast<double>(static_cast<float>(c.mouth_share) / 255.0f)));
        const int side = std::max(1, std::min(cell_ - 1, static_cast<int>(static_cast<float>(cell_) * std::clamp(share, kMouthMin, kMouthMax))));
        const int a = (cell_ - side) / 2, b = a + side;
        const int64_t bx = int64_t{x} * cell_, bz = int64_t{z} * cell_, floor = mouth_floor(c);
        const uint32_t top = layer(c.top_id, 0);
        solid(0, bx, c.top, bz, a, cell_, top);
        solid(0, bx + b, c.top, bz, cell_ - b, cell_, top);
        solid(0, bx + a, c.top, bz, side, a, top);
        solid(0, bx + a, c.top, bz + b, side, cell_ - b, top);
        solid(0, bx + a, floor, bz + a, side, side, layer(fill_, 0));
        strata(c, floor, 2, [&](int, int64_t hi, int64_t lo, uint32_t l) {
            solid(5, bx + b, lo, bz + a, side, hi - lo, l);
            solid(4, bx + a, lo, bz + a, side, hi - lo, l);
            solid(2, bx + a, lo, bz + b, side, hi - lo, l);
            solid(3, bx + a, lo, bz + a, side, hi - lo, l);
        });
        if (!under_water(c) && c.mouth_water != CV_LOD_NONE && c.mouth_water > floor) {
            blocks(out_.water, out_.water_count, 0, bx + a, c.mouth_water, bz + a, side, side, layer(fluid_, 0), false);
        }
    }

    // Lit down to the lower neighbour; on the footprint's edges an unlit wall below that.
    void sides() {
        static constexpr int kFace[4] = {2, 3, 4, 5}, kDx[4] = {0, 0, 1, -1}, kDz[4] = {-1, 1, 0, 0};
        Side row[4][kEdge];
        for (int d = 0; d < 4; ++d) {
            const int face = kFace[d];
            const bool along_x = d < 2;
            const int last = d == 1 || d == 2 ? kEdge - 1 : 0;
            for (int line = 0; line < kEdge; ++line) {
                for (int u = 0; u < kEdge; ++u) {
                    for (auto& band : row) band[u] = Side{};
                    const cv_lod_column& c = column(grid_, along_x ? u : line, along_x ? line : u);
                    const cv_lod_column& n = column(grid_, (along_x ? u : line) + kDx[d], (along_x ? line : u) + kDz[d]);
                    const int64_t low = std::min(c.top, n.top);
                    if (low < c.top) {
                        // A cell of several blocks steps down as a hill, not as a cliff, unless the lower one was cut.
                        const bool cut = n.top_id != c.top_id && ((n.flags & CV_LOD_COLUMN_CUT) != 0 || n.top_id == c.under_id);
                        if (cell_ == 1 || cut) {
                            strata(c, low, face, [&](int i, int64_t hi, int64_t lo, uint32_t l) { row[i][u] = Side{hi, lo, l, true}; });
                        } else {
                            row[0][u] = Side{c.top, low, layer(c.top_id, face), true};
                        }
                    }
                    if (line == last) {
                        const int64_t bottom = std::max(min_y_, floor_div64(low - kWallDepth, 16) * 16);
                        if (low > bottom) row[3][u] = Side{low, bottom, layer(c.top_id, face), false};
                    }
                }
                for (const auto& band : row) {
                    for (int u = 0; u < kEdge;) {
                        const Side s = band[u];
                        int w = 1;
                        while (u + w < kEdge && band[u + w] == s) ++w;
                        if (s.top > s.bottom) side(face, along_x, line + (last != 0 ? 1 : 0), u, w, s);
                        u += w;
                    }
                }
            }
        }
    }

    void side(int face, bool along_x, int plane, int u, int w, const Side& s) {
        const int x = along_x ? u : plane, z = along_x ? plane : u;
        const int bottom = fine(s.bottom), height = fine(s.top) - bottom;
        if (height <= 0) return;
        put(out_.quads, out_.quad_count, node_word0(x, bottom, z, face), node_word1(w, height, s.layer, false, s.lit) | kFine, 0, 0);
        bounds(int64_t{x} * cell_, s.bottom, int64_t{z} * cell_, int64_t{along_x ? x + w : x} * cell_, s.top,
               int64_t{along_x ? z : z + w} * cell_);
    }

    void box(const cv_lod_box& b) {
        const uint32_t wall = layer(b.id, 2), top = (b.flags & CV_LOD_BOX_LYING) != 0 ? wall : layer(b.id, 0);
        const bool cut = (b.flags & CV_LOD_BOX_CUTOUT) != 0;
        const int64_t w = int64_t{b.x1} - b.x0, d = int64_t{b.z1} - b.z0, h = int64_t{b.y1} - b.y0;
        if ((b.flags & CV_LOD_BOX_TOP) != 0) solid(0, b.x0, b.y1, b.z0, w, d, top, cut);
        if ((b.flags & CV_LOD_BOX_BOTTOM) != 0) solid(1, b.x0, b.y0, b.z0, w, d, top, cut);
        solid(2, b.x0, b.y0, b.z0, w, h, wall, cut);
        solid(3, b.x0, b.y0, b.z1, w, h, wall, cut);
        solid(4, b.x1, b.y0, b.z0, d, h, wall, cut);
        solid(5, b.x0, b.y0, b.z0, d, h, wall, cut);
    }

    void water() {
        merge([&](int x, int z) { return under_water(column(grid_, x, z)); },
              [&](int x, int z, int u, int v) {
                  const cv_lod_column& b = column(grid_, u, v);
                  return under_water(b) && b.water == column(grid_, x, z).water;
              },
              [&](int x, int z, int w, int h) {
                  const int64_t y = column(grid_, x, z).water;
                  put(out_.water, out_.water_count, node_word0(x, fine(y), z, 0), node_word1(w, h, layer(fluid_, 0), false, true) | kFine, 0, 0);
                  sheet_bounds(x, z, w, h, y);
              });
    }

    const SurfaceGrid& grid_;
    const FaceLookup& faces_;
    MeshBuild& out_;
    int64_t min_y_, oy_;
    int cell_, unit_;
    uint16_t fill_, fluid_;
    std::unordered_map<uint32_t, uint32_t> layers_;
    bool any_ = false;
};

} // namespace

void measure_surface(SurfaceGrid& g) {
    g.high = INT64_MIN;
    for (int z = 0; z < kEdge; ++z) {
        for (int x = 0; x < kEdge; ++x) {
            const cv_lod_column& c = column(g, x, z);
            g.high = std::max<int64_t>(g.high, under_water(c) ? c.water : c.top);
        }
    }
    for (const cv_lod_box& b : g.boxes) g.high = std::max<int64_t>(g.high, b.y1);
    uint64_t h = hash_bytes(g.columns.data(), g.columns.size() * sizeof(cv_lod_column), 0x5355524641434531ull);
    h = mix64(h ^ hash_bytes(g.boxes.data(), g.boxes.size() * sizeof(cv_lod_box), g.boxes.size() + 1));
    g.digest = h == 0 ? 1 : h;
}

void mesh_surface(const SurfaceGrid& grid, const NodeKey& k, int64_t min_y, uint16_t fill, uint16_t fluid, const FaceLookup& faces,
                  MeshBuild& out) {
    out = MeshBuild{};
    out.key = k;
    out.digest = grid.digest;
    // The node of the highest thing carries the footprint: y then spans at most one node up and 1024 units down.
    if (floor_div64(grid.high, int64_t{kEdge} << k.level) != k.y) return;
    SurfaceMesher(grid, k, min_y, fill, fluid, faces, out).run();
}

void node_from_surface(NodeData& out, const NodeKey& k, const SurfaceGrid& grid, int64_t min_y, int64_t max_y, uint16_t air, uint16_t fill,
                       uint16_t fluid) {
    const int cell = 1 << k.level;
    const int64_t y0 = node_origin(k.y, k.level);
    out = NodeData{};
    out.key = k;
    out.complete = true;
    out.estimate = true;
    out.ids.assign(kCells, air);
    out.cells.assign(kCells, kAir);
    for (int z = 0; z < kEdge; ++z) {
        for (int x = 0; x < kEdge; ++x) {
            const cv_lod_column& c = column(grid, x, z);
            const bool open = has_mouth(c, cell) && c.mouth_share >= 128;   // more pit than ground
            const int64_t top = open ? mouth_floor(c) : c.top;
            const int64_t water = open && !under_water(c) ? c.mouth_water : c.water;
            // FULL (it may hide a neighbour's side at any level) only where the ground around is higher too.
            int64_t low = top;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) low = std::min<int64_t>(low, column(grid, x + dx, z + dz).top);
            }
            for (int y = 0; y < kEdge; ++y) {
                const int64_t b = y0 + int64_t{y} * cell;
                if (b >= max_y || b < min_y) continue;
                const auto i = static_cast<size_t>(cell_index(x, y, z));
                if ((top - b) * 2 >= cell) {
                    const bool exposed = (top - b - cell) * 2 < cell;
                    out.ids[i] = open ? fill : exposed ? c.top_id : top - (b + cell) <= 3 ? c.under_id : fill;
                    out.cells[i] = static_cast<uint8_t>(kSolid | (b + 2 * int64_t{cell} <= low ? kFull : 0));
                } else if (water != CV_LOD_NONE && (water - b) * 2 >= cell) {
                    out.ids[i] = fluid;
                    out.cells[i] = kFluid;
                }
            }
        }
    }
    // Boxes: a cell they fill to half or more.
    const int64_t y1 = y0 + (int64_t{kEdge} << k.level), across = int64_t{kEdge} << k.level;
    std::unordered_map<int, std::pair<int64_t, uint16_t>> part;
    const auto each = [cell](int64_t lo, int64_t hi, auto&& fn) {
        for (int64_t c = lo / cell; c * cell < hi; ++c) fn(static_cast<int>(c), std::min(hi, (c + 1) * cell) - std::max(lo, c * cell));
    };
    for (const cv_lod_box& b : grid.boxes) {
        const int64_t lo[3] = {std::max<int64_t>(b.x0, 0), std::max<int64_t>(b.y0, y0) - y0, std::max<int64_t>(b.z0, 0)};
        const int64_t hi[3] = {std::min<int64_t>(b.x1, across), std::min<int64_t>(b.y1, y1) - y0, std::min<int64_t>(b.z1, across)};
        if (lo[0] >= hi[0] || lo[1] >= hi[1] || lo[2] >= hi[2]) continue;
        each(lo[1], hi[1], [&](int y, int64_t ny) {
            each(lo[2], hi[2], [&](int z, int64_t nz) {
                each(lo[0], hi[0], [&](int x, int64_t nx) {
                    auto& p = part[cell_index(x, y, z)];
                    p.first += nx * ny * nz;
                    p.second = b.id;
                });
            });
        });
    }
    const int64_t volume = int64_t{cell} * cell * cell;
    for (const auto& [i, p] : part) {
        const auto at = static_cast<size_t>(i);
        if ((out.cells[at] & kClassMask) != kSolid && p.first * 2 >= volume) {
            out.cells[at] = kSolid;
            out.ids[at] = p.second;
        }
    }
    finalize(out);
}

} // namespace cenda::voxel::lod
