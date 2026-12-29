// Where something dropped on the canvas goes: into the innermost container under the pointer, before the first child whose middle lies
// past the pointer along its direction. With the line to show for it.
#pragma once

#include "uidoc/box.hpp"
#include "uidoc/tree.hpp"

namespace mason::editor::uidoc {

// What has to be known of a running document.
struct CanvasElement {
    std::string parent;                // its key; empty for the root
    ui::Rect rect = {};                // in device pixels
    std::string direction = "column";  // flex-direction
    bool absolute = false;             // position: absolute
};
struct CanvasElements {
    std::string root;  // its key; empty: nothing runs
    std::function<std::string(float x, float y)> hit;  // the topmost element there as the designer hits it; empty: none
    std::function<std::optional<CanvasElement>(const std::string& key)> find;
};

struct Drop {
    Place place;
    std::string container;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the line, in device pixels
};
// `dragged`: nodes that move; neither they nor what is in them can take the drop.
std::optional<Drop> drop_at(const CanvasElements& elements, const ui::Node& root, float x, float y, const Names& dragged);

}  // namespace mason::editor::uidoc
