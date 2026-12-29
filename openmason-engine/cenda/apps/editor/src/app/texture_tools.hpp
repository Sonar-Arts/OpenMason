// The tools of the Texture Editor: the strip with their pictures, and the row with what the one in hand can be set to.
#pragma once

#include "app/small_picture.hpp"
#include "app/ui.hpp"
#include "core/preferences.hpp"
#include "paint/painter.hpp"

#include <array>

namespace mason::editor {

class ToolStrip {
public:
    ToolStrip() = default;
    ~ToolStrip();
    ToolStrip(const ToolStrip&) = delete;
    ToolStrip& operator=(const ToolStrip&) = delete;

    void draw(paint::Painter& painter);  // into the current window

private:
    // The pictures of all tools below each other, `side` pixels wide.
    struct Sheet {
        int side = 0;
        std::vector<unsigned char> pixels;
        static Sheet read(const char* name);
    };

    void paint_strip(const paint::Painter& painter, int hovered);
    void paint_icon(int icon, float x, float y);
    void draw_shapes(paint::Painter& painter);

    SmallPicture strip_;
    Sheet small_, large_;  // small_ as they are shown at the standard size
    std::array<unsigned, 3> shapes_{};
    bool tried_ = false;
};

inline constexpr float kToolOptionsHeight = 32;
void draw_tool_options(paint::Painter& painter, Preferences& preferences);  // a child of its own, with the line below it

}  // namespace mason::editor
