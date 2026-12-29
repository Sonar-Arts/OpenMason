// Strokes that are painted again on the other side of an axis.
#pragma once

#include "paint/pixels.hpp"

#include <map>
#include <utility>

namespace mason::editor::paint {

enum class Mirror { none, horizontal, vertical, quadrant };

struct Symmetry {
    Mirror mode = Mirror::none;
    int offset_x = 0, offset_y = 0;  // of the axes, from the middle
    bool show_axes = true;
    // By the tool's name in the Java editor. Only pencil and eraser look here; the others can be switched on and do nothing, as there.
    std::map<std::string, bool, std::less<>> tools = {{"PencilTool", true}, {"BrushTool", true},  {"EraserTool", true},
                                                      {"FillTool", false},  {"LineTool", false},  {"ShapeTool", false},
                                                      {"ColorPickerTool", false}, {"RectangleSelectionTool", false}, {"SelectionBrushTool", false}};

    bool active() const { return mode != Mirror::none; }
    bool is_on_for(std::string_view tool) const {
        const auto it = tools.find(tool);
        return it != tools.end() && it->second;
    }
    // Where the axes are, in pixels: the middle of a pixel is a whole number.
    float axis_x(int width) const { return static_cast<float>(width - 1) / 2.0f + static_cast<float>(offset_x); }
    float axis_y(int height) const { return static_cast<float>(height - 1) / 2.0f + static_cast<float>(offset_y); }
};

// The other places of a point, or of a line: none twice, and not the ones it has itself.
std::vector<Point> mirrored(const Symmetry& s, Point p, int width, int height);
std::vector<std::pair<Point, Point>> mirrored(const Symmetry& s, Point from, Point to, int width, int height);

}  // namespace mason::editor::paint
