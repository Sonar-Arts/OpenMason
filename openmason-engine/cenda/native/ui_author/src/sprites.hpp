// Sprite sheets (docs/ui-program/ui-sprites.md): regions and skins of one texture, a dependency of its own.
#pragma once

#include "archive.hpp"

namespace mason::ui {

enum class SheetScale { kStretch, kNineSlice, kTile, kInteger };
template <>
struct Words<SheetScale> { static constexpr std::string_view names[] = {"stretch", "nine-slice", "tile", "integer"}; };
enum class SheetFill { kStretch, kTile, kHidden };
template <>
struct Words<SheetFill> { static constexpr std::string_view names[] = {"stretch", "tile", "hidden"}; };
enum class SheetSampling { kNearest, kLinear };
template <>
struct Words<SheetSampling> { static constexpr std::string_view names[] = {"nearest", "linear"}; };

}  // namespace mason::ui

namespace mason::ui::author {

struct SheetSlice {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool none() const { return left == 0 && top == 0 && right == 0 && bottom == 0; }
};

struct SheetFrame {
    int x = 0, y = 0;
    double duration = 0;
    ValueMap unknown = {};
};

struct SheetSprite {
    std::string name;
    int x = 0, y = 0, w = 1, h = 1;
    double logical_width = 0, logical_height = 0, pivot_x = 0.5, pivot_y = 0.5;
    SheetSlice slice;
    SheetFill edges = SheetFill::kStretch, center = SheetFill::kStretch;
    std::optional<SheetScale> scale;
    std::optional<SheetSampling> sampling;
    std::optional<std::string> tint;
    double opacity = 1;
    std::vector<SheetFrame> frames;
    Loop loop = Loop::kLoop;
    ValueMap unknown = {};
};

struct SheetSkin {
    std::string name, normal;
    std::optional<std::string> hover, pressed, disabled, focused;
    ValueMap unknown = {};
    std::vector<std::string> regions() const;  // the sprites it names, "normal" first
};

struct SpriteSheet {
    std::string texture;  // the dependency it was made for
    int width = 1, height = 1;
    std::vector<SheetSprite> sprites;  // sorted by name
    std::vector<SheetSkin> skins;      // sorted by name
    ValueMap unknown = {};

    const SheetSprite* sprite(std::string_view name) const;
    const SheetSkin* skin(std::string_view name) const;
};

SpriteSheet read_sprites(RecordReader& r);
// None when it is not JSON. Whatever is wrong is in `findings`.
std::optional<SpriteSheet> read_sprites(std::string_view json, std::string_view entry, Findings& findings);
Value write_sprites(const SpriteSheet& s, Form form = Form::kCanonical);
Value write_sprite(const SheetSprite& s, Form form = Form::kCanonical);

struct SheetCheck {
    std::vector<std::string> regions, slices;  // sprites whose region or slice does not fit, sorted
    Findings findings;
};
// The sheet against the size its texture has now.
SheetCheck check_sprites(const SpriteSheet& s, int width, int height, std::string_view entry);
std::string slice_problem(const SheetSprite& s);  // empty: none

}  // namespace mason::ui::author
