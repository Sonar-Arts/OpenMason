#include "uidoc/paint_objects.hpp"

#include "core/embedded.hpp"
#include "core/log.hpp"
#include "omformat/omo.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <stdexcept>

#ifdef MASON_EDITOR_PAINT
#include "mason/paint.h"
#include "mason/ui.h"
#endif

namespace mason::editor::uidoc {

using cenda::omformat::RgbaImage;

#ifdef MASON_EDITOR_PAINT

const std::string& paint_problem() {
    static const std::string problem = [] {
        if (mp_abi_version() != MP_ABI_VERSION || mui_abi_version() != MUI_ABI_VERSION) {
            return "libmason_paint is of another build: its ABI is " + std::to_string(mp_abi_version()) + " and " + std::to_string(mui_abi_version()) + ", not " +
                   std::to_string(MP_ABI_VERSION) + " and " + std::to_string(MUI_ABI_VERSION);
        }
        return std::string();
    }();
    return problem;
}

PaintObject::~PaintObject() { mp_object_destroy(object_); }

namespace {

const std::uint8_t* raw(std::string_view s) { return reinterpret_cast<const std::uint8_t*>(s.data()); }

mp_object* image_from(const void* pixels, int width, int height, int format) {
    return mp_image_from_pixels(static_cast<const std::uint8_t*>(pixels), width, height, std::int64_t{width} * 4, format);
}

// Empty for bytes that are no picture.
RgbaImage decoded(std::string_view png, int format) {
    RgbaImage out;
    if (png.empty() || mp_decode_pixels(raw(png), std::ssize(png), format, &out.width, &out.height, nullptr, 0) != MP_OK) return {};
    out.pixels.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4);
    if (mp_decode_pixels(raw(png), std::ssize(png), format, &out.width, &out.height, out.pixels.data(), std::ssize(out.pixels)) != MP_OK) return {};
    return out;
}

TexturePtr texture_of(const void* pixels, int width, int height, int format) {
    mp_object* image = image_from(pixels, width, height, format);
    return image == nullptr ? nullptr : TexturePtr(new Texture{PaintObject(image), width, height});
}

}  // namespace

Typeface typeface_from(std::string_view font) {
    if (!paint_problem().empty()) return nullptr;
    mp_object* face = mp_typeface_from_data(raw(font), std::ssize(font));
    return face == nullptr ? nullptr : std::make_shared<const PaintObject>(face);
}

namespace {

// Of another size than its canvas: as Java's MTexture stretches it.
RgbaImage fitted(RgbaImage image, int width, int height) {
    if (image.width == width && image.height == height) return image;
    RgbaImage out{width, height, std::vector<unsigned char>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)};
    for (int y = 0; y < height; ++y) {
        const int from_y = static_cast<int>((y + 0.5) * image.height / height);
        for (int x = 0; x < width; ++x) {
            const int from_x = static_cast<int>((x + 0.5) * image.width / width);
            std::copy_n(image.pixels.begin() + (std::ptrdiff_t{from_y} * image.width + from_x) * 4, 4, out.pixels.begin() + (std::ptrdiff_t{y} * width + x) * 4);
        }
    }
    return out;
}

TexturePtr decode(std::string bytes, const Containers& containers) {
    // A plain PNG is premultiplied by its decoder, as games load theirs; layers are blended with straight alpha.
    if (bytes.starts_with("\x89PNG\r\n\x1a\n")) {
        const RgbaImage png = decoded(bytes, MP_N32_PREMUL);
        return png.width == 0 ? nullptr : texture_of(png.pixels.data(), png.width, png.height, MP_N32_PREMUL);
    }
    try {
        bytes = plain_texture(std::move(bytes), containers);
        const auto omt = cenda::omformat::omo::omt::read(std::as_bytes(std::span(bytes)));
        const int width = std::max(1, omt.width), height = std::max(1, omt.height);
        RgbaImage out{width, height, std::vector<unsigned char>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)};
        for (const auto& layer : omt.layers) {
            if (!layer.visible || layer.png.empty()) continue;
            RgbaImage pixels = decoded({reinterpret_cast<const char*>(layer.png.data()), layer.png.size()}, MP_RGBA_UNPREMUL);
            if (pixels.width == 0) log_warning("Could not decode layer '{}'; skipping", layer.name);
            else cenda::omformat::blend_over(out.pixels, fitted(std::move(pixels), width, height).pixels, layer.opacity);
        }
        return texture_from(out);
    } catch (const std::exception&) {
        return nullptr;
    }
}

}  // namespace

