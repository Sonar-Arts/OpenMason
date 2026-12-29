// Snapping of drags on the canvas: the edges and centre lines of what moves to those of the boxes around it, else to the grid. All in
// device pixels.
#pragma once

#include "uidoc/resize.hpp"

namespace mason::editor::uidoc {

struct Guide {  // a line to draw: at x = `at` between two y when it is vertical, else at y = `at`
    bool vertical = false;
    float at = 0, from = 0, to = 0;
    friend bool operator==(const Guide&, const Guide&) = default;
};
struct SnapSettings {
    bool edges = false, grid = false;
    float grid_step = 0, threshold = 0;
};
struct Snapped {
    float dx = 0, dy = 0;
    std::vector<Guide> guides;  // the grid has none
};

Snapped snap_move(const Box& moving, float dx, float dy, const std::vector<Box>& targets, const SnapSettings& s);
Snapped snap_resize(const Box& start, ResizeHandle h, float dx, float dy, const std::vector<Box>& targets, const SnapSettings& s);

}  // namespace mason::editor::uidoc
