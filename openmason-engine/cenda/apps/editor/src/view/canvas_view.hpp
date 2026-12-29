// The geometry of a canvas with boxes and links on it: how far it is moved and zoomed, where a box has its pins, and what lies
// under the mouse. Without ImGui; app/node_canvas.hpp draws it. Points are in the canvas's own units, or on screen, from its
// corner there.
#pragma once

#include <array>
#include <span>
#include <string>
#include <vector>

namespace mason::editor {

struct CanvasPoint {
    double x = 0, y = 0;
};

struct CanvasBox {
    static constexpr double kHeader = 26, kRow = 22, kFooter = 6, kMinWidth = 150;

    double x = 0, y = 0, width = 0, height = 0;  // x, y: its corner
    int inputs = 0, outputs = 0;                 // pins, on its left and its right side
    bool output_above = false;                   // its output is beside its title, not beside its first row

    static CanvasBox of(double x, double y, double width, int inputs, int outputs);  // as high as its pins need
    bool contains(CanvasPoint p) const;
    CanvasPoint pin(bool output, int index) const;
    CanvasPoint middle() const { return {x + width / 2, y + height / 2}; }
};

struct CanvasCurve {
    std::array<CanvasPoint, 4> points{};  // Bezier

    static CanvasCurve between(CanvasPoint output, CanvasPoint input);
    CanvasPoint at(double t) const;
    double distance(CanvasPoint p) const;
};

double distance_to_line(CanvasPoint p, CanvasPoint from, CanvasPoint to);

class CanvasView {
public:
    static constexpr double kMinZoom = 0.2, kMaxZoom = 2.5;

    double zoom() const { return zoom_; }
    CanvasPoint to_screen(CanvasPoint p) const { return {p.x * zoom_ + pan_.x, p.y * zoom_ + pan_.y}; }
    CanvasPoint to_canvas(CanvasPoint s) const { return {(s.x - pan_.x) / zoom_, (s.y - pan_.y) / zoom_}; }

    void pan(double dx, double dy) { pan_ = {pan_.x + dx, pan_.y + dy}; }  // on screen
    void set_zoom(double zoom);
    void zoom_about(CanvasPoint screen, double factor);  // what is there stays there
    // So that all boxes are to be seen in a view of this size.
    void frame(std::span<const CanvasBox> boxes, double width, double height, double most = 1.25, double margin = 60);

    // By their place in the list; -1: none. The last of several is on top.
    int box_at(std::span<const CanvasBox> boxes, CanvasPoint screen) const;
    struct Pin {
        int box = -1;
        bool output = false;
        int index = 0;
        friend bool operator==(const Pin&, const Pin&) = default;
    };
    Pin pin_at(std::span<const CanvasBox> boxes, CanvasPoint screen, double reach) const;
    Pin pin_at(std::span<const CanvasBox> boxes, CanvasPoint screen, double reach, bool output) const;  // on one side
    std::vector<int> boxes_in(std::span<const CanvasBox> boxes, CanvasPoint corner, CanvasPoint other) const;
    int curve_at(std::span<const CanvasCurve> curves, CanvasPoint screen, double reach) const;  // the nearest

private:
    CanvasPoint pan_;
    double zoom_ = 1;
};

}  // namespace mason::editor
