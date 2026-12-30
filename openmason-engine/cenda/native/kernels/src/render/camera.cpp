// Projections and reprojection (mason/post.h). The order of the operations is part of the result: every pass that clips or
// culls works from these bits, and they are the ones the Java renderer had.

#include "mason/post.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace {

using Matrix = std::array<double, 16>;  // column-major

constexpr float kLeastFov = 10.0f;
constexpr float kMostFov = 120.0f;
constexpr float kUsualFov = 70.0f;

Matrix product(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (size_t c = 0; c < 16; c += 4) {
        for (size_t r = 0; r < 4; r++) {
            out[c + r] = a[r] * b[c] + (a[4 + r] * b[c + 1] + (a[8 + r] * b[c + 2] + a[12 + r] * b[c + 3]));
        }
    }
    return out;
}

bool is_perspective(const float m[16]) {
    for (const int i : {1, 2, 3, 4, 6, 7, 8, 9, 12, 13, 15}) {
        if (m[i] != 0.0f) return false;
    }
    return true;
}

bool is_affine(const float m[16]) { return m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f && m[15] == 1.0f; }

Matrix view_projection(const mpo_camera& camera) {
    Matrix p{};
    Matrix v{};
    std::copy_n(camera.projection, 16, p.begin());
    std::copy_n(camera.view, 16, v.begin());
    if (!is_perspective(camera.projection) || !is_affine(camera.view)) return product(p, v);
    Matrix out{};
    for (size_t c = 0; c < 16; c += 4) {
        out[c] = p[0] * v[c];
        out[c + 1] = p[5] * v[c + 1];
        out[c + 2] = p[10] * v[c + 2];
        out[c + 3] = p[11] * v[c + 2];
    }
    out[14] += p[14];
    return out;
}

double determinant(const Matrix& m) {
    return (m[0] * m[5] - m[1] * m[4]) * (m[10] * m[15] - m[11] * m[14])
           + (m[2] * m[4] - m[0] * m[6]) * (m[9] * m[15] - m[11] * m[13])
           + (m[0] * m[7] - m[3] * m[4]) * (m[9] * m[14] - m[10] * m[13])
           + (m[1] * m[6] - m[2] * m[5]) * (m[8] * m[15] - m[11] * m[12])
           + (m[3] * m[5] - m[1] * m[7]) * (m[8] * m[14] - m[10] * m[12])
           + (m[2] * m[7] - m[3] * m[6]) * (m[8] * m[13] - m[9] * m[12]);
}

Matrix inverse(const Matrix& m) {
    const double a = m[0] * m[5] - m[1] * m[4], b = m[0] * m[6] - m[2] * m[4], c = m[0] * m[7] - m[3] * m[4],
                 d = m[1] * m[6] - m[2] * m[5], e = m[1] * m[7] - m[3] * m[5], f = m[2] * m[7] - m[3] * m[6],
                 g = m[8] * m[13] - m[9] * m[12], h = m[8] * m[14] - m[10] * m[12], i = m[8] * m[15] - m[11] * m[12],
                 j = m[9] * m[14] - m[10] * m[13], k = m[9] * m[15] - m[11] * m[13], l = m[10] * m[15] - m[11] * m[14];
    const double s = 1.0 / (a * l - b * k + c * j + d * i - e * h + f * g);
    return {(m[5] * l + (-m[6] * k + m[7] * j)) * s,    (-m[1] * l + (m[2] * k + -m[3] * j)) * s,
            (m[13] * f + (-m[14] * e + m[15] * d)) * s, (-m[9] * f + (m[10] * e + -m[11] * d)) * s,
            (-m[4] * l + (m[6] * i + -m[7] * h)) * s,   (m[0] * l + (-m[2] * i + m[3] * h)) * s,
            (-m[12] * f + (m[14] * c + -m[15] * b)) * s, (m[8] * f + (-m[10] * c + m[11] * b)) * s,
            (m[4] * k + (-m[5] * i + m[7] * g)) * s,    (-m[0] * k + (m[1] * i + -m[3] * g)) * s,
            (m[12] * e + (-m[13] * c + m[15] * a)) * s, (-m[8] * e + (m[9] * c + -m[11] * a)) * s,
            (-m[4] * j + (m[5] * h + -m[6] * g)) * s,   (m[0] * j + (-m[1] * h + m[2] * g)) * s,
            (-m[12] * d + (m[13] * b + -m[14] * a)) * s, (m[8] * d + (-m[9] * b + m[10] * a)) * s};
}

}  // namespace

extern "C" {

int32_t mpo_projection(mpo_lens* lens, float unjittered[16], float jittered[16]) {
    if (lens == nullptr || unjittered == nullptr || jittered == nullptr) return MPO_ERR_ARG;
    lens->fov_deg = std::isnan(lens->fov_deg) ? kUsualFov : std::clamp(lens->fov_deg, kLeastFov, kMostFov);
    const float aspect = static_cast<float>(lens->width) / static_cast<float>(lens->height);
    const float fov = static_cast<float>(static_cast<double>(lens->fov_deg) * 0.017453292519943295);
    const float h = static_cast<float>(std::tan(static_cast<double>(fov * 0.5f)));
    const float far_plane = lens->far_plane;
    float m[16] = {};
    m[0] = 1.0f / (h * aspect);
    m[5] = 1.0f / h;
    if (std::isinf(far_plane) && far_plane > 0.0f) {
        constexpr float e = 1e-6f;  // Lengyel, "Infinite Projection Matrix"
        m[10] = e - 1.0f;
        m[14] = (e - 2.0f) * MPO_NEAR;
    } else {
        m[10] = (far_plane + MPO_NEAR) / (MPO_NEAR - far_plane);
        m[14] = (far_plane + far_plane) * MPO_NEAR / (MPO_NEAR - far_plane);
    }
    m[11] = -1.0f;
    std::copy_n(m, 16, unjittered);
    if (lens->jitter[0] != 0.0f || lens->jitter[1] != 0.0f) {
        for (size_t c = 0; c < 16; c += 4) {
            m[c] += lens->jitter[0] * m[c + 3];
            m[c + 1] += lens->jitter[1] * m[c + 3];
        }
    }
    std::copy_n(m, 16, jittered);
    return MPO_OK;
}

int32_t mpo_reprojection(const mpo_camera* previous, const mpo_camera* current, float out[16]) {
    if (previous == nullptr || current == nullptr || out == nullptr) return 0;
    const Matrix now = view_projection(*current);
    if (std::fabs(determinant(now)) < 1e-30) return 0;
    Matrix then = view_projection(*previous);
    const double x = current->origin[0] - previous->origin[0], y = current->origin[1] - previous->origin[1],
                 z = current->origin[2] - previous->origin[2];
    for (size_t r = 0; r < 4; r++) then[12 + r] = then[r] * x + (then[4 + r] * y + (then[8 + r] * z + then[12 + r]));
    const Matrix m = product(then, inverse(now));
    for (size_t i = 0; i < 16; i++) out[i] = static_cast<float>(m[i]);
    return 1;
}

}  // extern "C"