TexturePtr texture_from(const RgbaImage& image) { return texture_of(image.pixels.data(), image.width, image.height, MP_RGBA_UNPREMUL); }

RgbaImage pixels_of(const Texture& t) {
    RgbaImage out{t.width, t.height, std::vector<unsigned char>(static_cast<std::size_t>(t.width) * static_cast<std::size_t>(t.height) * 4)};
    return mp_image_read_pixels(t.image.get(), MP_RGBA_UNPREMUL, out.pixels.data(), std::ssize(out.pixels)) == MP_OK ? out : RgbaImage{};
}

RasterSurface::RasterSurface(int width, int height) : surface_(mp_raster_create(width, height)), width_(width), height_(height) {
    if (surface_ == nullptr) throw std::runtime_error(mp_last_error());
}
RasterSurface::~RasterSurface() { mp_surface_destroy(surface_); }
std::uint32_t RasterSurface::color(int x, int y) const { return mp_surface_color_at(surface_, x, y); }
RasterSurface::Pixels RasterSurface::pixels() const {
    std::int32_t row_bytes = 0, bgra = 0;
    mp_surface_info(surface_, nullptr, nullptr, &row_bytes, &bgra);
    return {static_cast<const unsigned char*>(mp_surface_pixels(surface_)), row_bytes, bgra != 0};
}
void clear(mp_surface& surface, std::uint32_t argb) { mp_surface_clear(&surface, argb); }

#else

const std::string& paint_problem() {
    static const std::string problem = "UI documents cannot be shown on this platform: the painting library is not built for it";
    return problem;
}
PaintObject::~PaintObject() = default;
Typeface typeface_from(std::string_view) { return nullptr; }
TexturePtr texture_from(const RgbaImage&) { return nullptr; }
RgbaImage pixels_of(const Texture&) { return {}; }
namespace {
TexturePtr decode(const std::string&, const Containers&) { return nullptr; }
}  // namespace
RasterSurface::RasterSurface(int width, int height) : surface_(nullptr), width_(width), height_(height) { throw std::runtime_error(paint_problem()); }
RasterSurface::~RasterSurface() = default;
std::uint32_t RasterSurface::color(int, int) const { return 0; }
RasterSurface::Pixels RasterSurface::pixels() const { return {}; }
void clear(mp_surface&, std::uint32_t) {}

#endif

RgbaImage RasterSurface::image() const {
    RgbaImage out{width_, height_, {}};
    out.pixels.reserve(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4);
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const std::uint32_t c = color(x, y);
            for (const int shift : {16, 8, 0, 24}) out.pixels.push_back(static_cast<unsigned char>(c >> shift));
        }
    }
    return out;
}

// Fonts are few and small: they stay for as long as the program runs. A miss is remembered, too.
Typeface typeface_of(const author::Bytes& font) {
    static std::mutex mutex;
    static std::map<std::string, Typeface> known;
    const std::lock_guard lock(mutex);
    const auto [it, added] = known.try_emplace(font.sha256());
    if (added) {
        it->second = typeface_from(font.text());
        if (it->second == nullptr) log_warning("UI font {} could not be decoded", it->first);
    }
    return it->second;
}

Typeface tool_typeface() {
    static const Typeface face = typeface_from(embedded_file("/fonts/JetBrainsMono-Regular.ttf").value_or(""));
    return face;
}

TexturePtr texture_from(const author::Bytes& bytes, const Containers& containers) {
    static std::mutex mutex;
    static std::map<std::string, std::weak_ptr<const Texture>> known;
    if (!paint_problem().empty()) return nullptr;
    const std::string& key = bytes.sha256();
    {
        const std::lock_guard lock(mutex);
        if (const auto it = known.find(key); it != known.end()) if (TexturePtr t = it->second.lock()) return t;
    }
    TexturePtr made = decode(bytes.text(), containers);
    if (made == nullptr) return nullptr;
    const std::lock_guard lock(mutex);
    std::erase_if(known, [](const auto& t) { return t.second.expired(); });
    known[key] = made;
    return made;
}

}  // namespace mason::editor::uidoc
