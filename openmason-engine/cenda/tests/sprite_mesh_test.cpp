// Cenda sprite mesh (co_sprite_mesh_*): sprite pixels -> an extruded, textured, closed mesh. Empty sprites, a single
// pixel (a closed box), a full rectangle (6 quads), an L shape, a ring (walls facing into the hole), merge vs no
// merge covering the same texels, closedness (edges paired by direction; exactly two triangles per edge on manifold
// sprites), the enclosed volume, winding against the normals, UV bounds = texel rectangles, bounds = the voxel union,
// the item sprites' layout, determinism, the output order and the error paths. A transition between two sprites is closed
// at every time and its picture holds both and the timing. Plain CHECKs.
//
// The -Z front (2026-12-04): fixtures/sprite_mesh/pre_minus_z_front.txt holds outputs of the old (+Z front) mesher,
// frozen before the change; the current mesher, given the same pixels with origin_x and center_z negated, must
// produce exactly those outputs turned half a turn about +Y (x -> -x, z -> -z on positions and normals) with every
// other array identical. Format: "case <name> <w> <h>", h "row <#.>" lines, "params <6 float bit patterns> <alpha>
// <flags>" (pixel_size_x/y, depth, origin_x/y, center_z as hex IEEE bits), then "pos|uv|nrm <n> <hex bits>..." and
// "idx|faces|dirs|texels <n> <ints>...".

#include "cenda/model.h"
#include "cenda/sprite_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <random>
#include <string>
#include <tuple>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

constexpr uint32_t OPAQUE_PX = 0xFF336699u;
constexpr uint32_t CLEAR_PX = 0x00FFFFFFu;

// A sprite from rows of '#' (opaque) and '.' (transparent), top row first.
struct Sprite {
    int32_t w = 0;
    int32_t h = 0;
    std::vector<uint32_t> px;

    static Sprite of(const std::vector<std::string>& rows) {
        Sprite s;
        s.h = static_cast<int32_t>(rows.size());
        s.w = rows.empty() ? 0 : static_cast<int32_t>(rows[0].size());
        for (const std::string& r : rows) {
            for (char c : r) s.px.push_back(c == '#' ? OPAQUE_PX : CLEAR_PX);
        }
        return s;
    }
    [[nodiscard]] bool opaque(int32_t x, int32_t y) const {
        return x >= 0 && y >= 0 && x < w && y < h &&
               px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] == OPAQUE_PX;
    }
};

struct Mesh {
    co_sprite_mesh_info info{};
    std::vector<float> pos, uv, nrm;
    std::vector<int32_t> idx, faces, dirs, texels;
};

template <typename T>
std::vector<T> array_of(const co_sprite_mesh* m, int32_t which) {
    const void* data = nullptr;
    const int64_t n = co_sprite_mesh_array(m, which, &data);
    CHECK(n >= 0);
    std::vector<T> out(static_cast<size_t>(n < 0 ? 0 : n));
    if (n > 0) std::memcpy(out.data(), data, out.size() * sizeof(T));
    return out;
}

co_sprite_mesh_params params(bool merge) {
    co_sprite_mesh_params p{};
    CHECK(co_sprite_mesh_default_params(&p) == CO_OK);
    p.pixel_size_x = 0.5f;
    p.pixel_size_y = 0.25f;
    p.depth = 0.125f;
    p.origin_x = -1.0f;
    p.origin_y = 2.0f;
    p.center_z = 0.5f;
    p.flags = merge ? 0 : CO_SPRITE_MESH_NO_MERGE;
    return p;
}

Mesh build(const Sprite& s, const co_sprite_mesh_params& p) {
    Mesh out;
    co_sprite_mesh* m = co_sprite_mesh_build(s.px.empty() ? nullptr : s.px.data(), s.w, s.h, &p);
    CHECK(m != nullptr);
    if (m == nullptr) {
        std::fprintf(stderr, "  build failed: %s\n", co_last_error());
        return out;
    }
    CHECK(co_sprite_mesh_info_get(m, &out.info) == CO_OK);
    out.pos = array_of<float>(m, CO_SPRITE_A_POSITIONS);
    out.uv = array_of<float>(m, CO_SPRITE_A_UVS);
    out.nrm = array_of<float>(m, CO_SPRITE_A_NORMALS);
    out.idx = array_of<int32_t>(m, CO_SPRITE_A_INDICES);
    out.faces = array_of<int32_t>(m, CO_SPRITE_A_TRI_FACE_IDS);
    out.dirs = array_of<int32_t>(m, CO_SPRITE_A_QUAD_DIRS);
    out.texels = array_of<int32_t>(m, CO_SPRITE_A_QUAD_TEXELS);
    co_sprite_mesh_destroy(m);
    return out;
}

using P3 = std::array<float, 3>;

P3 vertex(const Mesh& m, int32_t v) {
    const auto i = static_cast<size_t>(v) * 3;
    return {m.pos[i], m.pos[i + 1], m.pos[i + 2]};
}

