// Which way each face points. In a closed mesh a ray that leaves a face outward meets the rest of it an even number of
// times. An open one has no inside; only faces flush with its box can be told there.
#include "edit_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace mason::edit {

using namespace cenda::model;

namespace {

constexpr size_t kMaxTriangles = 4096;  // for the ray test, which looks at all of them for every face
constexpr float kUnsure = 0.2f;         // |cosine| under which the centroid says nothing
// Where a ray goes when it grazed something, one after the other.
constexpr V3 kJitters[3] = {{1.7e-3f, 3.1e-3f, -2.3e-3f}, {-2.9e-3f, 1.3e-3f, 2.1e-3f}, {2.3e-3f, -2.7e-3f, 1.9e-3f}};

struct Outline {
    int32_t id;
    std::vector<V3> points;
    V3 normal, centre;
    float area;
    bool degenerate, bent;
};

Outline measure(int32_t id, std::vector<V3> points, float min_area, float flat) {
    Outline o{id, std::move(points), {0, 0, 0}, {0, 0, 0}, 0, false, false};
    const size_t n = o.points.size();
    for (size_t i = 0; i < n; ++i) {
        const V3 a = o.points[i], b = o.points[(i + 1) % n];
        o.centre = o.centre + a;
        o.normal.x += (a.y - b.y) * (a.z + b.z);
        o.normal.y += (a.z - b.z) * (a.x + b.x);
        o.normal.z += (a.x - b.x) * (a.y + b.y);
    }
    o.centre = jdiv(o.centre, static_cast<float>(n));
    const float length = jlength(o.normal);
    o.area = length * 0.5f;
    o.degenerate = o.area < min_area || length < 1e-12f;
    o.normal = o.degenerate ? V3{0, 0, 0} : jdiv(o.normal, length);
    o.bent = !o.degenerate && n > 3 &&
             std::ranges::any_of(o.points, [&](V3 p) { return std::fabs(jdot(p - o.centre, o.normal)) > flat; });
    return o;
}

struct Triangle {
    int32_t face;
    V3 a, b, c;
};

enum class Hit { No, Yes, Graze };

Hit hit(V3 origin, V3 dir, const Triangle& t) {
    const V3 e1 = t.b - t.a, e2 = t.c - t.a;
    const V3 p = jcross(dir, e2);
    const float det = e1.x * p.x + e1.y * p.y + e1.z * p.z;
    if (std::fabs(det) < 1e-12f) return Hit::No;  // parallel: another ray will tell
    const float inv = 1.0f / det;
    const V3 from = origin - t.a;
    const float u = (from.x * p.x + from.y * p.y + from.z * p.z) * inv;
    const V3 q = jcross(from, e1);
    const float v = (dir.x * q.x + dir.y * q.y + dir.z * q.z) * inv;
    const float distance = (e2.x * q.x + e2.y * q.y + e2.z * q.z) * inv;
    constexpr float edge = 1e-5f;
    if (u < -edge || v < -edge || u + v > 1 + edge || distance <= 1e-6f) return Hit::No;
    if (u < edge || v < edge || u + v > 1 - edge || distance < 1e-4f) return Hit::Graze;
    return Hit::Yes;
}

std::optional<int32_t> by_parity(const Outline& f, const std::vector<Triangle>& triangles, float size) {
    const float off = jmax(1e-6f, 1e-4f * size);
    for (int attempt = 0; attempt <= 3; ++attempt) {
        const V3 dir = attempt == 0 ? f.normal : jnormalize(f.normal + kJitters[attempt - 1]);
        const V3 origin = dir * off + f.centre;
        int crossed = 0;
        bool grazed = false;
        for (const Triangle& t : triangles) {
            if (t.face == f.id) continue;
            const Hit h = hit(origin, dir, t);
            grazed = h == Hit::Graze;
            if (grazed) break;
            crossed += h == Hit::Yes ? 1 : 0;
        }
        if (!grazed) return crossed % 2 == 0 ? MED_OUTWARD : MED_INWARD;
    }
    return std::nullopt;
}

int32_t by_centroid(const Outline& f, V3 middle) {
    const V3 out = f.centre - middle;
    const float length = jlength(out);
    if (length < 1e-9f) return MED_UNKNOWN;
    const float cosine = jdot(f.normal, jdiv(out, length));
    if (std::fabs(cosine) < kUnsure) return MED_UNKNOWN;
    return cosine > 0 ? MED_OUTWARD : MED_INWARD;
}

std::optional<int32_t> by_box(const Outline& f, V3 lo, V3 hi, float flat) {
    auto axis = [](V3 v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; };
    for (int a = 0; a < 3; ++a) {
        if (axis(hi, a) - axis(lo, a) <= flat) continue;  // flat that way: neither side is out
        for (int side = 0; side < 2; ++side) {
            const float plane = axis(side == 0 ? lo : hi, a);
            if (std::ranges::any_of(f.points, [&](V3 p) { return std::fabs(axis(p, a) - plane) > flat; })) continue;
            const float n = axis(f.normal, a);
            if (std::fabs(n) < 0.5f) return MED_UNKNOWN;
            return (n > 0) == (side == 1) ? MED_OUTWARD : MED_INWARD;
        }
    }
    return std::nullopt;
}

}  // namespace

