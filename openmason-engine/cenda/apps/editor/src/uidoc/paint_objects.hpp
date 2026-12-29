// What a painted document refers to, held in memory: typefaces, pictures, a surface on the CPU. Shared by all documents, and by threads.
#pragma once

#include "entries.hpp"
#include "omformat/image.hpp"
#include "uidoc/texture_files.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

struct mp_object;
struct mp_surface;

namespace mason::editor::uidoc {

namespace ui = mason::ui;
namespace author = mason::ui::author;

// Whether documents can run and be painted here: libmason_paint is there and fits. Empty when they can, else why not.
const std::string& paint_problem();

class PaintObject {
public:
    explicit PaintObject(mp_object* object) : object_(object) {}
    ~PaintObject();
    PaintObject(const PaintObject&) = delete;
    PaintObject& operator=(const PaintObject&) = delete;

    const mp_object* get() const { return object_; }
    double address() const { return static_cast<double>(reinterpret_cast<std::uintptr_t>(object_)); }  // as the runtime names it

private:
    mp_object* object_;
};

using Typeface = std::shared_ptr<const PaintObject>;
Typeface typeface_from(std::string_view font);  // null: these bytes are no font
Typeface typeface_of(const author::Bytes& font);  // the same, read once
Typeface tool_typeface();  // the editor's own, for text when no game brings a font

struct Texture {
    PaintObject image;
    int width, height;
};
using TexturePtr = std::shared_ptr<const Texture>;
// A PNG, an .omt with its visible layers over each other, or a container of one. Null: none of them. The same bytes are decoded once
// for as long as somebody has the texture.
TexturePtr texture_from(const author::Bytes& bytes, const Containers& containers = {});
TexturePtr texture_from(const cenda::omformat::RgbaImage& image);
cenda::omformat::RgbaImage pixels_of(const Texture& t);  // not premultiplied

// A picture on the CPU to paint on. Throws std::runtime_error when there cannot be one.
class RasterSurface {
public:
    RasterSurface(int width, int height);
    ~RasterSurface();
    RasterSurface(const RasterSurface&) = delete;
    RasterSurface& operator=(const RasterSurface&) = delete;

    mp_surface& get() const { return *surface_; }
    int width() const { return width_; }
    int height() const { return height_; }
    std::uint32_t color(int x, int y) const;    // 0xAARRGGBB, not premultiplied
    cenda::omformat::RgbaImage image() const;   // not premultiplied
    // As it is in memory: premultiplied, a row after the other, `bgra` or RGBA.
    struct Pixels {
        const unsigned char* data;
        int row_bytes;
        bool bgra;
    };
    Pixels pixels() const;

private:
    mp_surface* surface_;
    int width_, height_;
};
void clear(mp_surface& surface, std::uint32_t argb);

}  // namespace mason::editor::uidoc
