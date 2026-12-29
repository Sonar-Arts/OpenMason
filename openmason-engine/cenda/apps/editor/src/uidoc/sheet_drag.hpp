// What dragging does on the canvas of a sprite sheet, and where the pieces of a sprite land in its preview. Without a window. Java: SpritesPanel.
#pragma once

#include "sprite.hpp"
#include "uidoc/sheet_draft.hpp"

namespace mason::editor::uidoc {

// Where the texture is on screen: its corner, and how large a texel is.
struct SheetPlace {
    float x = 0, y = 0, zoom = 1;
    int width = 0, height = 0;  // of the texture, in texels

    int texel_x(float at) const;
    int texel_y(float at) const;
    bool inside(int tx, int ty) const { return tx >= 0 && ty >= 0 && tx < width && ty < height; }
};

class SheetDrag {
public:
    enum class What { none, create, move, resize, slice, pan };

    What what() const { return what_; }
    void pan() { what_ = What::pan; }
    // The mouse goes down at (x, y) on screen: on an edge of the chosen sprite, a line of its nine-slice, a sprite, or on nothing, where a new
    // one begins. `grip`: how near is on an edge.
    void begin(SheetDraft& draft, const SheetPlace& at, float x, float y, float grip);
    void to(SheetDraft& draft, const SheetPlace& at, float x, float y) const;
    void end(SheetDraft& draft, const SheetPlace& at, float x, float y);  // a click makes no sprite, it only chooses nothing

private:
    enum Side { kLeft = 1, kTop = 2, kRight = 4, kBottom = 8 };

    What what_ = What::none;
    int sides_ = 0;           // that move
    int from_x_ = 0, from_y_ = 0;  // texels
    author::SheetSprite was_;
};

// `v` between `low` and `high`, and `low` when those are the wrong way round: a texture that shrank leaves regions outside of it, and dragging
// them has to mend that.
int within(int v, int low, int high);

// The sprite in a rect on screen, as the runtime lays it out: `scale` pixels a logical one, `seconds` into its animation.
std::vector<ui::Patch> sprite_preview(const author::SheetSprite& s, const ui::Rect& to, float scale, double seconds);

}  // namespace mason::editor::uidoc
