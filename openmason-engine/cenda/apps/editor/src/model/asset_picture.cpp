#include "model/asset_picture.hpp"

#include "omformat/omo.hpp"

#include <algorithm>

namespace mason::editor {

namespace om = cenda::omformat::omo;
using cenda::omformat::RgbaImage;

namespace {

std::span<const std::byte> bytes(std::string_view s) { return std::as_bytes(std::span(s)); }

RgbaImage decoded(std::span<const std::byte> png) {
    RgbaImage out;
    if (!png.empty()) cenda::omformat::decode_image(png, out);
    return out;
}

RgbaImage stretched(const RgbaImage& image, int width, int height) {
    RgbaImage out{width, height, std::vector<unsigned char>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)};
    for (int y = 0; y < height; ++y) {
        const int from_y = (2 * y + 1) * image.height / (2 * height);
        for (int x = 0; x < width; ++x) {
            const int from_x = (2 * x + 1) * image.width / (2 * width);
            const auto from = (static_cast<std::ptrdiff_t>(from_y) * image.width + from_x) * 4;
            std::copy_n(image.pixels.begin() + from, 4, out.pixels.begin() + (static_cast<std::ptrdiff_t>(y) * width + x) * 4);
        }
    }
    return out;
}

}  // namespace

RgbaImage model_picture(std::string_view omo) {
    const om::Document d = om::read(bytes(omo));
    if (d.face_textures) {
        const auto& [mappings, materials] = *d.face_textures;
        const auto png = [&](const om::Material& m) -> std::span<const std::byte> {
            const auto it = m.texture_file ? std::ranges::find(d.images, *m.texture_file, &om::Image::name) : d.images.end();
            return it == d.images.end() ? std::span<const std::byte>() : std::span<const std::byte>(it->data);
        };
        if (const auto front = std::ranges::find(mappings, 0, &om::FaceMapping::face_id); front != mappings.end()) {
            const auto m = std::ranges::find(materials, front->material_id, &om::Material::material_id);
            if (m != materials.end() && !png(*m).empty()) return decoded(png(*m));
        }
        for (const om::Material& m : materials) {
            if (!png(m).empty()) return decoded(png(m));
        }
    }
    if (d.texture.empty()) return {};
    const om::omt::Texture own = om::omt::read(d.texture);
    const auto shown = std::ranges::find_if(own.layers, [](const om::omt::Layer& l) { return l.visible && !l.png.empty(); });
    if (shown != own.layers.end()) return decoded(shown->png);
    return own.layers.empty() ? RgbaImage{} : decoded(own.layers.front().png);
}

RgbaImage texture_picture(std::string_view omt) {
    const om::omt::Texture t = om::omt::read(bytes(omt));
    RgbaImage out;
    if (t.width <= 0 || t.height <= 0) return out;
    for (const om::omt::Layer& l : t.layers) {
        if (!l.visible || l.png.empty()) continue;
        if (out.width == 0) out = {t.width, t.height, std::vector<unsigned char>(static_cast<std::size_t>(t.width) * static_cast<std::size_t>(t.height) * 4)};
        const RgbaImage layer = decoded(l.png);
        if (layer.width > 0) cenda::omformat::blend_over(out.pixels, stretched(layer, t.width, t.height).pixels, 1);
    }
    return out;
}

RgbaImage framed_picture(const RgbaImage& image, int size) {
    if (image.width <= 0 || image.height <= 0) return {};
    constexpr int kSquare = 8;
    RgbaImage out = stretched(image, size, size);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            unsigned char* const p = &out.pixels[static_cast<std::size_t>(y * size + x) * 4];
            const bool frame = x == 0 || y == 0 || x == size - 1 || y == size - 1;
            const int back = (x / kSquare + y / kSquare) % 2 ? 0x99 : 0xCC, alpha = p[3];
            for (int c = 0; c < 3; ++c) p[c] = static_cast<unsigned char>(frame ? 0x66 : (p[c] * alpha + back * (255 - alpha)) / 255);
            p[3] = 255;
        }
    }
    return out;
}

}  // namespace mason::editor
