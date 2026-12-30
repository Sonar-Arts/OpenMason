// Mason lights (mlt_sun_fit): what each sun-shadow cascade covers. GL-free.
//
// Ported operation for operation from the engine's CascadeCalculator / ShadowCascade, whose matrices were JOML's without
// FMA (a product row is a*x + (b*y + (c*z + d))): the ctest replays recorded frames bit for bit.

#include "lights_internal.hpp"
#include "sun.hpp"

#include <algorithm>
#include <string>

using namespace mason::lights;

namespace {

float sqrt_f(float v) { return static_cast<float>(std::sqrt(static_cast<double>(v))); }

struct Vec3 {
    float x, y, z;
};

Vec3 normalized(Vec3 v) {
    float inverse = 1.0f / sqrt_f(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x * inverse, v.y * inverse, v.z * inverse};
}

Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// The light's axes as rows of `r` (column-major), looking from `key` toward the scene.
void look_along(const float key[3], float r[9]) {
    // An up vector along the light would leave its sideways axis undefined.
    Vec3 up = std::fabs(key[1]) > 0.99f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    Vec3 back = normalized({0.0f - -key[0], 0.0f - -key[1], 0.0f - -key[2]});
    Vec3 side = normalized(cross(up, back));
    Vec3 top = cross(back, side);
    const float rows[9] = {side.x, top.x, back.x, side.y, top.y, back.y, side.z, top.z, back.z};
    std::copy(rows, rows + 9, r);
}

float row(const float r[9], int i, Vec3 v, float d) { return r[i] * v.x + (r[3 + i] * v.y + (r[6 + i] * v.z + d)); }

// coef * o mod t, to about 1e-9 t for any o: o is split into 20-bit chunks, and (2^(20k) * coef) mod t is stepped exactly
// (x * 2^20 and fmod are exact), so every product stays below 2^20 t.
double axis_residue(double coef, int64_t o, double t) {
    double q = std::fmod(coef, t);
    double sum = 0.0;
    int64_t rest = o;
    for (int k = 0; k < 3; k++) {
        sum += static_cast<double>(rest & 0xFFFFF) * q;  // a chunk in [0, 2^20)
        rest >>= 20;                                     // floor division: the chunks of a negative o stay positive
        q = std::fmod(q * 1048576.0, t);
    }
    sum += static_cast<double>(rest) * q;  // the top chunk, signed
    return std::fmod(sum, t);
}

// Where the world's zero lies between two texels along light axis i.
double anchor(const float r[9], int i, const int64_t o[3], double t) {
    double sum = axis_residue(static_cast<double>(r[i]), o[0], t) + axis_residue(static_cast<double>(r[3 + i]), o[1], t)
               + axis_residue(static_cast<double>(r[6 + i]), o[2], t);
    return std::fmod(sum, t);
}

void fit(SunVolume& out, const mlt_sun_cover& c, int32_t cascade, const float key[3]) {
    float tan_half_height = 1.0f / c.projection[5];
    float aspect = c.projection[5] / c.projection[0];
    float near = cascade == 0 ? c.near_distance : c.split_far[cascade - 1];
    float far = c.split_far[cascade];

    // The smallest sphere around the slice, its center on the view axis. In view space, so turning does not change it.
    float far_h = far * tan_half_height, far_w = far_h * aspect;
    float near_h = near * tan_half_height, near_w = near_h * aspect;
    float far_corner = far_w * far_w + far_h * far_h;
    float near_corner = near_w * near_w + near_h * near_h;
    float depth = (far * far + far_corner - near * near - near_corner) / (2.0f * (far - near));
    depth = std::max(near, std::min(far, depth));
    float radius = sqrt_f((far - depth) * (far - depth) + far_corner);
    radius = std::max(radius, sqrt_f((depth - near) * (depth - near) + near_corner));

    // The center in render space: the inverse of the rigid view applied to (0, 0, -depth).
    const float* v = c.view;
    const float inverse[9] = {v[0], v[4], v[8], v[1], v[5], v[9], v[2], v[6], v[10]};
    const float eye[3] = {-(v[0] * v[12] + v[1] * v[13] + v[2] * v[14]), -(v[4] * v[12] + v[5] * v[13] + v[6] * v[14]),
                          -(v[8] * v[12] + v[9] * v[13] + v[10] * v[14])};
    Vec3 local{0.0f, 0.0f, -depth};
    Vec3 center{row(inverse, 0, local, eye[0]), row(inverse, 1, local, eye[1]), row(inverse, 2, local, eye[2])};

    look_along(key, out.rotation);
    float light[3];
    for (int i = 0; i < 3; i++) light[i] = row(out.rotation, i, center, -0.0f);

    // Whole texels of the world's lattice: only the origin's share modulo one texel matters.
    float texel = (2.0f * radius) / static_cast<float>(c.resolution);
    double t = static_cast<double>(texel);
    float snapped[2];
    for (int i = 0; i < 2; i++) {
        double a = anchor(out.rotation, i, c.origin, t);
        snapped[i] = static_cast<float>(std::floor((static_cast<double>(light[i]) + a) / t) * t - a);
    }
    // The scene lies along -Z of the light.
    float z_near = -light[2] - radius - c.caster_backup;
    float z_far = -light[2] + radius;
    for (int i = 0; i < 2; i++) {
        float low = snapped[i] - radius, high = snapped[i] + radius;
        out.scale[i] = 2.0f / (high - low);
        out.shift[i] = (high + low) / (low - high);
    }
    out.scale[2] = 2.0f / (z_near - z_far);
    out.shift[2] = (z_far + z_near) / (z_near - z_far);

    out.radius = radius;
    out.split_far = far;
    out.texel = texel;
    const float at[3] = {center.x, center.y, center.z};
    for (int i = 0; i < 3; i++) {
        out.origin[i] = c.origin[i];
        out.center[i] = static_cast<double>(at[i]) + static_cast<double>(c.origin[i]);
    }
    out.fitted = true;
}

// The volume in the render space of `origin`: the step from the fit's origin is a small whole number of blocks.
void express(const SunVolume& in, const int64_t origin[3], mlt_cascade& out) {
    Vec3 step{static_cast<float>(origin[0] - in.origin[0]), static_cast<float>(origin[1] - in.origin[1]),
              static_cast<float>(origin[2] - in.origin[2])};
    for (int i = 0; i < 3; i++) {
        for (int axis = 0; axis < 3; axis++) out.light_view_proj[axis * 4 + i] = in.scale[i] * in.rotation[axis * 3 + i];
        out.light_view_proj[12 + i] = in.scale[i] * row(in.rotation, i, step, -0.0f) + in.shift[i];
        out.light_view_proj[i * 4 + 3] = 0.0f;
        out.center[i] = static_cast<float>(in.center[i] - static_cast<double>(origin[i]));
    }
    out.light_view_proj[15] = 1.0f;
    out.radius = in.radius;
    out.split_far = in.split_far;
    out.texel = in.texel;
    out.reserved[0] = out.reserved[1] = 0;
}

int32_t check(const mlt_sun_cover& c, int32_t cascades) {
    for (int i = 0; i < 16; i++)
        if (!std::isfinite(c.view[i]) || !std::isfinite(c.projection[i])) return bad("non-finite matrix");
    if (!(c.projection[0] > 0.0f) || !(c.projection[5] > 0.0f)) return bad("projection must be a perspective");
    if (c.resolution < 1) return bad("resolution must be >= 1");
    if (!(c.caster_backup >= 0.0f) || !std::isfinite(c.caster_backup)) return bad("caster_backup must be >= 0");
    float last = c.near_distance;
    if (!(last > 0.0f)) return bad("near_distance must be > 0");
    for (int32_t i = 0; i < cascades; i++) {
        if (!(c.split_far[i] > last) || !std::isfinite(c.split_far[i])) return bad("split_far must ascend from near_distance");
        last = c.split_far[i];
    }
    return MLT_OK;
}

}  // namespace

extern "C" int32_t mlt_sun_fit(mlt_sun* sun, const mlt_sun_cover* cover, mlt_cascade* out) {
    clear_error();
    if (sun == nullptr || cover == nullptr || out == nullptr) return bad("null argument");
    int32_t cascades = sun->settings.cascades;
    if (int32_t status = check(*cover, cascades); status != MLT_OK) return status;
    for (int32_t i = 0; i < cascades; i++)
        if (!sun->due[i] && !sun->volume[i].fitted) return out_of_order("no active frame scheduled yet");
    for (int32_t i = 0; i < cascades; i++) {
        if (sun->due[i]) fit(sun->volume[i], *cover, i, sun->key);
        sun->due[i] = false;
        express(sun->volume[i], cover->origin, out[i]);
    }
    return MLT_OK;
}
