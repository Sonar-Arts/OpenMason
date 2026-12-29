// The texture of a sprite sheet as ImGui draws it: every texel sharp. Java: SheetTexture.
#pragma once

#include "uidoc/paint_objects.hpp"

#include <imgui.h>

namespace mason::editor::uiwork {

class SheetTexture {
public:
    SheetTexture() = default;
    ~SheetTexture();
    SheetTexture(const SheetTexture&) = delete;
    SheetTexture& operator=(const SheetTexture&) = delete;

    void show(uidoc::TexturePtr picture);  // uploaded when it is another
    // Around what is drawn of it: ImGui's own sampler counts, not what the texture says.
    ImTextureID begin(ImDrawList* dl) const;
    void end(ImDrawList* dl) const;
    int width() const { return shown_ ? shown_->width : 0; }
    int height() const { return shown_ ? shown_->height : 0; }

private:
    uidoc::TexturePtr shown_;
    unsigned texture_ = 0;
};

}  // namespace mason::editor::uiwork
