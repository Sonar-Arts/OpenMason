// Float math of the editable mesh, shared by the mesh pipeline (mesh_pipeline.cpp) and the model editing core
// (src/model_edit). Results are the Java editor's, bit for bit: its operation order, java.lang.Math's NaN and -0 rules,
// no fused multiply-adds (the library is compiled with -ffp-contract=off).
#pragma once

#include "cenda/model_mesh.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace cenda::model {

// ---------------------------------------------------------------------------------------------------------------
// Java float semantics.

struct V3 {
    float x, y, z;
};

// JOML (org.joml.Math.fma without joml.useMathFma = a * b + c, unfused).
inline float jdot(V3 a, V3 b) { return a.x * b.x + (a.y * b.y + a.z * b.z); }
inline float jlensq(V3 a) { return a.x * a.x + (a.y * a.y + a.z * a.z); }
inline float jlength(V3 a) { return static_cast<float>(std::sqrt(static_cast<double>(jlensq(a)))); }
inline V3 jnormalize(V3 a) {
    const float s = 1.0f / static_cast<float>(std::sqrt(static_cast<double>(jlensq(a))));
    return {a.x * s, a.y * s, a.z * s};
}
// Vector3f.cross: rx = fma(y, v.z, -z * v.y) = y*v.z + (-(z*v.y)) == y*v.z - z*v.y exactly in IEEE.
inline V3 jcross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V3 jdiv(V3 a, float s) {
    const float inv = 1.0f / s;
    return {a.x * inv, a.y * inv, a.z * inv};
}

// java.lang.Math.min / max (NaN first, -0.0 < +0.0).
inline float jmin(float a, float b) {
    if (a != a) return a;
    if (a == 0.0f && b == 0.0f && std::signbit(b)) return b;
    return a <= b ? a : b;
}
inline float jmax(float a, float b) {
    if (a != a) return a;
    if (a == 0.0f && b == 0.0f && std::signbit(a)) return b;
    return a >= b ? a : b;
}
inline double jmax(double a, double b) {
    if (a != a) return a;
    if (a == 0.0 && b == 0.0 && std::signbit(a)) return b;
    return a >= b ? a : b;
}
// Math.clamp(float, float, float) for min < max: min(max, max(value, min)).
inline float jclamp(float v, float lo, float hi) { return jmin(hi, jmax(v, lo)); }
inline float jsignum(float f) { return (f == 0.0f || f != f) ? f : std::copysign(1.0f, f); }
// Java's d2i: NaN -> 0, saturating.
inline int32_t jd2i(double d) {
    if (d != d) return 0;
    if (d >= 2147483647.0) return std::numeric_limits<int32_t>::max();
    if (d <= -2147483648.0) return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(d);
}
inline uint32_t float_bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
// Float.compare(a, b) == 0 (record equality): floatToIntBits, NaNs canonical.
inline bool jfloat_equals(float a, float b) {
    if (a != a || b != b) return a != a && b != b;
    return float_bits(a) == float_bits(b);
}

constexpr float kPositionEpsilon = 1e-4f;          // ModelingConstants.POSITION_EPSILON
constexpr float kDegenerateNormalEpsilon = 1e-6f;  // ModelingConstants.DEGENERATE_NORMAL_EPSILON
constexpr float kRelativeAreaEpsilon = 1e-7f;      // PolygonTriangulator.RELATIVE_AREA_EPSILON
constexpr int32_t kMaxFaceId = 1 << 26;

// PolygonTriangulator.newellNormal: double accumulation relative to loop[0], float result.
inline V3 newell_double(const V3* loop, int32_t n) {
    double nx = 0, ny = 0, nz = 0;
    if (n == 0) return {0, 0, 0};
    const V3 o = loop[0];
    for (int32_t i = 0; i < n; ++i) {
        const V3 c = loop[i];
        const V3 x = loop[(i + 1) % n];
        const double cy = static_cast<double>(c.y) - o.y, xy = static_cast<double>(x.y) - o.y;
        const double cz = static_cast<double>(c.z) - o.z, xz = static_cast<double>(x.z) - o.z;
        const double cx = static_cast<double>(c.x) - o.x, xx = static_cast<double>(x.x) - o.x;
        nx += (cy - xy) * (cz + xz);
        ny += (cz - xz) * (cx + xx);
        nz += (cx - xx) * (cy + xy);
    }
    return {static_cast<float>(nx), static_cast<float>(ny), static_cast<float>(nz)};
}

