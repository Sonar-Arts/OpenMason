// The handles of a selection, and drags on the canvas as style. What is dragged is measured in device pixels and written in logical
// ones: divided by the scale of the document (UI scale x pixel ratio) and rounded to whole numbers, as an author would type them.
#pragma once

#include "uidoc/box.hpp"
#include "uidoc/node_commands.hpp"

#include <optional>

namespace mason::editor::uidoc {

struct ResizeHandle {
    int dx = 0, dy = 0;  // the edges it moves: -1 left / top, 1 right / bottom, 0 neither

    float x(const Box& b) const { return dx < 0 ? b.l : dx > 0 ? b.r : b.cx(); }
    float y(const Box& b) const { return dy < 0 ? b.t : dy > 0 ? b.b : b.cy(); }
    friend bool operator==(const ResizeHandle&, const ResizeHandle&) = default;
};
inline constexpr ResizeHandle kHandles[] = {{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}};  // NW N NE E SE S SW W

// The one within `radius` of a point, for a box on the screen. A tiny box has only its corners.
std::optional<ResizeHandle> handle_at(const Box& box, float x, float y, float radius);

Box resized(const Box& start, ResizeHandle h, float dx, float dy);  // edges never cross
// Width and height, and for an absolute element whose left or top edge moved its offset. `left` / `top`: what they are now, logical.
Declarations resize_style(const Box& start, const Box& end, ResizeHandle h, float scale, bool absolute, float left, float top);
Declarations move_style(float left, float top, float dx, float dy, float scale);
ui::Value whole_pixels(float logical);

}  // namespace mason::editor::uidoc