std::array<double, 3> cross(const P3& a, const P3& b, const P3& c) {
    const double ux = double(b[0]) - a[0], uy = double(b[1]) - a[1], uz = double(b[2]) - a[2];
    const double vx = double(c[0]) - a[0], vy = double(c[1]) - a[1], vz = double(c[2]) - a[2];
    return {uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
}

// Array sizes, index / face id layout, quad order, winding against the normals.
void check_structure(const Mesh& m) {
    const int32_t q = m.info.quad_count;
    CHECK(m.info.vertex_count == 4 * q);
    CHECK(m.info.triangle_count == 2 * q);
    CHECK(m.pos.size() == static_cast<size_t>(12 * q));
    CHECK(m.uv.size() == static_cast<size_t>(8 * q));
    CHECK(m.nrm.size() == static_cast<size_t>(12 * q));
    CHECK(m.idx.size() == static_cast<size_t>(6 * q));
    CHECK(m.faces.size() == static_cast<size_t>(2 * q));
    CHECK(m.dirs.size() == static_cast<size_t>(q));
    CHECK(m.texels.size() == static_cast<size_t>(4 * q));
    int32_t sum = 0;
    for (int32_t d : m.info.dir_quads) sum += d;
    CHECK(sum == q);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_FRONT] == m.info.dir_quads[CO_SPRITE_DIR_BACK]);
    for (int32_t i = 0; i < q; ++i) {
        const auto s = static_cast<size_t>(i);
        CHECK(m.idx[6 * s] == 4 * i && m.idx[6 * s + 1] == 4 * i + 1 && m.idx[6 * s + 2] == 4 * i + 2);
        CHECK(m.idx[6 * s + 3] == 4 * i && m.idx[6 * s + 4] == 4 * i + 2 && m.idx[6 * s + 5] == 4 * i + 3);
        CHECK(m.faces[2 * s] == i && m.faces[2 * s + 1] == i);
        if (i > 0) CHECK(m.dirs[s - 1] <= m.dirs[s]);  // FRONT, BACK, RIGHT, LEFT, TOP, BOTTOM
    }
    for (size_t t = 0; t < m.idx.size() / 3; ++t) {
        const P3 a = vertex(m, m.idx[3 * t]), b = vertex(m, m.idx[3 * t + 1]), c = vertex(m, m.idx[3 * t + 2]);
        const auto n = cross(a, b, c);
        const size_t nv = static_cast<size_t>(m.idx[3 * t]) * 3;
        const double dot = n[0] * m.nrm[nv] + n[1] * m.nrm[nv + 1] + n[2] * m.nrm[nv + 2];
        const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        CHECK(len > 0.0);
        CHECK(std::fabs(dot - len) <= 1e-9 * std::max(1.0, len));  // CCW about the (unit, axis) normal
    }
}

// Every undirected edge (by exact corner positions): occurrences in each direction.
std::map<std::pair<P3, P3>, std::pair<int, int>> edge_use(const Mesh& m) {
    std::map<std::pair<P3, P3>, std::pair<int, int>> edges;
    for (size_t t = 0; t < m.idx.size() / 3; ++t) {
        for (size_t k = 0; k < 3; ++k) {
            const P3 a = vertex(m, m.idx[3 * t + k]);
            const P3 b = vertex(m, m.idx[3 * t + (k + 1) % 3]);
            if (a < b) {
                ++edges[{a, b}].first;
            } else {
                ++edges[{b, a}].second;
            }
        }
    }
    return edges;
}

// Closed and consistently wound: each edge used as often in one direction as in the other. strict: exactly once
// each way (two triangles per edge).
void check_closed(const Mesh& m, bool strict) {
    for (const auto& [edge, use] : edge_use(m)) {
        CHECK(use.first == use.second);
        if (strict) CHECK(use.first == 1 && use.second == 1);
    }
}

// The enclosed volume (divergence theorem; exact for a closed surface, T-junctions included).
double volume(const Mesh& m) {
    double v = 0.0;
    for (size_t t = 0; t < m.idx.size() / 3; ++t) {
        const P3 a = vertex(m, m.idx[3 * t]), b = vertex(m, m.idx[3 * t + 1]), c = vertex(m, m.idx[3 * t + 2]);
        v += (double(a[0]) * (double(b[1]) * c[2] - double(b[2]) * c[1]) -
              double(a[1]) * (double(b[0]) * c[2] - double(b[2]) * c[0]) +
              double(a[2]) * (double(b[0]) * c[1] - double(b[1]) * c[0])) / 6.0;
    }
    return v;
}

// Left edge (seen from the -Z front) of column c: columns run toward -X.
float gx(const co_sprite_mesh_params& p, int32_t c) { return p.origin_x - static_cast<float>(c) * p.pixel_size_x; }
float gline(const co_sprite_mesh_params& p, int32_t k) { return p.origin_y + static_cast<float>(k) * p.pixel_size_y; }

