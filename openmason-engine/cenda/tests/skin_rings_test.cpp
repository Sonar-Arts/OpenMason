// skin_rings ctest (OpenMason #180): cr_skin_normal_rings - welded one-rings for normals that follow the skinned
// surface. Empty rings on uniform (single-influence-set) patches and unskinned meshes; neighbours + incident
// triangles in winding order (the ring's summed cross products point along the surface normal); seams weld; the
// neighbour / triangle caps; argument and range errors; the size query matches what is written. Plain CHECKs.

#include "cenda/rig.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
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

struct Mesh {
    std::vector<float> p;
    std::vector<uint32_t> idx;
    std::vector<uint32_t> ranges;    // skin ranges, 2 per vertex
    std::vector<uint16_t> infl;      // (joint, q) pairs
};

// One influence (joint, 65535) per vertex.
void rigid_skin(Mesh& m, const std::vector<int>& joint_of_vertex) {
    m.ranges.clear();
    m.infl.clear();
    for (size_t v = 0; v < joint_of_vertex.size(); ++v) {
        m.ranges.push_back(static_cast<uint32_t>(v));
        m.ranges.push_back(1);
        m.infl.push_back(static_cast<uint16_t>(joint_of_vertex[v]));
        m.infl.push_back(65535);
    }
}

struct Out {
    int32_t rc = 0;
    std::vector<uint32_t> ranges, data;
};

Out rings(const Mesh& m, bool skinned = true) {
    const int32_t n = static_cast<int32_t>(m.p.size() / 3);
    const int32_t ni = static_cast<int32_t>(m.idx.size());
    const int32_t nf = static_cast<int32_t>(m.infl.size() / 2);
    const uint32_t* r = skinned ? m.ranges.data() : nullptr;
    const uint16_t* f = skinned ? m.infl.data() : nullptr;
    Out o;
    const int32_t size = cr_skin_normal_rings_size(m.p.data(), n, m.idx.data(), ni, r, f, nf);
    if (size < 0) {
        o.rc = size;
        return o;
    }
    o.ranges.assign(static_cast<size_t>(n) * 2, 0xffffffffu);
    o.data.assign(static_cast<size_t>(size) + 1, 0xffffffffu);
    o.rc = cr_skin_normal_rings(m.p.data(), n, m.idx.data(), ni, r, f, nf, size, o.ranges.data(), o.data.data());
    CHECK(o.data.back() == 0xffffffffu);  // nothing written past the size
    o.data.pop_back();
    return o;
}

uint32_t neighbours(const Out& o, size_t v) { return o.ranges[v * 2 + 1] & 0xffu; }
uint32_t triangles(const Out& o, size_t v) { return o.ranges[v * 2 + 1] >> 8; }

// The ring's summed cross products (the shader's normal, from rest positions).
void ring_normal(const Mesh& m, const Out& o, size_t v, double out[3]) {
    out[0] = out[1] = out[2] = 0.0;
    const uint32_t off = o.ranges[v * 2];
    const uint32_t nb = neighbours(o, v), nt = triangles(o, v);
    const float* s = &m.p[v * 3];
    for (uint32_t t = 0; t < nt; ++t) {
        const uint32_t pr = o.data[off + nb + t];
        const uint32_t a = o.data[off + (pr & 0xffffu)], b = o.data[off + (pr >> 16)];
        const float* pa = &m.p[static_cast<size_t>(a) * 3];
        const float* pb = &m.p[static_cast<size_t>(b) * 3];
        const double e1[3] = {pa[0] - s[0], pa[1] - s[1], pa[2] - s[2]};
        const double e2[3] = {pb[0] - s[0], pb[1] - s[1], pb[2] - s[2]};
        out[0] += e1[1] * e2[2] - e1[2] * e2[1];
        out[1] += e1[2] * e2[0] - e1[0] * e2[2];
        out[2] += e1[0] * e2[1] - e1[1] * e2[0];
    }
}

// A 3x3 grid in the XY plane (z = 0), triangles wound counter-clockwise seen from +Z: normal +Z.
Mesh grid() {
    Mesh m;
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x) {
            m.p.push_back(static_cast<float>(x));
            m.p.push_back(static_cast<float>(y));
            m.p.push_back(0.0f);
        }
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            const uint32_t a = static_cast<uint32_t>(y * 3 + x), b = a + 1, c = a + 3, d = c + 1;
            m.idx.insert(m.idx.end(), {a, b, d, a, d, c});
        }
    return m;
}

void test_uniform_and_unskinned_are_empty() {
    Mesh m = grid();
    rigid_skin(m, std::vector<int>(9, 2));
    Out o = rings(m);
    CHECK(o.rc == CR_OK);
    CHECK(o.data.empty());
    for (size_t v = 0; v < 9; ++v) CHECK(o.ranges[v * 2 + 1] == 0);
    Out u = rings(m, false);
    CHECK(u.rc == CR_OK && u.data.empty());
}

