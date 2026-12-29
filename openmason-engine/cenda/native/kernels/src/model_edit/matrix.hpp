// Part matrices with JOML's arithmetic. org.joml.Matrix4f remembers what it knows about a matrix (identity, translation,
// rotation, affine) and picks its formulas by that. A part's vertices are saved as its matrix moved them, so the
// same formulas are picked here.
#pragma once

#include "common.hpp"

#include <cmath>
#include <cstring>

namespace mason::edit {

struct Matrix {
    enum { PERSPECTIVE = 1, AFFINE = 2, IDENTITY = 4, TRANSLATION = 8, ORTHONORMAL = 16 };

    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // [column][row]
    int32_t known = IDENTITY | AFFINE | TRANSLATION | ORTHONORMAL;

    static Matrix of(const float* v, int32_t known) {
        Matrix r;
        std::memcpy(r.m, v, sizeof r.m);
        r.known = known;
        return r;
    }

    // From 16 plain numbers: what JOML finds out about them when it reads them (determineProperties).
    static Matrix read(const float* v) {
        Matrix r = of(v, 0);
        const auto& a = r.m;
        if (a[0][3] != 0.0f || a[1][3] != 0.0f) return r;
        if (a[2][3] == 0.0f && a[3][3] == 1.0f) {
            r.known = AFFINE;
            bool still = true;
            for (int c = 0; c < 3; ++c) {
                for (int k = 0; k < 3; ++k) still = still && a[c][k] == (c == k ? 1.0f : 0.0f);
            }
            if (still) r.known |= TRANSLATION | ORTHONORMAL;
            if (still && a[3][0] == 0.0f && a[3][1] == 0.0f && a[3][2] == 0.0f) r.known |= IDENTITY;
        }
        return r;
    }

    bool knows(int32_t what) const { return (known & what) != 0; }

