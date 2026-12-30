// Pixels as text, and back: a glyph a colour, for whoever cannot look at a picture. Over plain pixels, whatever they are of: a layer, the texture
// of a face, a sprite (paint::pixels_of makes them from any picture).
#pragma once

#include "agent/tool.hpp"
#include "paint/pixels.hpp"

namespace mason::editor::agent {

struct PixelTextOptions {
    int tolerance = 0;  // colours this near to each other share a glyph
    int colors = 76;    // glyphs at most, and there are no more
    int opaque = 8;     // the alpha from which on a pixel is there
    bool runs = false, hex = false, rulers = true;

    // tolerance, max_colors, alpha_threshold, rle, hex, rulers. Throws Refusal.
    static PixelTextOptions of(const Value& args);
};

// The argument "rect", or all of it. kind: what it has to lie in, "canvas" or "texture". Throws Refusal.
paint::Box pixel_rect(const Value& args, int width, int height, std::string_view kind);

// {x, y, width, height, opaquePixels, .., legend, rows, grid, rle, hexRows} of this part of them, which has to lie within.
Value describe_pixels(const paint::Pixels& pixels, const paint::Box& in, const PixelTextOptions& options);

// "dark muted orange"
std::string color_name(paint::Color c);
// "#rrggbb", with "aa" behind it only when it is not opaque.
std::string color_text(paint::Color c);
// "#rrggbb[aa]" or "r,g,b[,a]". Throws Refusal.
paint::Color color_from(std::string_view text);

struct PixelWrite {
    int x, y;
    paint::Color color;
};
// The arguments "rows", "legend", "x", "y" and "clear_dots", as describe_pixels writes them: '.' stays as it is, or is cleared, and ' ' always
// stays. Throws Refusal.
std::vector<PixelWrite> pixel_grid(const Value& args);
// "pixels": [x,y,r,g,b,a, ...]. Throws Refusal.
std::vector<PixelWrite> pixel_list(const Value& args);

// A rectangle's pixels as [r,g,b,a, ...], row by row.
Array rgba_list(const paint::Pixels& pixels, const paint::Box& in);

}  // namespace mason::editor::agent
