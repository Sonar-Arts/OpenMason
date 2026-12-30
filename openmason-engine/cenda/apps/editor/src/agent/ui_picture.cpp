#include "agent/ui_picture.hpp"

#include "paint/texture_document.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::agent {

using cenda::omformat::RgbaImage;

namespace {

int rounded(float v) { return static_cast<int>(std::floor(static_cast<double>(v) + 0.5)); }
unsigned char part(float v) { return static_cast<unsigned char>(std::clamp(rounded(v), 0, 255)); }

// One row of the smaller picture while what falls into it is added up.
struct Row {
    explicit Row(int width) : sums(static_cast<std::size_t>(width)) {}
    std::vector<std::array<float, 4>> sums;  // premultiplied

    void add(const RgbaImage& image, int y, int down) {
        const int width = static_cast<int>(sums.size());
        const unsigned char* from = image.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) * 4;
        std::array<float, 4> c{};
        for (int sx = 0, dx = 0, left = 0, room = image.width; sx < image.width;) {
            if (left == 0) {
                left = width;
                c = {static_cast<float>(from[0]), static_cast<float>(from[1]), static_cast<float>(from[2]), static_cast<float>(from[3])};
                from += 4;
                if (c[3] != 255.0f) {
                    const float scale = c[3] / 255.0f;
                    for (std::size_t i = 0; i < 3; ++i) c[i] *= scale;
                }
            }
            const int across = std::min(left, room);
            const float much = static_cast<float>(across) * static_cast<float>(down);
            for (std::size_t i = 0; i < 4; ++i) sums[static_cast<std::size_t>(dx)][i] += much * c[i];
            if ((left -= across) == 0) ++sx;
            if ((room -= across) == 0) ++dx, room = image.width;
        }
    }

    void finish(const RgbaImage& image, unsigned char* to) {
        const float all = static_cast<float>(image.width) * static_cast<float>(image.height);
        for (std::array<float, 4>& s : sums) {
            const int alpha = std::clamp(rounded(s[3] / all), 0, 255);
            const float by = alpha == 0 || alpha == 255 ? all : s[3] / 255;
            for (std::size_t i = 0; i < 3; ++i) *to++ = part(s[i] / by);
            *to++ = static_cast<unsigned char>(alpha);
            s = {};
        }
    }
};

}  // namespace

RgbaImage shrunk(const RgbaImage& image, int longest) {
    const int side = std::max(image.width, image.height);
    if (side <= longest) return image;
    const auto smaller = [&](int n) { return std::max(1, rounded(static_cast<float>(n) * static_cast<float>(longest) / static_cast<float>(side))); };
    RgbaImage out{smaller(image.width), smaller(image.height), {}};
    out.pixels.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4);
    Row row(out.width);
    unsigned char* to = out.pixels.data();
    for (int sy = 0, left = out.height, room = image.height; sy < image.height;) {
        const int down = std::min(left, room);
        row.add(image, sy, down);
        if ((room -= down) == 0) {
            row.finish(image, to);
            to += static_cast<std::size_t>(out.width) * 4;
            room = image.height;
        }
        if ((left -= down) == 0) ++sy, left = out.height;
    }
    return out;
}

Picture picture_of(const RgbaImage& image) { return {paint::write_png(paint::pixels_of(image))}; }

}  // namespace mason::editor::agent
