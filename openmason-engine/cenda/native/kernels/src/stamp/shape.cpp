// The shapes made out of stamps, and what a stamp is: a cube, the same as another one.

#include "stamp.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mason::stamp {

namespace {

// The corner of the unit cube's side that each of its quad's vertices sits at, counter-clockwise from outside (cv_quad).
constexpr float kCorners[kSides][4][3] = {{{0, 1, 1}, {1, 1, 1}, {1, 1, 0}, {0, 1, 0}},
                                          {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}},
                                          {{1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {1, 1, 0}},
                                          {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}},
                                          {{1, 0, 1}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}},
                                          {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}}};

int32_t turn_side(int32_t side, int32_t turns) {
    constexpr int32_t kNext[kSides] = {kTop, kBottom, kWest, kEast, kNorth, kSouth};
    for (int32_t i = 0; i < turns; i++) side = kNext[side];
    return side;
}

void turn_xz(float v[3], int32_t turns) {
    const float x = v[0], z = v[2];
    if (turns == 1) {
        v[0] = z;
        v[2] = -x;
    } else if (turns == 2) {
        v[0] = -x;
        v[2] = -z;
    } else {
        v[0] = -z;
        v[2] = x;
    }
}

int32_t flip_side(int32_t side) { return side <= kBottom ? opposite(side) : side; }

Vertices copy(const Stamp& from, int32_t at) { return {from.first(at), from.first(at) + from.count(at)}; }

// Every bucket put where `where` says its side goes, its vertices changed by `change`.
template <typename Where, typename Change>
Stamp mapped(const Stamp& from, Where&& where, Change&& change) {
    Buckets to;
    uint32_t occludes = 0;
    for (int32_t side = 0; side < kSides; side++) {
        const int32_t now = where(side);
        if ((from.occludes >> side & 1U) != 0) occludes |= 1U << now;
        for (int32_t place = 0; place < MBS_BUCKETS / kSides; place++) {
            const int32_t there = place < kProtruding ? place : kProtruding + where(place - kProtruding);
            Vertices& into = to[static_cast<size_t>(bucket(there, now))];
            into = copy(from, bucket(place, side));
            change(into);
        }
    }
    return pack(to, occludes);
}

// How the texture coordinates of a triangle change for each block along `axis`; 0 for one that lies across it.
std::array<float, 2> texture_slope(const mbs_vertex* t, size_t axis) {
    double e1e1 = 0, e1e2 = 0, e2e2 = 0;
    for (size_t i = 0; i < 3; i++) {
        const auto e1 = static_cast<double>(t[1].position[i] - t[0].position[i]);
        const auto e2 = static_cast<double>(t[2].position[i] - t[0].position[i]);
        e1e1 += e1 * e1;
        e1e2 += e1 * e2;
        e2e2 += e2 * e2;
    }
    // The axis as a sum of the two edges, projected into the triangle's plane.
    const auto d1 = static_cast<double>(t[1].position[axis] - t[0].position[axis]);
    const auto d2 = static_cast<double>(t[2].position[axis] - t[0].position[axis]);
    const double determinant = e1e1 * e2e2 - e1e2 * e1e2;
    const double along1 = (d1 * e2e2 - d2 * e1e2) / determinant, along2 = (d2 * e1e1 - d1 * e1e2) / determinant;
    std::array<float, 2> slope{};
    for (size_t k = 0; k < 2; k++) {
        slope[k] = static_cast<float>(along1 * static_cast<double>(t[1].uv[k] - t[0].uv[k])
                                      + along2 * static_cast<double>(t[2].uv[k] - t[0].uv[k]));
    }
    return slope;
}

Vertices moved(Vertices v, size_t axis, float by) {
    for (size_t t = 0; t + 2 < v.size(); t += 3) {
        const std::array<float, 2> slope = texture_slope(&v[t], axis);
        for (size_t i = t; i < t + 3; i++) {
            v[i].position[axis] += by;
            v[i].uv[0] += slope[0] * by;
            v[i].uv[1] += slope[1] * by;
        }
    }
    return v;
}

// Which corner of the texture lies at a face's origin and which way it runs, as cv_face_tex has it: bit 0 u reversed,
// bit 1 v reversed, bit 2 the two swapped. 0 for a frame that is not one of the eight.
uint8_t orientation(const float origin[2], const float along_u[2], const float along_v[2]) {
    const float du_u = along_u[0] - origin[0], du_v = along_u[1] - origin[1];
    const float dv_u = along_v[0] - origin[0], dv_v = along_v[1] - origin[1];
    for (int o = 0; o < 8; o++) {
        const bool swapped = (o & 4) != 0;
        const float u0 = (o & 1) != 0 ? 1.0F : 0.0F, v0 = (o & 2) != 0 ? 1.0F : 0.0F;
        const float run_u = 1.0F - 2.0F * u0, run_v = 1.0F - 2.0F * v0;
        if (origin[0] == u0 && origin[1] == v0 && du_u == (swapped ? 0.0F : run_u) && du_v == (swapped ? run_v : 0.0F)
            && dv_u == (swapped ? run_u : 0.0F) && dv_v == (swapped ? 0.0F : run_v)) {
            return static_cast<uint8_t>(o);
        }
    }
    return 0;
}

