// Pixels that are lifted out of a layer and moved, scaled and turned before they are put down again.
#pragma once

#include "paint/pixels.hpp"

namespace mason::editor::paint {

// Around the middle of what is moved. Scales are never zero; degrees go from -180 to 180.
struct Placement {
    double x = 0, y = 0, scale_x = 1, scale_y = 1, degrees = 0;

    static Placement of(double x, double y, double scale_x, double scale_y, double degrees);
    bool is_identity() const;
    std::string describe() const;  // "move (1.0, 0.0) - rotate 90.0 deg"
    friend bool operator==(const Placement&, const Placement&) = default;
};

struct Spot {
    double x = 0, y = 0;
};
// Between the corner of this box and the canvas.
Spot to_canvas(Spot local, const Box& box, const Placement& p);
Spot to_local(Spot on_canvas, const Box& box, const Placement& p);

// What was selected, as it was.
struct Lifted {
    SelectionPtr selection;
    Box bounds;
    int canvas_width = 0, canvas_height = 0;
    std::vector<Color> pixels;
    std::vector<char> inside;
    MaskPtr mask;

    static Lifted of(const Pixels& canvas, const SelectionPtr& selection);
    bool may_show(int x, int y) const;
};

struct Placed {
    Box bounds;
    std::vector<Color> pixels;
    std::vector<char> inside;
    int count = 0;

    bool empty() const { return count == 0; }
};
// The nearest pixel, cut off at the canvas.
Placed place(const Lifted& lifted, const Placement& p);

enum class Grip { none, north_west, north_east, south_east, south_west, north, east, south, west, rotate, pivot };
inline constexpr std::array kGrips{Grip::north_west, Grip::north_east, Grip::south_east, Grip::south_west, Grip::north,
                                   Grip::east,       Grip::south,      Grip::west,       Grip::rotate,     Grip::pivot};
// How a canvas lies on the screen.
struct OnScreen {
    float x = 0, y = 0, zoom = 1, pan_x = 0, pan_y = 0;
    std::array<float, 2> of(Spot p) const {
        return {static_cast<float>(p.x * static_cast<double>(zoom) + static_cast<double>(pan_x) + static_cast<double>(x)),
                static_cast<float>(p.y * static_cast<double>(zoom) + static_cast<double>(pan_y) + static_cast<double>(y))};
    }
};
std::array<std::array<float, 2>, 4> corners_on_screen(const Box& box, const Placement& p, const OnScreen& on);  // from the top left, clockwise
std::array<float, 2> grip_on_screen(Grip grip, const Box& box, const Placement& p, const OnScreen& on);
Grip grip_at(float mouse_x, float mouse_y, const Box& box, const Placement& p, const OnScreen& on);

}  // namespace mason::editor::paint
