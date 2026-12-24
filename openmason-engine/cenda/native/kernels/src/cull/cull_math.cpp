// Mason GPU culling on the CPU: the pyramid's layout and the kernels' tests, float operation by float
// operation (mason/cull.h). No GL.

#include "mason/cull.h"

#include <algorithm>
#include <vector>

extern "C" {

int32_t mcl_level_edge(int32_t pixels, int32_t level) {
    int32_t e = (pixels + 1) / 2;
    for (int32_t j = 0; j < level; j++) e = (e + 1) / 2;
    return e;
}

int32_t mcl_level_count(int32_t w, int32_t h) {
    int32_t lw = (w + 1) / 2;
    int32_t lh = (h + 1) / 2;
    int32_t n = 1;
    while (lw > 1 || lh > 1) {
        lw = (lw + 1) / 2;
        lh = (lh + 1) / 2;
        n++;
    }
    return n;
}

int64_t mcl_level_offset(int32_t w, int32_t h, int32_t level) {
    int64_t off = 0;
    for (int32_t j = 0; j < level; j++) {
        off += static_cast<int64_t>(mcl_level_edge(w, j)) * mcl_level_edge(h, j);
    }
    return off;
}

int32_t mcl_reduce(const float* depth, int32_t w, int32_t h, float* out) {
    if (depth == nullptr || out == nullptr || w <= 0 || h <= 0) return MCL_ERR_ARG;
    const float* in = depth;
    int32_t sw = w;
    int32_t sh = h;
    const int32_t levels = mcl_level_count(w, h);
    for (int32_t k = 0; k < levels; k++) {
        const int32_t dw = mcl_level_edge(w, k);
        const int32_t dh = mcl_level_edge(h, k);
        float* level = out + mcl_level_offset(w, h, k);
        auto at = [in, sw](int32_t x, int32_t y) { return in[static_cast<int64_t>(y) * sw + x]; };
        for (int32_t y = 0; y < dh; y++) {
            const int32_t y0 = std::min(y * 2, sh - 1);
            const int32_t y1 = std::min(y * 2 + 1, sh - 1);
            for (int32_t x = 0; x < dw; x++) {
                const int32_t x0 = std::min(x * 2, sw - 1);
                const int32_t x1 = std::min(x * 2 + 1, sw - 1);
                level[static_cast<int64_t>(y) * dw + x] =
                    std::max(std::max(at(x0, y0), at(x1, y0)), std::max(at(x0, y1), at(x1, y1)));
            }
        }
        in = level;
        sw = dw;
        sh = dh;
    }
    return MCL_OK;
}

int32_t mcl_occluded(const float* pyramid, int32_t w, int32_t h, const float m[16], const float origin[3],
                     const float min[3], const float max[3]) {
    float nx0 = 1.0e30F;
    float ny0 = 1.0e30F;
    float nx1 = -1.0e30F;
    float ny1 = -1.0e30F;
    float nz0 = 1.0e30F;
    for (int c = 0; c < 8; c++) {
        const float px = ((c & 1) != 0 ? max[0] : min[0]) + origin[0];
        const float py = ((c & 2) != 0 ? max[1] : min[1]) + origin[1];
        const float pz = ((c & 4) != 0 ? max[2] : min[2]) + origin[2];
        float clip[4];
        for (int r = 0; r < 4; r++) clip[r] = m[r] * px + m[4 + r] * py + m[8 + r] * pz + m[12 + r];
        if (clip[3] <= 0.00001F) return 0;
        const float inv = 1.0F / clip[3];
        nx0 = std::min(nx0, clip[0] * inv);
        ny0 = std::min(ny0, clip[1] * inv);
        nx1 = std::max(nx1, clip[0] * inv);
        ny1 = std::max(ny1, clip[1] * inv);
        nz0 = std::min(nz0, clip[2] * inv);
    }
    const auto fw = static_cast<float>(w);
    const auto fh = static_cast<float>(h);
    const float sx0 = std::clamp((nx0 * 0.5F + 0.5F) * fw, 0.0F, fw - 1.0F);
    const float sy0 = std::clamp((ny0 * 0.5F + 0.5F) * fh, 0.0F, fh - 1.0F);
    const float sx1 = std::clamp((nx1 * 0.5F + 0.5F) * fw, 0.0F, fw - 1.0F);
    const float sy1 = std::clamp((ny1 * 0.5F + 0.5F) * fh, 0.0F, fh - 1.0F);
    const float near_depth = nz0 * 0.5F + 0.5F;
    const float span = std::max(static_cast<float>(static_cast<int32_t>(sx1) - static_cast<int32_t>(sx0)),
                                static_cast<float>(static_cast<int32_t>(sy1) - static_cast<int32_t>(sy0)))
                       + 1.0F;
    const int32_t levels = mcl_level_count(w, h);
    int32_t k = 0;
    for (float texel = 2.0F; texel < span && k + 1 < levels; texel *= 2.0F) k++;
    const int32_t lw = mcl_level_edge(w, k);
    const int32_t lh = mcl_level_edge(h, k);
    const float* level = pyramid + mcl_level_offset(w, h, k);
    const int32_t tx1 = std::min(static_cast<int32_t>(sx1) >> (k + 1), lw - 1);
    const int32_t ty1 = std::min(static_cast<int32_t>(sy1) >> (k + 1), lh - 1);
    float far_depth = 0.0F;
    for (int32_t ty = std::min(static_cast<int32_t>(sy0) >> (k + 1), lh - 1); ty <= ty1; ty++) {
        for (int32_t tx = std::min(static_cast<int32_t>(sx0) >> (k + 1), lw - 1); tx <= tx1; tx++) {
            far_depth = std::max(far_depth, level[static_cast<int64_t>(ty) * lw + tx]);
        }
    }
    return near_depth > far_depth ? 1 : 0;
}

int32_t mcl_box_visible(const float planes[24], const float origin[3], const float min[3], const float max[3]) {
    for (int p = 0; p < 6; p++) {
        const float* n = planes + p * 4;
        const float x = (n[0] > 0.0F ? max[0] : min[0]) + origin[0];
        const float y = (n[1] > 0.0F ? max[1] : min[1]) + origin[1];
        const float z = (n[2] > 0.0F ? max[2] : min[2]) + origin[2];
        if (n[0] * x + n[1] * y + n[2] * z + n[3] < 0.0F) return 0;
    }
    return 1;
}

int32_t mcl_depth_format(int32_t bits, int32_t is_float, int32_t stencil) {
    if (is_float != 0) return stencil != 0 ? 0x8CAD : 0x8CAC;  // DEPTH32F_STENCIL8, DEPTH_COMPONENT32F
    if (stencil != 0) return 0x88F0;                           // DEPTH24_STENCIL8
    return bits == 16 ? 0x81A5 : bits == 32 ? 0x81A7 : 0x81A6; // DEPTH_COMPONENT16 / 32 / 24
}

}  // extern "C"
