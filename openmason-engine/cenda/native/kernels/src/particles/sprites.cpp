#include "sprites.hpp"

#include "fx_math.hpp"

#include <algorithm>
#include <cmath>

namespace mason::particles {

namespace {

// One axis of an RGBA float image to `to` texels: across (the result is to x h) or down (w x to).
std::vector<float> resample(std::vector<float> in, int32_t w, int32_t h, int32_t to, bool across) {
    const int32_t n = across ? w : h, lines = across ? h : w;
    if (n == to) return in;
    const int32_t out_w = across ? to : w;
    std::vector<float> out(static_cast<size_t>(to) * static_cast<size_t>(lines) * 4);
    const auto place = [across](int32_t i, int32_t line, int32_t width) {
        return static_cast<size_t>(across ? line * width + i : i * width + line) * 4;
    };
    for (int32_t line = 0; line < lines; line++) {
        for (int32_t o = 0; o < to; o++) {
            float* d = &out[place(o, line, out_w)];
            if (n > to) {
                const double x0 = static_cast<double>(o) * n / to, x1 = static_cast<double>(o + 1) * n / to;
                for (int32_t i = to_int(std::floor(x0)); i < std::min(n, to_int(std::ceil(x1))); i++) {
                    const auto weight = static_cast<float>((std::min(x1, i + 1.0) - std::max(x0, static_cast<double>(i))) / (x1 - x0));
                    const float* s = &in[place(i, line, w)];
                    for (int c = 0; c < 4; c++) d[c] += s[c] * weight;
                }
            } else if (to % n == 0) {
                std::copy_n(&in[place(o * n / to, line, w)], 4, d);
            } else {
                const double x = (o + 0.5) * n / to - 0.5;
                const int32_t i = to_int(std::floor(x));
                const auto f = static_cast<float>(x - i);
                const float *a = &in[place(std::max(0, i), line, w)], *b = &in[place(std::min(n - 1, i + 1), line, w)];
                for (int c = 0; c < 4; c++) d[c] = a[c] + (b[c] - a[c]) * f;
            }
        }
    }
    return out;
}

}  // namespace

int32_t SpriteLayout::add(const std::string& name, int32_t width, int32_t height, const uint32_t* rgba) {
    const auto [at, fresh] = layers_.try_emplace(name, layer_count());
    if (!fresh) return at->second;
    const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float> image(n * 4);
    for (size_t i = 0; i < n; i++) {
        const uint32_t c = rgba[i];
        const float a = static_cast<float>(c & 0xFFU) / 255.F;
        image[i * 4] = static_cast<float>(c >> 24U) / 255.F * a;
        image[i * 4 + 1] = static_cast<float>((c >> 16U) & 0xFFU) / 255.F * a;
        image[i * 4 + 2] = static_cast<float>((c >> 8U) & 0xFFU) / 255.F * a;
        image[i * 4 + 3] = a;
    }
    image = resample(resample(std::move(image), width, height, cell_, true), cell_, height, cell_, false);
    for (const float v : image) {
        pixels_.push_back(static_cast<uint8_t>(round_int(std::clamp(v, 0.F, 1.F) * 255.F)));
    }
    return at->second;
}

}  // namespace mason::particles