// UVs: per quad the UV bounds are the texel rectangle / size; front/back corners sample the texel under them; a
// wall's texel strip is 1 wide across the depth and lies on opaque pixels with a transparent neighbour.
void check_uvs(const Sprite& s, const Mesh& m, const co_sprite_mesh_params& p) {
    const float zf = p.center_z - p.depth * 0.5f;  // the front faces -Z
    for (size_t q = 0; q < m.dirs.size(); ++q) {
        const int32_t x0 = m.texels[4 * q], y0 = m.texels[4 * q + 1], x1 = m.texels[4 * q + 2],
                      y1 = m.texels[4 * q + 3];
        CHECK(0 <= x0 && x0 < x1 && x1 <= s.w && 0 <= y0 && y0 < y1 && y1 <= s.h);
        float umin = 2, umax = -1, vmin = 2, vmax = -1;
        for (size_t c = 0; c < 4; ++c) {
            const float u = m.uv[8 * q + 2 * c], v = m.uv[8 * q + 2 * c + 1];
            umin = std::min(umin, u);
            umax = std::max(umax, u);
            vmin = std::min(vmin, v);
            vmax = std::max(vmax, v);
        }
        CHECK(umin == static_cast<float>(x0) / static_cast<float>(s.w));
        CHECK(umax == static_cast<float>(x1) / static_cast<float>(s.w));
        CHECK(vmin == static_cast<float>(y0) / static_cast<float>(s.h));
        CHECK(vmax == static_cast<float>(y1) / static_cast<float>(s.h));
        const int32_t dir = m.dirs[q];
        for (int32_t y = y0; y < y1; ++y) {
            for (int32_t x = x0; x < x1; ++x) CHECK(s.opaque(x, y));
        }
        if (dir == CO_SPRITE_DIR_FRONT || dir == CO_SPRITE_DIR_BACK) {
            for (size_t c = 0; c < 4; ++c) {  // corner position -> texel coordinate == its UV * size
                const size_t v = (4 * q + c) * 3;
                const double tx = (double(p.origin_x) - m.pos[v]) / p.pixel_size_x;
                const double ty = s.h - (double(m.pos[v + 1]) - p.origin_y) / p.pixel_size_y;
                CHECK(std::fabs(tx - double(m.uv[8 * q + 2 * c]) * s.w) < 1e-4);
                CHECK(std::fabs(ty - double(m.uv[8 * q + 2 * c + 1]) * s.h) < 1e-4);
                CHECK(m.pos[v + 2] == (dir == CO_SPRITE_DIR_FRONT ? zf : p.center_z + p.depth * 0.5f));
            }
        } else {
            const bool column = dir == CO_SPRITE_DIR_RIGHT || dir == CO_SPRITE_DIR_LEFT;
            CHECK(column ? x1 - x0 == 1 : y1 - y0 == 1);
            const int32_t dx = dir == CO_SPRITE_DIR_RIGHT ? 1 : dir == CO_SPRITE_DIR_LEFT ? -1 : 0;
            const int32_t dy = dir == CO_SPRITE_DIR_TOP ? -1 : dir == CO_SPRITE_DIR_BOTTOM ? 1 : 0;
            for (int32_t y = y0; y < y1; ++y) {
                for (int32_t x = x0; x < x1; ++x) CHECK(!s.opaque(x + dx, y + dy));
            }
        }
    }
}

// Texels covered per direction (each opaque texel exactly once by front and once by back; each wall texel-edge once).
std::map<std::tuple<int32_t, int32_t, int32_t>, int> coverage(const Mesh& m) {
    std::map<std::tuple<int32_t, int32_t, int32_t>, int> cov;
    for (size_t q = 0; q < m.dirs.size(); ++q) {
        for (int32_t y = m.texels[4 * q + 1]; y < m.texels[4 * q + 3]; ++y) {
            for (int32_t x = m.texels[4 * q]; x < m.texels[4 * q + 2]; ++x) ++cov[{m.dirs[q], x, y}];
        }
    }
    return cov;
}

void check_coverage(const Sprite& s, const Mesh& m) {
    const auto cov = coverage(m);
    int32_t expected_entries = 0;
    for (int32_t y = 0; y < s.h; ++y) {
        for (int32_t x = 0; x < s.w; ++x) {
            if (!s.opaque(x, y)) continue;
            const bool faces[6] = {true, true, !s.opaque(x + 1, y), !s.opaque(x - 1, y), !s.opaque(x, y - 1),
                                   !s.opaque(x, y + 1)};
            for (int32_t d = 0; d < 6; ++d) {
                const auto it = cov.find({d, x, y});
                if (faces[d]) {
                    ++expected_entries;
                    CHECK(it != cov.end() && it->second == 1);
                } else {
                    CHECK(it == cov.end());
                }
            }
        }
    }
    CHECK(static_cast<int32_t>(cov.size()) == expected_entries);
}

void check_bounds(const Sprite& s, const Mesh& m, const co_sprite_mesh_params& p) {
    int32_t minx = s.w, maxx = -1, miny = s.h, maxy = -1;
    for (int32_t y = 0; y < s.h; ++y) {
        for (int32_t x = 0; x < s.w; ++x) {
            if (!s.opaque(x, y)) continue;
            minx = std::min(minx, x);
            maxx = std::max(maxx, x);
            miny = std::min(miny, y);
            maxy = std::max(maxy, y);
        }
    }
    CHECK(m.info.bounds_min[0] == gx(p, maxx + 1));
    CHECK(m.info.bounds_max[0] == gx(p, minx));
    CHECK(m.info.bounds_min[1] == gline(p, s.h - 1 - maxy));
    CHECK(m.info.bounds_max[1] == gline(p, s.h - miny));
    CHECK(m.info.bounds_min[2] == p.center_z - p.depth * 0.5f);
    CHECK(m.info.bounds_max[2] == p.center_z + p.depth * 0.5f);
}

// Every property that holds for any sprite, in both modes.
void check_all(const Sprite& s, bool manifold) {
    int32_t opaque = 0;
    for (int32_t y = 0; y < s.h; ++y) {
        for (int32_t x = 0; x < s.w; ++x) opaque += s.opaque(x, y) ? 1 : 0;
    }
    for (bool merge : {true, false}) {
        const auto p = params(merge);
        const Mesh m = build(s, p);
        CHECK(m.info.opaque_pixels == opaque);
        CHECK(m.info.width == s.w && m.info.height == s.h);
        check_structure(m);
        check_uvs(s, m, p);
        check_coverage(s, m);
        if (opaque > 0) check_bounds(s, m, p);
        const double expected = double(opaque) * p.pixel_size_x * p.pixel_size_y * p.depth;
        CHECK(std::fabs(volume(m) - expected) < 1e-6 * std::max(1.0, expected));
        if (!merge) check_closed(m, manifold);
    }
}