// The axes a face is laid out along (+u, +v up), from its normal; false when it has none.
inline bool tangent_frame(V3 normal, V3& tangent, V3& bitangent) {
    if (jlensq(normal) < kPositionEpsilon * kPositionEpsilon) return false;
    const V3 n = jnormalize(normal);
    const V3 ref = std::fabs(n.y) > 0.9f ? V3{0.0f, 0.0f, -1.0f} : V3{0.0f, 1.0f, 0.0f};
    tangent = jnormalize(jcross(ref, n));
    bitangent = jnormalize(jcross(n, tangent));
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// RenderMeshBuilder.projectFaceUVs (+ FaceProjectionUtil.computeTangentFrame).

struct Region {
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    int32_t rotation = 0;  // degrees
};

// Returns CO_MESH_FACE_UV_PROJECTED (| UV_DEGENERATE).
inline int32_t project_uvs(const V3* loop, int32_t n, const Region& r, float* uv, std::vector<float>& proj) {
    V3 normal = newell_double(loop, n);
    // Tangent-frame validation expects a direction, not an area-scaled normal.
    if (jlensq(normal) > 0) normal = jnormalize(normal);
    V3 tangent, bitangent;
    if (!tangent_frame(normal, tangent, bitangent)) {
        for (int32_t i = 0; i < n; ++i) {
            uv[i * 2] = r.u0 + 0.5f * (r.u1 - r.u0);
            uv[i * 2 + 1] = r.v0 + 0.5f * (r.v1 - r.v0);
        }
        return CO_MESH_FACE_UV_PROJECTED | CO_MESH_FACE_UV_DEGENERATE;
    }
    proj.resize(static_cast<size_t>(n) * 2);
    float* ps = proj.data();
    float* pt = proj.data() + n;
    const V3 r0 = loop[0];
    float min_s = std::numeric_limits<float>::max(), max_s = -std::numeric_limits<float>::max();
    float min_t = std::numeric_limits<float>::max(), max_t = -std::numeric_limits<float>::max();
    for (int32_t i = 0; i < n; ++i) {
        const float dx = loop[i].x - r0.x;
        const float dy = loop[i].y - r0.y;
        const float dz = loop[i].z - r0.z;
        ps[i] = dx * tangent.x + dy * tangent.y + dz * tangent.z;
        pt[i] = dx * bitangent.x + dy * bitangent.y + dz * bitangent.z;
        min_s = jmin(min_s, ps[i]);
        max_s = jmax(max_s, ps[i]);
        min_t = jmin(min_t, pt[i]);
        max_t = jmax(max_t, pt[i]);
    }
    const float range_s = max_s - min_s;
    const float range_t = max_t - min_t;
    for (int32_t i = 0; i < n; ++i) {
        float s = (range_s > kPositionEpsilon) ? (ps[i] - min_s) / range_s : 0.5f;
        float t = (range_t > kPositionEpsilon) ? (pt[i] - min_t) / range_t : 0.5f;
        t = 1.0f - t;  // V flip
        if (r.rotation != 0) {
            float rs, rt;
            switch (r.rotation) {
                case 90: rs = t; rt = 1.0f - s; break;
                case 180: rs = 1.0f - s; rt = 1.0f - t; break;
                case 270: rs = 1.0f - t; rt = s; break;
                default: rs = s; rt = t; break;
            }
            s = rs;
            t = rt;
        }
        uv[i * 2] = r.u0 + s * (r.u1 - r.u0);
        uv[i * 2 + 1] = r.v0 + t * (r.v1 - r.v0);
    }
    return CO_MESH_FACE_UV_PROJECTED;
}

// RenderMeshBuilder.emitFaceUVs: explicitMapping = mapping != null && (materialId != DEFAULT (0) ||
// !uvRegion.equals(FULL_REGION)) - record equality, so -0.0f != 0.0f.
inline bool is_explicit(const co_face_mapping& mp) {
    return mp.material_id != 0 || !(jfloat_equals(mp.u0, 0.0f) && jfloat_equals(mp.v0, 0.0f) &&
                                    jfloat_equals(mp.u1, 1.0f) && jfloat_equals(mp.v1, 1.0f));
}

}  // namespace cenda::model
