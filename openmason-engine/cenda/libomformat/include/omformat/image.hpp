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

}  // namespace cenda::omformat