void test_empty() {
    const Sprite clear = Sprite::of({"...", "..."});
    for (bool merge : {true, false}) {
        const Mesh m = build(clear, params(merge));
        CHECK(m.info.quad_count == 0 && m.info.vertex_count == 0 && m.info.opaque_pixels == 0);
        CHECK(m.pos.empty() && m.idx.empty() && m.dirs.empty());
        CHECK(m.info.bounds_min[0] == 0.0f && m.info.bounds_max[2] == 0.0f);
    }
    // Zero size: no pixels needed, still a (empty) result.
    co_sprite_mesh* z = co_sprite_mesh_build(nullptr, 0, 0, nullptr);
    CHECK(z != nullptr);
    co_sprite_mesh_info info{};
    CHECK(co_sprite_mesh_info_get(z, &info) == CO_OK && info.quad_count == 0);
    const void* data = &info;
    CHECK(co_sprite_mesh_array(z, CO_SPRITE_A_POSITIONS, &data) == 0 && data == nullptr);
    co_sprite_mesh_destroy(z);
    co_sprite_mesh* z2 = co_sprite_mesh_build(nullptr, 5, 0, nullptr);
    CHECK(z2 != nullptr);
    co_sprite_mesh_destroy(z2);
}

void test_single_pixel() {
    const Sprite s = Sprite::of({"#"});
    for (bool merge : {true, false}) {
        const Mesh m = build(s, params(merge));
        CHECK(m.info.quad_count == 6);
        for (int32_t d = 0; d < 6; ++d) CHECK(m.info.dir_quads[d] == 1);
        for (int32_t q = 0; q < 6; ++q) CHECK(m.dirs[static_cast<size_t>(q)] == q);
        check_closed(m, true);
        // Only 8 distinct corners: a box.
        std::map<P3, int> corners;
        for (int32_t v = 0; v < m.info.vertex_count; ++v) ++corners[vertex(m, v)];
        CHECK(corners.size() == 8);
        for (const auto& [c, n] : corners) CHECK(n == 3);
    }
    check_all(s, true);
}

void test_full_rect() {
    const Sprite s = Sprite::of({"#####", "#####", "#####"});
    const Mesh m = build(s, params(true));
    CHECK(m.info.quad_count == 6);
    for (int32_t d = 0; d < 6; ++d) CHECK(m.info.dir_quads[d] == 1);
    // The front quad covers the whole texture.
    CHECK(m.texels[0] == 0 && m.texels[1] == 0 && m.texels[2] == 5 && m.texels[3] == 3);
    // Front: bottom-left uv (0,1), bottom-right (1,1), top-right (1,0), top-left (0,0).
    const std::vector<float> front_uv(m.uv.begin(), m.uv.begin() + 8);
    CHECK((front_uv == std::vector<float>{0, 1, 1, 1, 1, 0, 0, 0}));
    check_closed(m, false);
    const Mesh n = build(s, params(false));
    CHECK(n.info.quad_count == 15 * 2 + 3 + 3 + 5 + 5);
    check_all(s, true);
}

void test_l_shape() {
    const Sprite s = Sprite::of({"#..", "#..", "###"});
    const Mesh m = build(s, params(true));
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_FRONT] == 2);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_BACK] == 2);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_RIGHT] == 2);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_LEFT] == 1);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_TOP] == 2);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_BOTTOM] == 1);
    CHECK(m.info.quad_count == 10);
    // Greedy order: the column (0,0)-(1,3) first (width 1, then down), then the row remainder (1,2)-(3,3).
    CHECK(m.texels[0] == 0 && m.texels[1] == 0 && m.texels[2] == 1 && m.texels[3] == 3);
    CHECK(m.texels[4] == 1 && m.texels[5] == 2 && m.texels[6] == 3 && m.texels[7] == 3);
    const Mesh n = build(s, params(false));
    CHECK(n.info.quad_count == 5 * 2 + 12);
    check_all(s, true);
}

void test_hole() {
    const Sprite s = Sprite::of({"###", "#.#", "###"});
    const auto p = params(true);
    const Mesh m = build(s, p);
    CHECK(m.info.dir_quads[CO_SPRITE_DIR_FRONT] == 4);
    CHECK(m.info.quad_count == 4 + 4 + 8);
    // The four inner walls face the hole's centre.
    const float hx = gx(p, 1) - p.pixel_size_x * 0.5f;
    const float hy = gline(p, 1) + p.pixel_size_y * 0.5f;
    int inner = 0;
    for (size_t q = 0; q < m.dirs.size(); ++q) {
        if (m.dirs[q] < CO_SPRITE_DIR_RIGHT) continue;
        double cx = 0, cy = 0;
        for (size_t c = 0; c < 4; ++c) {
            cx += m.pos[(4 * q + c) * 3] / 4.0;
            cy += m.pos[(4 * q + c) * 3 + 1] / 4.0;
        }
        const double dist = std::fabs(cx - hx) / p.pixel_size_x + std::fabs(cy - hy) / p.pixel_size_y;
        if (dist > 0.75) continue;  // an outer wall
        ++inner;
        const size_t nv = 4 * q * 3;
        CHECK((hx - cx) * m.nrm[nv] + (hy - cy) * m.nrm[nv + 1] > 0.0);
    }
    CHECK(inner == 4);
    check_all(s, true);
}