med_winding analyze_winding(const EditMesh& mesh, std::vector<med_face_winding>& out) {
    constexpr float inf = std::numeric_limits<float>::infinity();
    V3 lo{inf, inf, inf}, hi{-inf, -inf, -inf}, middle{0, 0, 0};
    for (int32_t v = 0; v < mesh.vertex_count(); ++v) {
        const V3 p = mesh.position(v);
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        middle = middle + p;
    }
    if (mesh.vertex_count() > 0) middle = jdiv(middle, static_cast<float>(mesh.vertex_count()));
    const float size = std::isfinite(lo.x) ? jlength(hi - lo) : 0.0f;
    const float min_area = jmax(1e-12f, 1e-6f * size * size), flat = jmax(1e-6f, 1e-3f * size);

    std::map<int32_t, Outline> faces;
    std::map<std::pair<int32_t, int32_t>, int32_t> edges;  // how many faces share each
    mesh.each([&](const EditMesh::Face& f) {
        faces.emplace(f.id, measure(f.id, mesh.outline(f), min_area, flat));
        const auto loop = mesh.loop(f);
        for (size_t i = 0; i < loop.size(); ++i) ++edges[std::minmax(loop[i], loop[(i + 1) % loop.size()])];
    });
    std::vector<Triangle> triangles;
    float volume = 0.0f;
    for (const auto& [id, f] : faces) {
        if (f.degenerate) continue;
        for (size_t i = 1; i + 1 < f.points.size(); ++i) {
            triangles.push_back({id, f.points[0], f.points[i], f.points[i + 1]});
            volume += jdot(f.points[0], jcross(f.points[i], f.points[i + 1]));
        }
    }
    volume /= 6.0f;

    auto shared = [&](auto&& by) { return std::ranges::any_of(edges, [&](const auto& e) { return by(e.second); }); };
    const bool open = shared([](int32_t n) { return n == 1; }), crowded = shared([](int32_t n) { return n > 2; });
    med_winding result{};
    result.closed = !open && !crowded && !faces.empty() ? 1 : 0;
    result.volume = volume;
    result.reason = faces.empty()                                                       ? MED_NO_FACES
                    : crowded                                                           ? MED_NON_MANIFOLD
                    : open                                                              ? MED_OPEN
                    : !(std::fabs(volume) > jmax(1e-12f, 1e-6f * size * size * size))   ? MED_NO_VOLUME
                    : triangles.size() > kMaxTriangles                                  ? MED_TOO_LARGE
                                                                                        : MED_SOLID;
    out.clear();
    for (const auto& [id, f] : faces) {
        int32_t orientation = MED_UNKNOWN, method = MED_BY_NOTHING;
        auto decide = [&](std::optional<int32_t> found, int32_t how) {
            if (found) {
                orientation = *found;
                method = how;
            }
            return found.has_value();
        };
        if (!f.degenerate) {
            if (result.reason == MED_SOLID || result.reason == MED_TOO_LARGE) {
                if (result.reason == MED_TOO_LARGE || !decide(by_parity(f, triangles, size), MED_BY_PARITY)) {
                    decide(by_centroid(f, middle), MED_BY_CENTROID);
                    if (orientation == MED_UNKNOWN) method = MED_BY_NOTHING;
                }
            } else {
                decide(by_box(f, lo, hi, flat), MED_BY_BOX);
            }
        }
        out.push_back({id, orientation, method, f.degenerate ? 1 : 0, f.bent ? 1 : 0, {f.normal.x, f.normal.y, f.normal.z}, f.area});
    }
    result.face_count = size32(out.size());
    result.faces = out.data();
    return result;
}

}  // namespace mason::edit
