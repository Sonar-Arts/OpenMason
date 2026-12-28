// Encoded images to pixels.
#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace cenda::omformat {

struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> pixels;  // 4 bytes a pixel, straight alpha, rows top first
};

// Decodes PNG or JPEG bytes (16-bit samples are reduced to 8). False, with `out` empty, for bytes that are neither or
// are broken.
bool decode_image(std::span<const std::byte> bytes, RgbaImage& out);

// Puts `over` on `under` (RGBA bytes of one size, straight alpha), as a layer of that opacity.
void blend_over(std::span<unsigned char> under, std::span<const unsigned char> over, float opacity);

}  // namespace cenda::omformat