void test_diagonal() {
    // Pixels touching only at a corner: closed and paired, but that edge carries four triangles.
    const Sprite s = Sprite::of({"#.", ".#"});
    check_all(s, false);
    const Mesh n = build(s, params(false));
    int four = 0;
    for (const auto& [edge, use] : edge_use(n)) four += use.first == 2 ? 1 : 0;
    CHECK(four == 1);
}

bool manifold(const Sprite& s) {
    for (int32_t y = 0; y + 1 < s.h; ++y) {
        for (int32_t x = 0; x + 1 < s.w; ++x) {
            const bool a = s.opaque(x, y), b = s.opaque(x + 1, y), c = s.opaque(x, y + 1), d = s.opaque(x + 1, y + 1);
            if ((a && d && !b && !c) || (b && c && !a && !d)) return false;
        }
    }
    return true;
}

void test_random() {
    std::mt19937 rng(1234);
    for (int iter = 0; iter < 200; ++iter) {
        Sprite s;
        s.w = 1 + static_cast<int32_t>(rng() % 12);
        s.h = 1 + static_cast<int32_t>(rng() % 12);
        const auto density = static_cast<uint32_t>(rng() % 100);
        for (int32_t i = 0; i < s.w * s.h; ++i) s.px.push_back(static_cast<uint32_t>(rng() % 100) < density ? OPAQUE_PX : CLEAR_PX);
        check_all(s, manifold(s));
        // Merge vs no merge: the same covered area per direction.
        const Mesh a = build(s, params(true));
        const Mesh b = build(s, params(false));
        CHECK(coverage(a) == coverage(b));
        CHECK(a.info.quad_count <= b.info.quad_count);
        // Deterministic.
        const Mesh c = build(s, params(true));
        CHECK(a.pos == c.pos && a.uv == c.uv && a.idx == c.idx && a.texels == c.texels);
    }
}

void test_alpha_threshold() {
    Sprite s;
    s.w = 3;
    s.h = 1;
    s.px = {0x09FFFFFFu, 0x0AFFFFFFu, 0xFF000000u};
    auto p = params(true);
    p.alpha_threshold = 10;
    Mesh m = build(s, p);
    CHECK(m.info.opaque_pixels == 2);
    CHECK(m.texels[0] == 1 && m.texels[2] == 3);
    p.alpha_threshold = 0;
    m = build(s, p);
    CHECK(m.info.opaque_pixels == 3);
    p.alpha_threshold = 256;
    m = build(s, p);
    CHECK(m.info.opaque_pixels == 0 && m.info.quad_count == 0);
}

// Open Mason's item sprite layout (front -Z): the cell of (x, y) of a w x h sprite centred at ((w s)/2 - x s, -(h s)/2 +
// (h-1-y) s + 0.3, 0) with edge s = 0.02.
void test_sprite_voxels_layout() {
    const float s = 0.02f;
    const int32_t w = 16, h = 16;
    Sprite sp;
    sp.w = w;
    sp.h = h;
    sp.px.assign(static_cast<size_t>(w * h), CLEAR_PX);
    sp.px[static_cast<size_t>(3 * w + 5)] = OPAQUE_PX;  // pixel (5, 3)
    co_sprite_mesh_params p{};
    co_sprite_mesh_default_params(&p);
    p.pixel_size_x = p.pixel_size_y = p.depth = s;
    p.origin_x = (static_cast<float>(w) * s) / 2.0f + s / 2.0f;
    p.origin_y = -(static_cast<float>(h) * s) / 2.0f - s / 2.0f + 0.3f;
    p.center_z = 0.0f;
    const Mesh m = build(sp, p);
    CHECK(m.info.quad_count == 6);
    const float cx = (static_cast<float>(w) * s) / 2.0f - 5.0f * s;
    const float cy = -(static_cast<float>(h) * s) / 2.0f + static_cast<float>(h - 1 - 3) * s + 0.3f;
    CHECK(std::fabs(m.info.bounds_min[0] - (cx - s / 2)) < 1e-6f && std::fabs(m.info.bounds_max[0] - (cx + s / 2)) < 1e-6f);
    CHECK(std::fabs(m.info.bounds_min[1] - (cy - s / 2)) < 1e-6f && std::fabs(m.info.bounds_max[1] - (cy + s / 2)) < 1e-6f);
    CHECK(std::fabs(m.info.bounds_min[2] + s / 2) < 1e-7f && std::fabs(m.info.bounds_max[2] - s / 2) < 1e-7f);
}

