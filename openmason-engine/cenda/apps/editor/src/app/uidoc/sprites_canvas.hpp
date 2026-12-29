// The texture of a sprite sheet with its regions: drag on empty texels to draw one, a region to move it, its edges to resize it and its dashed lines to
// set the insets of its nine-slice. The wheel zooms, the middle or right button moves it. Java: SpritesPanel.
#pragma once

#include "app/uidoc/sheet_texture.hpp"
#include "uidoc/sheet_drag.hpp"

namespace mason::editor::uiwork {

class SpritesCanvas {
public:
    void draw(uidoc::SheetDraft& draft, const SheetTexture& texture);  // into the room there is
    void fit() { fits_ = true, zoom_ = -1; }                           // all of the texture, until somebody moves or zooms it
    bool dragging() const { return drag_.what() != uidoc::SheetDrag::What::none; }

    // Where a texel was on screen in the last picture.
    ImVec2 on_screen(float x, float y) const { return {at_.x + x * at_.zoom, at_.y + y * at_.zoom}; }
    float zoom() const { return at_.zoom; }

private:
    void draw_picture(ImDrawList* dl, const uidoc::SheetDraft& draft, const SheetTexture& texture) const;
    void draw_chosen(ImDrawList* dl, const uidoc::author::SheetSprite& s) const;
    void mouse(uidoc::SheetDraft& draft, bool hovered, ImVec2 corner);

    uidoc::SheetDrag drag_;
    uidoc::SheetPlace at_;
    float zoom_ = -1, pan_x_ = 0, pan_y_ = 0;  // zoom_: pixels of a texel; below 0: to be fitted
    bool fits_ = true;
    ImVec2 fitted_for_{};
};

inline constexpr ImU32 kSpriteError = IM_COL32(0xFF, 0x40, 0x40, 0xFF), kSpriteGrid = IM_COL32(0xFF, 0xFF, 0xFF, 0x30);

}  // namespace mason::editor::uiwork
