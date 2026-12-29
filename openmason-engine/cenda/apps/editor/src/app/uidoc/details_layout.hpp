// The controls for the layout of an element: its position with a diagram of what it is pinned to, its size, the flex settings of a container as cells with
// glyphs, its own as an item of one, and a box to drag margins and paddings in. Java: LayoutSection.
#pragma once

#include "app/uidoc/details_rows.hpp"

namespace mason::editor::uiwork {

void draw_layout(Shared& s, DetailRows& rows);

}  // namespace mason::editor::uiwork