void test_errors() {
    const uint32_t px[1] = {OPAQUE_PX};
    co_sprite_mesh_params p{};
    co_sprite_mesh_default_params(&p);
    CHECK(co_sprite_mesh_build(px, -1, 1, &p) == nullptr && std::strlen(co_last_error()) > 0);
    CHECK(co_sprite_mesh_build(nullptr, 1, 1, &p) == nullptr);
    auto bad = p;
    bad.depth = 0.0f;
    CHECK(co_sprite_mesh_build(px, 1, 1, &bad) == nullptr);
    bad = p;
    bad.pixel_size_x = NAN;
    CHECK(co_sprite_mesh_build(px, 1, 1, &bad) == nullptr);
    bad = p;
    bad.origin_y = INFINITY;
    CHECK(co_sprite_mesh_build(px, 1, 1, &bad) == nullptr);
    bad = p;
    bad.alpha_threshold = 257;
    CHECK(co_sprite_mesh_build(px, 1, 1, &bad) == nullptr);
    bad = p;
    bad.flags = 2;
    CHECK(co_sprite_mesh_build(px, 1, 1, &bad) == nullptr);
    CHECK(co_sprite_mesh_build(px, 100000, 100000, &p) == nullptr);
    CHECK(std::string(co_last_error()).find("MAX_PIXELS") != std::string::npos);
    CHECK(co_sprite_mesh_default_params(nullptr) == CO_ERR_ARG);
    co_sprite_mesh* m = co_sprite_mesh_build(px, 1, 1, nullptr);  // NULL params = defaults
    CHECK(m != nullptr);
    CHECK(std::strlen(co_last_error()) == 0);
    CHECK(co_sprite_mesh_array(m, 99, nullptr) == -1);
    CHECK(co_sprite_mesh_array(nullptr, CO_SPRITE_A_UVS, nullptr) == -1);
    CHECK(co_sprite_mesh_info_get(nullptr, nullptr) == CO_ERR_ARG);
    co_sprite_mesh_info info{};
    CHECK(co_sprite_mesh_info_get(m, &info) == CO_OK);
    CHECK(info.bounds_min[0] == -1.0f && info.bounds_max[0] == 0.0f && info.bounds_max[2] == 0.5f);
    // Default params, one pixel: the front quad lies at z = -0.5 and faces -Z, the image's right wall faces -X.
    const void* nrm = nullptr;
    CHECK(co_sprite_mesh_array(m, CO_SPRITE_A_NORMALS, &nrm) == 72);
    const auto* n = static_cast<const float*>(nrm);
    CHECK(n[0] == 0.0f && n[1] == 0.0f && n[2] == -1.0f);           // FRONT
    CHECK(n[12] == 0.0f && n[13] == 0.0f && n[14] == 1.0f);         // BACK
    CHECK(n[24] == -1.0f && n[25] == 0.0f && n[26] == 0.0f);        // RIGHT
    CHECK(n[36] == 1.0f && n[37] == 0.0f && n[38] == 0.0f);         // LEFT
    co_sprite_mesh_destroy(m);
    co_sprite_mesh_destroy(nullptr);
}

float from_bits(uint32_t b) {
    float f;
    std::memcpy(&f, &b, sizeof f);
    return f;
}

// The frozen +Z-front outputs: new output (origin_x, center_z negated) == old turned half a turn about +Y.
void test_frozen_half_turn() {
    std::ifstream in(std::string(CENDA_SPRITE_FIXTURES) + "/pre_minus_z_front.txt");
    CHECK(in.good());
    std::string line;
    int cases = 0;
    while (std::getline(in, line)) {
        std::istringstream head(line);
        std::string tag, name;
        int32_t w = 0, h = 0;
        head >> tag >> name >> w >> h;
        if (tag != "case") continue;
        std::vector<std::string> rows;
        for (int32_t y = 0; y < h; ++y) {
            std::getline(in, line);
            rows.push_back(line.substr(4));
        }
        const Sprite s = Sprite::of(rows);
        std::getline(in, line);
        std::istringstream ps(line);
        ps >> tag;
        uint32_t bits[6];
        for (uint32_t& b : bits) ps >> std::hex >> b;
        co_sprite_mesh_params old{};
        ps >> std::dec >> old.alpha_threshold >> old.flags;
        old.pixel_size_x = from_bits(bits[0]);
        old.pixel_size_y = from_bits(bits[1]);
        old.depth = from_bits(bits[2]);
        old.origin_x = from_bits(bits[3]);
        old.origin_y = from_bits(bits[4]);
        old.center_z = from_bits(bits[5]);
        Mesh want;
        for (int a = 0; a < 7; ++a) {
            std::getline(in, line);
            std::istringstream as(line);
            size_t n = 0;
            as >> tag >> n;
            if (tag == "pos" || tag == "uv" || tag == "nrm") {
                std::vector<float> v(n);
                for (float& f : v) {
                    uint32_t b = 0;
                    as >> std::hex >> b;
                    f = from_bits(b);
                }
                (tag == "pos" ? want.pos : tag == "uv" ? want.uv : want.nrm) = v;
            } else {
                std::vector<int32_t> v(n);
                for (int32_t& i : v) as >> i;
                (tag == "idx" ? want.idx : tag == "faces" ? want.faces : tag == "dirs" ? want.dirs : want.texels) = v;
            }
        }
        co_sprite_mesh_params p = old;
        p.origin_x = -old.origin_x;
        p.center_z = -old.center_z;
        const Mesh m = build(s, p);
        bool same = m.pos.size() == want.pos.size() && m.nrm.size() == want.nrm.size();
        for (size_t i = 0; same && i < m.pos.size(); ++i) {
            const float turned = (i % 3 == 1) ? want.pos[i] : -want.pos[i];
            same = m.pos[i] == turned;
        }
        for (size_t i = 0; same && i < m.nrm.size(); ++i) {
            const float turned = (i % 3 == 1) ? want.nrm[i] : -want.nrm[i];
            same = m.nrm[i] == turned;
        }
        if (!same) std::fprintf(stderr, "  frozen case %s: positions / normals are not the old ones turned\n", name.c_str());
        CHECK(same);
        CHECK(m.uv == want.uv);
        CHECK(m.idx == want.idx);
        CHECK(m.faces == want.faces);
        CHECK(m.dirs == want.dirs);
        CHECK(m.texels == want.texels);
        check_structure(m);
        check_uvs(s, m, p);
        check_coverage(s, m);
        check_bounds(s, m, p);
        ++cases;
    }
    CHECK(cases == 10);
}

