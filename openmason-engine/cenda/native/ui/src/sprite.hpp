// A region of a texture as it is drawn (docs/ui-program/ui-sprites.md): which frame of it shows when, and where its pieces land. Without a canvas:
// ui_sprite.hpp draws it, and an editor previews it.
#pragma once

#include "geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace mason::ui {

struct SpriteFrame {
    int x = 0, y = 0;
    double duration = 0;
    friend bool operator==(const SpriteFrame&, const SpriteFrame&) = default;
};
enum class SpriteLoop { kLoop, kOnce, kPingPong };
enum class SpriteFill { kStretch, kTile, kHidden };
enum class ImageScale { kStretch, kNineSlice, kTile, kInteger };

struct SpriteSlice {
    int left = 0, top = 0, right = 0, bottom = 0;
    friend bool operator==(const SpriteSlice&, const SpriteSlice&) = default;
};

struct Sprite {
    std::string name;
    int x = 0, y = 0, w = 0, h = 0;
    double logical_width = 0, logical_height = 0;  // 0: w, h
    double pivot_x = 0.5, pivot_y = 0.5;
    SpriteSlice slice;
    SpriteFill edges = SpriteFill::kStretch, center = SpriteFill::kStretch;
    std::optional<ImageScale> scale;  // none: nine-slice when sliced, else stretched
    std::optional<bool> linear;      // none: the element's -sb-sampling
    uint32_t tint = 0xFFFFFFFF;
    double opacity = 1;
    std::vector<SpriteFrame> frames;
    SpriteLoop loop = SpriteLoop::kLoop;
    bool slice_usable = true;  // false: the slice no longer fits its texture; drawn stretched

    double layout_width() const { return logical_width > 0 ? logical_width : w; }
    double layout_height() const { return logical_height > 0 ? logical_height : h; }
    friend bool operator==(const Sprite&, const Sprite&) = default;
};

// Which frame shows `time` seconds in, and when that changes next (infinity: never).
struct FrameTime {
    std::size_t index = 0;
    double next = std::numeric_limits<double>::infinity();
};
FrameTime frame_at(const std::vector<SpriteFrame>& frames, SpriteLoop loop, double time);

// One draw of a sprite: source pixels into a device rect. A tiled axis repeats the source at `tile_kx` / `tile_ky`
// device pixels per source pixel.
struct Patch {
    int sx, sy, sw, sh;
    Rect to;
    bool tile_x = false, tile_y = false;
    float tile_kx = 0, tile_ky = 0;
};
// `x`, `y`: the current frame's region. kx, ky: device pixels per source pixel. `snap`: nearest sampling, whose corners
// and tiles keep whole pixels.
std::vector<Patch> lay_out_sprite(const Sprite& s, int x, int y, ImageScale mode, const Rect& to, float kx, float ky, bool snap);

}  // namespace mason::ui