    // Same numbers (Matrix4f.equals).
    bool same(const Matrix& o) const {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                if (!cenda::model::jfloat_equals(m[c][r], o.m[c][r])) return false;
            }
        }
        return true;
    }

    bool is_identity() const {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                if (m[c][r] != (c == r ? 1.0f : 0.0f)) return false;
            }
        }
        return true;
    }

    V3 point(V3 p) const {
        if (knows(IDENTITY)) return p;
        if (knows(TRANSLATION)) return {m[3][0] + p.x, m[3][1] + p.y, m[3][2] + p.z};
        auto row = [&](int r) { return m[0][r] * p.x + (m[1][r] * p.y + (m[2][r] * p.z + m[3][r])); };
        return {row(0), row(1), row(2)};
    }

    Matrix& translate(float x, float y, float z) {
        if (knows(IDENTITY)) {
            m[3][0] = x;
            m[3][1] = y;
            m[3][2] = z;
            known = AFFINE | TRANSLATION | ORTHONORMAL;
            return *this;
        }
        for (int r = 0; r < 4; ++r) m[3][r] = m[0][r] * x + (m[1][r] * y + (m[2][r] * z + m[3][r]));
        known &= ~(PERSPECTIVE | IDENTITY);
        return *this;
    }

    // About axis 0, 1 or 2, in degrees.
    Matrix& rotate(int axis, float degrees) {
        const auto angle = static_cast<float>(static_cast<double>(degrees) * kRadians);
        const auto s = static_cast<float>(std::sin(static_cast<double>(angle)));
        const float c = cos_from_sin(s, angle);
        const int a = (axis + 1) % 3, b = (axis + 2) % 3;  // the columns it mixes: a' = a c + b s, b' = b c - a s
        if (knows(IDENTITY | TRANSLATION)) {
            m[a][a] = c;
            m[a][b] = s;
            m[b][a] = -s;
            m[b][b] = c;
            known = AFFINE | ORTHONORMAL;
            return *this;
        }
        for (int r = 0; r < 4; ++r) {
            const float va = m[a][r], vb = m[b][r];
            m[a][r] = va * c + vb * s;
            m[b][r] = va * -s + vb * c;
        }
        known &= ~(PERSPECTIVE | IDENTITY | TRANSLATION);
        return *this;
    }

    Matrix& scale(V3 by) {
        const bool rigid = std::fabs(by.x) == 1.0f && std::fabs(by.y) == 1.0f && std::fabs(by.z) == 1.0f;
        const float f[3] = {by.x, by.y, by.z};
        if (knows(IDENTITY)) {
            for (int c = 0; c < 3; ++c) m[c][c] = f[c];
            known = AFFINE | (rigid ? ORTHONORMAL : 0);
            return *this;
        }
        for (int c = 0; c < 3; ++c) {
            for (int r = 0; r < 4; ++r) m[c][r] *= f[c];
        }
        known &= ~(PERSPECTIVE | IDENTITY | TRANSLATION | (rigid ? 0 : ORTHONORMAL));
        return *this;
    }

    Matrix operator*(const Matrix& o) const {
        if (knows(IDENTITY)) return o;
        if (o.knows(IDENTITY)) return *this;
        Matrix r;
        if (knows(TRANSLATION) && o.knows(AFFINE)) {
            r = o;
            for (int c = 0; c < 4; ++c) r.m[c][3] = m[c][3];
            for (int k = 0; k < 3; ++k) r.m[3][k] = o.m[3][k] + m[3][k];
            r.known = AFFINE | (o.known & ORTHONORMAL);
            return r;
        }
        const bool affine = o.knows(AFFINE);
        for (int c = 0; c < 4; ++c) {
            const float* v = o.m[c];
            for (int k = 0; k < 4; ++k) {
                if (affine && c < 3) {
                    r.m[c][k] = m[0][k] * v[0] + (m[1][k] * v[1] + m[2][k] * v[2]);
                } else if (affine) {
                    r.m[c][k] = m[0][k] * v[0] + (m[1][k] * v[1] + (m[2][k] * v[2] + m[3][k]));
                } else {
                    r.m[c][k] = m[0][k] * v[0] + (m[1][k] * v[1] + (m[2][k] * v[2] + m[3][k] * v[3]));
                }
            }
        }
        if (affine && knows(AFFINE)) {
            for (int c = 0; c < 4; ++c) r.m[c][3] = m[c][3];
            r.known = AFFINE | (known & o.known & ORTHONORMAL);
        } else {
            r.known = affine ? known & ~(IDENTITY | PERSPECTIVE | TRANSLATION | ORTHONORMAL) : 0;
        }
        return r;
    }

    Matrix inverse() const;

private:
    static constexpr double kRadians = 0.017453292519943295;  // java.lang.Math's degrees to radians

    static float cos_from_sin(float s, float angle) {
        constexpr auto pi = static_cast<float>(3.14159265358979323846);
        constexpr auto two_pi = static_cast<float>(3.14159265358979323846 * 2.0);
        constexpr auto half_pi = static_cast<float>(3.14159265358979323846 * 0.5);
        const auto c = static_cast<float>(std::sqrt(static_cast<double>(1.0f - s * s)));
        const float a = angle + half_pi;
        float b = a - static_cast<float>(cenda::model::jd2i(static_cast<double>(a / two_pi))) * two_pi;
        if (b < 0.0f) b = two_pi + b;
        return b >= pi ? -c : c;
    }
};