// The model of a mesh: every quad a face of the one material, showing exactly the texels it lies on.
void test_write() {
    const std::array<uint32_t, 8> argb = {0xFF000000, 0xFF000000, 0, 0, 0xFF000000, 0, 0, 0};
    co_sprite_mesh_params p{};
    CHECK(co_sprite_mesh_default_params(&p) == CO_OK);
    p.pixel_size_x = p.pixel_size_y = 0.5f;
    CHECK(co_sprite_mesh_centre(&p, 4, 2, 0.25f, 1.0f) == CO_OK && p.origin_x == 1.0f && p.origin_y == 0.25f);
    co_sprite_mesh* m = co_sprite_mesh_build(argb.data(), 4, 2, &p);
    co_sprite_mesh_info info{};
    co_sprite_mesh_info_get(m, &info);
    const uint8_t png[4] = {1, 2, 3, 4};  // kept as it is
    co_bytes* bytes = co_sprite_mesh_write(m, "  ", "CUTOUT", png, 4);
    CHECK(bytes != nullptr);
    co_doc* doc = co_doc_read(co_bytes_data(bytes), co_bytes_size(bytes), nullptr);
    CHECK(doc != nullptr);
    if (doc != nullptr) {
        CHECK(std::string(co_doc_get_string(doc, CO_FIELD_OBJECT_NAME)) == "sprite");
        co_material material{};
        CHECK(co_doc_materials_get(doc, &material, 1) == 1);
        CHECK(material.material_id == CO_SPRITE_MATERIAL && std::string(material.render_layer) == "CUTOUT");
        CHECK(std::string(material.texture_file) == CO_SPRITE_MATERIAL_FILE);
        std::vector<co_face_mapping> faces(static_cast<size_t>(info.quad_count));
        CHECK(co_doc_face_mappings_get(doc, faces.data(), info.quad_count) == info.quad_count);
        const void* data = nullptr;
        co_sprite_mesh_array(m, CO_SPRITE_A_QUAD_TEXELS, &data);
        const auto* texels = static_cast<const int32_t*>(data);
        for (size_t q = 0; q < faces.size(); q++) {
            CHECK(faces[q].face_id == static_cast<int32_t>(q) && faces[q].material_id == CO_SPRITE_MATERIAL);
            CHECK(faces[q].u0 * 4 == static_cast<float>(texels[q * 4]) && faces[q].v0 * 2 == static_cast<float>(texels[q * 4 + 1]));
            CHECK(faces[q].u1 * 4 == static_cast<float>(texels[q * 4 + 2]) && faces[q].v1 * 2 == static_cast<float>(texels[q * 4 + 3]));
        }
    }
    co_doc_destroy(doc);
    co_bytes_destroy(bytes);
    CHECK(co_sprite_mesh_write(m, "x", "OPAQUE", nullptr, 0) == nullptr && co_last_error()[0] != '\0');
    CHECK(co_sprite_mesh_write(nullptr, "x", "OPAQUE", png, 4) == nullptr);
    co_sprite_mesh_destroy(m);
}

}  // namespace

// ---- transitions ----------------------------------------------------------------------------------------------------

struct Texel {
    bool from = false, to = false;
    double start = 0;
    // sprite_mesh.h: gone, or there, from half way on.
    [[nodiscard]] bool there(double t, double length) const {
        double s = std::min(std::max((t - start) / length, 0.0), 1.0);
        s = s * s * (3 - 2 * s);
        return s >= 0.5 ? to : from;
    }
};

