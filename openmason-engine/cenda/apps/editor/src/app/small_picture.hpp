// A picture that is painted here, pixel by pixel, and shown through a texture: for what the Java editor paints with Skia and ImGui's own shapes
// do not match. Measures are those of the screen at the standard size; `scale` makes them larger.
#pragma once

#include "paint/pixels.hpp"
#include "view/gl.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace mason::editor {

class SmallPicture {
public:
    // Red, green and blue already multiplied by alpha, all from 0 to 1.
    struct Paint {
        float r = 0, g = 0, b = 0, a = 0;
        static Paint of(paint::Color c, float strength = 1) {
            const float a = static_cast<float>(paint::alpha(c)) / 255.f * strength, f = a / 255.f;
            return {static_cast<float>(paint::red(c)) * f, static_cast<float>(paint::green(c)) * f, static_cast<float>(paint::blue(c)) * f, a};
        }
        Paint operator*(float f) const { return {r * f, g * f, b * f, a * f}; }
    };
    // A box with round corners; a circle when they are half as large as it is.
    struct Shape {
        float left, top, right, bottom, radius;
        static Shape circle(float x, float y, float r) { return {x - r, y - r, x + r, y + r, r}; }
        float distance(float x, float y) const {  // from its edge; negative inside
            const float dx = std::abs(x - (left + right) / 2) - (right - left) / 2 + radius, dy = std::abs(y - (top + bottom) / 2) - (bottom - top) / 2 + radius;
            return std::hypot(std::max(dx, 0.f), std::max(dy, 0.f)) + std::min(std::max(dx, dy), 0.f) - radius;
        }
    };

    SmallPicture() = default;
    ~SmallPicture() {
        if (texture_) glDeleteTextures(1, &texture_);
    }
    SmallPicture(const SmallPicture&) = delete;
    SmallPicture& operator=(const SmallPicture&) = delete;

    // `shows`: everything it is painted from. True, and it is empty, when that or the size is not as last time.
    bool begin(float width, float height, float scale, std::vector<float> shows) {
        const int w = std::max(1, paint::java_round(width * scale)), h = std::max(1, paint::java_round(height * scale));
        shows.insert(shows.end(), {width, height, scale});
        if (shows == shows_) return false;
        shows_ = std::move(shows);
        width_ = w, height_ = h, scale_ = scale;
        pixels_.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
        changed_ = true;
        return true;
    }

    // color(x, y): what it is filled with there.
    template <typename Fn>
        requires std::is_invocable_r_v<Paint, Fn, float, float>
    void fill(const Shape& s, const Fn& color) {
        cover(s, [&s](float x, float y) { return s.distance(x, y); }, color, 0);
    }
    void fill(const Shape& s, paint::Color c) {
        fill(s, [p = Paint::of(c)](float, float) { return p; });
    }
    void stroke(const Shape& s, float width, paint::Color c) {
        const auto line = [&s, width](float x, float y) { return std::abs(s.distance(x, y)) - width / 2; };
        cover(s, line, [p = Paint::of(c)](float, float) { return p; }, width / 2);
    }
    // One pixel of the texture.
    void put(int x, int y, const Paint& p) {
        if (x < 0 || y < 0 || x >= width_ || y >= height_ || p.a <= 0) return;
        std::uint32_t& under = pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)];
        const auto over = [&](float c, int below) { return std::min(255, static_cast<int>(c * 255.f + static_cast<float>(below) * (1 - p.a) + 0.5f)); };
        under = paint::pack(over(p.r, paint::red(under)), over(p.g, paint::green(under)), over(p.b, paint::blue(under)), over(p.a, paint::alpha(under)));
    }
    const std::vector<std::uint32_t>& pixels() const { return pixels_; }
    ImVec2 size() const { return {static_cast<float>(width_), static_cast<float>(height_)}; }

    ImTextureID texture() {
        if (!texture_) {
            glGenTextures(1, &texture_);
            glBindTexture(GL_TEXTURE_2D, texture_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        if (std::exchange(changed_, false)) {
            glBindTexture(GL_TEXTURE_2D, texture_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        return texture_;
    }

private:
    // Everything within `reach` of the shape, as far as it is inside `distance`.
    template <typename Distance, typename Fn>
    void cover(const Shape& s, const Distance& distance, const Fn& color, float reach) {
        const auto first = [&](float v) { return std::max(0, static_cast<int>(std::floor((v - reach) * scale_))); };
        const auto last = [&](float v, int size) { return std::min(size, static_cast<int>(std::ceil((v + reach) * scale_))); };
        for (int y = first(s.top); y < last(s.bottom, height_); ++y) {
            for (int x = first(s.left); x < last(s.right, width_); ++x) {
                const float covered = part(distance, x, y);
                if (covered <= 0) continue;
                put(x, y, color((static_cast<float>(x) + 0.5f) / scale_, (static_cast<float>(y) + 0.5f) / scale_) * covered);
            }
        }
    }
    // How much of a pixel is inside.
    template <typename Distance>
    float part(const Distance& distance, int x, int y) const {
        const auto at = [&](float dx, float dy) { return distance((static_cast<float>(x) + dx) / scale_, (static_cast<float>(y) + dy) / scale_) * scale_; };
        const float middle = at(0.5f, 0.5f);
        if (middle <= -0.75f) return 1;
        if (middle >= 0.75f) return 0;
        constexpr int kSide = 8;
        int inside = 0;
        for (int i = 0; i < kSide * kSide; ++i) {
            inside += at((static_cast<float>(i % kSide) + 0.5f) / kSide, (static_cast<float>(i / kSide) + 0.5f) / kSide) < 0;
        }
        return static_cast<float>(inside) / (kSide * kSide);
    }

    unsigned texture_ = 0;
    int width_ = 0, height_ = 0;
    float scale_ = 1;
    std::vector<float> shows_;
    std::vector<std::uint32_t> pixels_;
    bool changed_ = false;
};

}  // namespace mason::editor