void test_mixed_ring_follows_the_surface() {
    Mesh m = grid();
    std::vector<int> j(9, 0);
    j[2] = j[5] = j[8] = 1;  // the right column on another joint
    rigid_skin(m, j);
    Out o = rings(m);
    CHECK(o.rc == CR_OK);
    // the centre (4) sees the right column: a full ring of 6 neighbours and 6 triangles
    CHECK(neighbours(o, 4) == 6 && triangles(o, 4) == 6);
    double n[3];
    ring_normal(m, o, 4, n);
    CHECK(n[2] > 0.0 && std::fabs(n[0]) < 1e-9 && std::fabs(n[1]) < 1e-9);  // +Z, the winding's normal
    // the left column's corner 0 touches only joint-0 vertices: empty
    CHECK(o.ranges[0 * 2 + 1] == 0);
    // a right-column vertex (5) has neighbours on joint 0: a ring, normal +Z too
    CHECK(triangles(o, 5) > 0);
    ring_normal(m, o, 5, n);
    CHECK(n[2] > 0.0);
    // every neighbour index is a vertex, every local pair index < neighbours
    for (size_t v = 0; v < 9; ++v) {
        const uint32_t off = o.ranges[v * 2], nb = neighbours(o, v), nt = triangles(o, v);
        for (uint32_t i = 0; i < nb; ++i) CHECK(o.data[off + i] < 9u);
        for (uint32_t t = 0; t < nt; ++t) {
            const uint32_t pr = o.data[off + nb + t];
            CHECK((pr & 0xffffu) < nb && (pr >> 16) < nb);
        }
    }
}

void test_seams_weld() {
    // Two triangles sharing an edge, but the second carries its own copies of the shared vertices (a UV seam):
    // vertices 0..2 and 3..5 with 3 == 1 and 4 == 2 in position.
    Mesh m;
    const float pts[] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    m.p.assign(std::begin(pts), std::end(pts));
    m.idx = {0, 1, 2, 3, 5, 4};
    rigid_skin(m, {0, 0, 0, 0, 0, 1});
    Out o = rings(m);
    CHECK(o.rc == CR_OK);
    // vertex 1 (welded with 3) sees both triangles: neighbours 0, 2 (and 5), two triangles
    CHECK(triangles(o, 1) == 2 && neighbours(o, 1) == 3);
    CHECK(triangles(o, 3) == 2 && neighbours(o, 3) == 3);
    double n[3];
    ring_normal(m, o, 1, n);
    CHECK(n[2] > 0.0);
    // a neighbour is named by the FIRST vertex at its point: 2, never 4
    const uint32_t off = o.ranges[1 * 2];
    for (uint32_t i = 0; i < neighbours(o, 1); ++i) CHECK(o.data[off + i] != 4u && o.data[off + i] != 3u);
}

void test_caps() {
    // A fan of 40 triangles around vertex 0, every rim vertex on its own joint.
    Mesh m;
    m.p = {0, 0, 0};
    const int k = 40;
    for (int i = 0; i < k; ++i) {
        const double a = 2.0 * 3.14159265358979 * i / k;
        m.p.push_back(static_cast<float>(std::cos(a)));
        m.p.push_back(static_cast<float>(std::sin(a)));
        m.p.push_back(0.0f);
    }
    for (int i = 0; i < k; ++i) m.idx.insert(m.idx.end(), {0u, static_cast<uint32_t>(1 + i), static_cast<uint32_t>(1 + (i + 1) % k)});
    std::vector<int> j(k + 1);
    for (int i = 0; i <= k; ++i) j[static_cast<size_t>(i)] = i;
    rigid_skin(m, j);
    Out o = rings(m);
    CHECK(o.rc == CR_OK);
    CHECK(neighbours(o, 0) == CR_RING_MAX_NEIGHBORS);
    CHECK(triangles(o, 0) > 0 && triangles(o, 0) <= CR_RING_MAX_TRIANGLES);
    double n[3];
    ring_normal(m, o, 0, n);
    CHECK(n[2] > 0.0);
}

void test_errors() {
    Mesh m = grid();
    rigid_skin(m, std::vector<int>(9, 0));
    m.ranges[3] = 1;
    m.infl[1] = 1;  // vertex 1 now differs (weight) - still a valid skin
    const int32_t n = 9, ni = static_cast<int32_t>(m.idx.size()), nf = 9;
    std::vector<uint32_t> r(18), d(256);
    CHECK(cr_skin_normal_rings_size(nullptr, n, m.idx.data(), ni, m.ranges.data(), m.infl.data(), nf) == CR_ERR_ARG);
    CHECK(cr_skin_normal_rings(m.p.data(), n, m.idx.data(), ni, m.ranges.data(), m.infl.data(), nf, 256, nullptr,
                               d.data()) == CR_ERR_ARG);
    const int32_t size = cr_skin_normal_rings_size(m.p.data(), n, m.idx.data(), ni, m.ranges.data(), m.infl.data(), nf);
    CHECK(size > 0);
    CHECK(cr_skin_normal_rings(m.p.data(), n, m.idx.data(), ni, m.ranges.data(), m.infl.data(), nf, size - 1,
                               r.data(), d.data()) == CR_ERR_ARG);
    std::vector<uint32_t> bad = m.idx;
    bad[4] = 99;
    CHECK(cr_skin_normal_rings_size(m.p.data(), n, bad.data(), ni, m.ranges.data(), m.infl.data(), nf) == CR_ERR_RANGE);
    std::vector<uint32_t> badr = m.ranges;
    badr[17] = 5;  // vertex 8's range runs past the influences
    CHECK(cr_skin_normal_rings_size(m.p.data(), n, m.idx.data(), ni, badr.data(), m.infl.data(), nf) == CR_ERR_RANGE);
}

}  // namespace

int main() {
    test_uniform_and_unskinned_are_empty();
    test_mixed_ring_follows_the_surface();
    test_seams_weld();
    test_caps();
    test_errors();
    if (failures != 0) {
        std::fprintf(stderr, "skin_rings: %d check(s) failed\n", failures);
        return 1;
    }
    std::printf("skin_rings: all checks passed\n");
    return 0;
}