// Whatever the time, the walls and faces of the texels that are there enclose them.
void test_transition() {
    std::mt19937 rng(77);
    for (int iter = 0; iter < 60; ++iter) {
        const bool merge = iter % 2 == 0;
        const int32_t fw = 1 + static_cast<int32_t>(rng() % 9), fh = 1 + static_cast<int32_t>(rng() % 9);
        const int32_t tw = 1 + static_cast<int32_t>(rng() % 9), th = 1 + static_cast<int32_t>(rng() % 9);
        const int32_t w = std::max(fw, tw), h = std::max(fh, th);
        const auto pixels = [&](int32_t pw, int32_t ph) {
            std::vector<uint32_t> out(static_cast<size_t>(pw * ph));
            for (uint32_t& p : out) p = static_cast<uint32_t>((rng() % 3 == 0 ? rng() % 10 : 10 + rng() % 246) << 24 | (rng() & 0xFFFFFFu));
            return out;
        };
        const std::vector<uint32_t> from = pixels(fw, fh), to = pixels(tw, th);
        const float length = 0.4f;
        std::vector<float> starts(static_cast<size_t>(w * h));
        for (float& s : starts) s = static_cast<float>(rng() % 1000) / 999.0f * (1.0f - length);
        const co_sprite_transition desc{from.data(), to.data(), fw, fh, tw, th, starts.data(), length, 0};
        const co_sprite_mesh_params p = params(merge);
        co_sprite_mesh* m = co_sprite_mesh_build_transition(&desc, &p);
        CHECK(m != nullptr);
        if (m == nullptr) return;
        co_sprite_mesh_info info{};
        co_sprite_mesh_info_get(m, &info);
        CHECK(info.width == w && info.height == h);

        const std::vector<uint32_t> picture = array_of<uint32_t>(m, CO_SPRITE_A_PICTURE);
        CHECK(picture.size() == static_cast<size_t>(w * h * 3));
        std::vector<Texel> texels(static_cast<size_t>(w * h));
        int either = 0;
        for (int32_t y = 0; y < h; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                const auto i = static_cast<size_t>(y * w + x);
                const auto pixel = [&](const std::vector<uint32_t>& s, int32_t sw, int32_t sh) {
                    const int32_t sx = x - (w - sw) / 2, sy = y - (h - sh) / 2;
                    const uint32_t v = sx < 0 || sy < 0 || sx >= sw || sy >= sh ? 0 : s[static_cast<size_t>(sy * sw + sx)];
                    return (v >> 24) >= 10 ? v : 0u;
                };
                const uint32_t a = pixel(from, fw, fh), b = pixel(to, tw, th);
                CHECK(picture[i] == a && picture[static_cast<size_t>(w * h) + i] == b);
                const uint32_t timing = picture[2 * static_cast<size_t>(w * h) + i];
                const uint32_t start = timing >> 8 & 0xFFFFu, len = (timing & 0xFFu) << 8 | timing >> 24;
                CHECK(std::abs(start / 65535.0 - static_cast<double>(starts[i])) < 1e-5 && std::abs(len / 65535.0 - 0.4) < 1e-5);
                texels[i] = {a != 0, b != 0, start / 65535.0};
                either += a != 0 || b != 0;
            }
        }
        CHECK(info.opaque_pixels == either);

        const std::vector<int32_t> dirs = array_of<int32_t>(m, CO_SPRITE_A_QUAD_DIRS);
        const std::vector<int32_t> rects = array_of<int32_t>(m, CO_SPRITE_A_QUAD_TEXELS);
        std::map<std::tuple<int32_t, int32_t, int32_t>, int> quads;  // (dir, x, y)
        for (size_t q = 0; q < dirs.size(); ++q) {
            for (int32_t y = rects[4 * q + 1]; y < rects[4 * q + 3]; ++y) {
                for (int32_t x = rects[4 * q]; x < rects[4 * q + 2]; ++x) ++quads[{dirs[q], x, y}];
            }
        }
        static constexpr int kStep[6][2] = {{0, 0}, {0, 0}, {1, 0}, {-1, 0}, {0, -1}, {0, 1}};
        for (int32_t y = 0; y < h; ++y) {
            for (int32_t x = 0; x < w; ++x) {
                const Texel& texel = texels[static_cast<size_t>(y * w + x)];
                for (int32_t d = 0; d < CO_SPRITE_DIR_COUNT; ++d) {
                    const int32_t nx = x + kStep[d][0], ny = y + kStep[d][1];
                    const bool inside = nx >= 0 && ny >= 0 && nx < w && ny < h;
                    const Texel none;
                    const Texel& next = d < 2 || !inside ? none : texels[static_cast<size_t>(ny * w + nx)];
                    const auto at = quads.find({d, x, y});
                    const int have = at == quads.end() ? 0 : at->second;
                    CHECK(have <= 1);
                    if (!texel.from && !texel.to) CHECK(have == 0);
                    if (next.from && next.to) CHECK(have == 0);  // never seen
                    for (int step = 0; step <= 50; ++step) {
                        const double t = step / 50.0;
                        if (texel.there(t, 0.4) && !next.there(t, 0.4)) CHECK(have == 1);
                    }
                }
            }
        }
        co_sprite_mesh_destroy(m);
    }

    // A sprite that turns into itself has the walls of a plain one; a plain one has no picture.
    const Sprite s = Sprite::of({"##.", ".##"});
    const std::vector<float> starts(6, 0.5f);
    const co_sprite_mesh_params p = params(true);
    co_sprite_transition desc{s.px.data(), s.px.data(), 3, 2, 3, 2, starts.data(), 0.5f, 0};
    co_sprite_mesh* same = co_sprite_mesh_build_transition(&desc, &p);
    co_sprite_mesh* plain = co_sprite_mesh_build(s.px.data(), 3, 2, &p);
    CHECK(array_of<float>(same, CO_SPRITE_A_POSITIONS) == array_of<float>(plain, CO_SPRITE_A_POSITIONS));
    CHECK(co_sprite_mesh_array(plain, CO_SPRITE_A_PICTURE, nullptr) == 0);
    co_sprite_mesh_destroy(same);
    co_sprite_mesh_destroy(plain);

    desc.length = 0.6f;  // the last texels would not be done at 1
    CHECK(co_sprite_mesh_build_transition(&desc, &p) == nullptr && std::string(co_last_error()).find("start") != std::string::npos);
    desc.length = 0.0f;
    CHECK(co_sprite_mesh_build_transition(&desc, &p) == nullptr);
    desc.length = 0.5f;
    desc.starts = nullptr;
    CHECK(co_sprite_mesh_build_transition(&desc, &p) == nullptr);
    CHECK(co_sprite_mesh_build_transition(nullptr, &p) == nullptr);
}

int main() {
    test_transition();
    test_empty();
    test_single_pixel();
    test_full_rect();
    test_l_shape();
    test_hole();
    test_diagonal();
    test_random();
    test_alpha_threshold();
    test_sprite_voxels_layout();
    test_errors();
    test_write();
    test_frozen_half_turn();
    if (failures != 0) {
        std::fprintf(stderr, "sprite_mesh: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("sprite_mesh: all checks passed\n");
    return 0;
}