inline Matrix Matrix::inverse() const {
    if (knows(IDENTITY)) return {};
    Matrix r;
    if (knows(TRANSLATION)) {
        r = *this;
        for (int k = 0; k < 3; ++k) r.m[3][k] = -m[3][k];
        r.known = AFFINE | TRANSLATION | ORTHONORMAL;
        return r;
    }
    if (knows(ORTHONORMAL)) {
        for (int c = 0; c < 3; ++c) {
            for (int k = 0; k < 3; ++k) r.m[c][k] = m[k][c];
            r.m[3][c] = -(m[c][0] * m[3][0] + m[c][1] * m[3][1] + m[c][2] * m[3][2]);
        }
        r.known = AFFINE | ORTHONORMAL;
        return r;
    }
    const float m00 = m[0][0], m01 = m[0][1], m02 = m[0][2], m10 = m[1][0], m11 = m[1][1], m12 = m[1][2];
    const float m20 = m[2][0], m21 = m[2][1], m22 = m[2][2], m30 = m[3][0], m31 = m[3][1], m32 = m[3][2];
    if (knows(AFFINE)) {
        const float m11m00 = m00 * m11, m10m01 = m01 * m10, m10m02 = m02 * m10;
        const float m12m00 = m00 * m12, m12m01 = m01 * m12, m11m02 = m02 * m11;
        const float det = (m11m00 - m10m01) * m22 + (m10m02 - m12m00) * m21 + (m12m01 - m11m02) * m20;
        const float s = 1.0f / det;
        const float m10m22 = m10 * m22, m10m21 = m10 * m21, m11m22 = m11 * m22;
        const float m11m20 = m11 * m20, m12m21 = m12 * m21, m12m20 = m12 * m20;
        const float m20m02 = m20 * m02, m20m01 = m20 * m01, m21m02 = m21 * m02;
        const float m21m00 = m21 * m00, m22m01 = m22 * m01, m22m00 = m22 * m00;
        r.m[0][0] = (m11m22 - m12m21) * s;
        r.m[0][1] = (m21m02 - m22m01) * s;
        r.m[0][2] = (m12m01 - m11m02) * s;
        r.m[1][0] = (m12m20 - m10m22) * s;
        r.m[1][1] = (m22m00 - m20m02) * s;
        r.m[1][2] = (m10m02 - m12m00) * s;
        r.m[2][0] = (m10m21 - m11m20) * s;
        r.m[2][1] = (m20m01 - m21m00) * s;
        r.m[2][2] = (m11m00 - m10m01) * s;
        r.m[3][0] = (m10m22 * m31 - m10m21 * m32 + m11m20 * m32 - m11m22 * m30 + m12m21 * m30 - m12m20 * m31) * s;
        r.m[3][1] = (m20m02 * m31 - m20m01 * m32 + m21m00 * m32 - m21m02 * m30 + m22m01 * m30 - m22m00 * m31) * s;
        r.m[3][2] = (m11m02 * m30 - m12m01 * m30 + m12m00 * m31 - m10m02 * m31 + m10m01 * m32 - m11m00 * m32) * s;
        r.known = AFFINE;
        return r;
    }
    // Any matrix: only a host's parent can be one that is not affine. By cofactors, in double.
    double a[16], inv[16];
    for (int i = 0; i < 16; ++i) a[i] = m[i / 4][i % 4];
    auto minor3 = [&](int row, int col) {
        double v[9];
        int n = 0;
        for (int c = 0; c < 4; ++c) {
            for (int k = 0; k < 4; ++k) {
                if (c != col && k != row) v[n++] = a[c * 4 + k];
            }
        }
        return v[0] * (v[4] * v[8] - v[5] * v[7]) - v[1] * (v[3] * v[8] - v[5] * v[6]) + v[2] * (v[3] * v[7] - v[4] * v[6]);
    };
    double det = 0;
    for (int c = 0; c < 4; ++c) {
        for (int k = 0; k < 4; ++k) inv[k * 4 + c] = ((c + k) % 2 == 0 ? 1.0 : -1.0) * minor3(k, c);
    }
    for (int k = 0; k < 4; ++k) det += a[k] * inv[k * 4];
    for (int i = 0; i < 16; ++i) r.m[i / 4][i % 4] = static_cast<float>(inv[i] / det);
    r.known = 0;
    return r;
}

}  // namespace mason::edit
