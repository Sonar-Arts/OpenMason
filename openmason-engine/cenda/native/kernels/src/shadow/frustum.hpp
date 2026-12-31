// The shadow views' culling: JOML's FrustumIntersection, operation for operation and without FMA, so a view
// keeps exactly the meshes and casters the Java passes kept.
#pragma once

#include <cmath>

namespace mason::shadow {

inline float invsqrt(float r) { return 1.0f / static_cast<float>(std::sqrt(static_cast<double>(r))); }

// JOML FrustumIntersection.set(m, true): six normalized planes.
struct Frustum {
    float p[6][4];

    void set(const float m[16]) {
        const float m00 = m[0], m01 = m[1], m02 = m[2], m03 = m[3];
        const float m10 = m[4], m11 = m[5], m12 = m[6], m13 = m[7];
        const float m20 = m[8], m21 = m[9], m22 = m[10], m23 = m[11];
        const float m30 = m[12], m31 = m[13], m32 = m[14], m33 = m[15];
        plane(0, m03 + m00, m13 + m10, m23 + m20, m33 + m30);
        plane(1, m03 - m00, m13 - m10, m23 - m20, m33 - m30);
        plane(2, m03 + m01, m13 + m11, m23 + m21, m33 + m31);
        plane(3, m03 - m01, m13 - m11, m23 - m21, m33 - m31);
        plane(4, m03 + m02, m13 + m12, m23 + m22, m33 + m32);
        plane(5, m03 - m02, m13 - m12, m23 - m22, m33 - m32);
    }

    // Lets through whatever lies before the near plane: for parallel light, all that can still cast into the view.
    void open_near() {
        p[4][0] = p[4][1] = p[4][2] = 0.0f;
        p[4][3] = 1.0f;
    }

    void plane(int i, float x, float y, float z, float w) {
        float invl = invsqrt(x * x + y * y + z * z);
        p[i][0] = x * invl;
        p[i][1] = y * invl;
        p[i][2] = z * invl;
        p[i][3] = w * invl;
    }

    bool test_aab(float min_x, float min_y, float min_z, float max_x, float max_y, float max_z) const {
        for (const auto& q : p) {
            float d = q[0] * (q[0] < 0.0f ? min_x : max_x) + q[1] * (q[1] < 0.0f ? min_y : max_y)
                    + q[2] * (q[2] < 0.0f ? min_z : max_z);
            if (!(d >= -q[3])) return false;
        }
        return true;
    }

    bool test_sphere(float x, float y, float z, float r) const {
        for (const auto& q : p) {
            if (!(q[0] * x + q[1] * y + q[2] * z + q[3] >= -r)) return false;
        }
        return true;
    }
};

}  // namespace mason::shadow