// One whole square side with one layer; `uv` gets the texture coordinates at its four corners.
bool square(const mbs_vertex* v, int32_t side, float uv[4][2]) {
    constexpr float kNear = 1e-4F;
    bool seen[4] = {};
    for (size_t i = 0; i < 6; i++) {
        for (int32_t axis = 0; axis < 3; axis++) {
            const float n = axis != axis_of(side) ? 0.0F : is_positive(side) ? 1.0F : -1.0F;
            if (std::fabs(v[i].normal[axis] - n) > kNear) return false;
        }
        if (std::fabs(v[i].layer - v[0].layer) > kNear) return false;
        size_t c = 0;
        while (c < 4) {
            const float* at = kCorners[side][c];
            if (std::fabs(v[i].position[0] - (at[0] - 0.5F)) < kNear && std::fabs(v[i].position[1] - (at[1] - 0.5F)) < kNear
                && std::fabs(v[i].position[2] - (at[2] - 0.5F)) < kNear) {
                break;
            }
            c++;
        }
        if (c == 4) return false;
        if (seen[c] && (std::fabs(uv[c][0] - v[i].uv[0]) > kNear || std::fabs(uv[c][1] - v[i].uv[1]) > kNear)) return false;
        std::copy(v[i].uv, v[i].uv + 2, uv[c]);
        seen[c] = true;
    }
    return seen[0] && seen[1] && seen[2] && seen[3];
}

}  // namespace

Stamp pack(const Buckets& buckets, uint32_t occludes) {
    Stamp out;
    size_t total = 0;
    for (const Vertices& b : buckets) total += b.size();
    out.vertices.reserve(total);
    for (size_t b = 0; b < buckets.size(); b++) {
        out.vertices.insert(out.vertices.end(), buckets[b].begin(), buckets[b].end());
        out.start[b + 1] = static_cast<uint32_t>(out.vertices.size());
    }
    out.occludes = occludes;
    return out;
}

Stamp turned(const Stamp& from, int32_t turns) {
    return mapped(from, [turns](int32_t side) { return turn_side(side, turns); },
                  [turns](Vertices& v) {
                      for (mbs_vertex& at : v) {
                          turn_xz(at.position, turns);
                          turn_xz(at.normal, turns);
                      }
                  });
}

Stamp flipped(const Stamp& from) {
    return mapped(from, flip_side, [](Vertices& v) {
        for (mbs_vertex& at : v) {
            at.position[1] = -at.position[1];
            at.normal[1] = -at.normal[1];
        }
        // A mirror turns the winding round.
        for (size_t t = 0; t + 2 < v.size(); t += 3) std::swap(v[t + 1], v[t + 2]);
    });
}

Stamp other_half(const Stamp& from, int32_t side) {
    const auto axis = static_cast<size_t>(axis_of(side));
    const float by = is_positive(side) ? 0.5F : -0.5F;
    const int32_t away = opposite(side);
    Buckets to;
    for (int32_t s = 0; s < kSides; s++) {
        // The face toward the side was inside the cell and lies on its plane now; the one away from it, the reverse.
        const int32_t was = bucket(s == side ? kInterior : kFlush, s);
        to[static_cast<size_t>(bucket(s == away ? kInterior : kFlush, s))] = moved(copy(from, was), axis, by);
    }
    return pack(to, 1U << side);
}

Stamp joined(const Stamp& half, const Stamp& other) {
    Buckets to;
    for (int32_t s = 0; s < kSides; s++) {
        Vertices& into = to[static_cast<size_t>(bucket(kFlush, s))];
        into = copy(half, bucket(kFlush, s));
        const Vertices more = copy(other, bucket(kFlush, s));
        into.insert(into.end(), more.begin(), more.end());
    }
    return pack(to, (1U << kSides) - 1);
}

bool same(const Stamp& a, const Stamp& b) {
    return a.occludes == b.occludes && a.start == b.start
           && (a.vertices.empty()
               || std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(mbs_vertex)) == 0);
}

int32_t cube(const Stamp& stamp, cv_face_tex* faces) {
    if (stamp.occludes != (1U << kSides) - 1) return 0;
    for (int32_t side = 0; side < kSides; side++) {
        const int32_t at = bucket(kFlush, side);
        float uv[4][2] = {};
        if (stamp.count(bucket(kInterior, side)) != 0 || stamp.count(at) != 6 || !square(stamp.first(at), side, uv)) return 0;
        if (faces == nullptr) continue;
        // The corners at (0, 0), (1, 0) and (0, 1) of the side's own two axes.
        const size_t u = side >= kEast ? 2 : 0, v = side <= kBottom ? 2 : 1;
        size_t origin = 0, along_u = 0, along_v = 0;
        for (size_t c = 0; c < 4; c++) {
            const bool a = kCorners[side][c][u] > 0.5F, b = kCorners[side][c][v] > 0.5F;
            if (!a && !b) origin = c;
            if (a && !b) along_u = c;
            if (!a && b) along_v = c;
        }
        const long layer = std::lround(stamp.first(at)->layer);
        faces[side] = {static_cast<uint16_t>(std::max(0L, layer)), orientation(uv[origin], uv[along_u], uv[along_v]), 0};
    }
    return stamp.start[MBS_BUCKETS] != stamp.start[static_cast<size_t>(bucket(kProtruding, 0))] ? MBS_CUBE_WITH_RELIEF
                                                                                              : MBS_CUBE;
}

}  // namespace mason::stamp
