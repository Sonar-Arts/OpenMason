// Where the designer shows a document: its device pixels ("frame") on the screen. The zoom only scales the picture, never the UI scale
// the document is laid out with, so that 100 % shows the very pixels the game would draw.
#pragma once

#include <array>
#include <cmath>

namespace mason::editor::uidoc {

class CanvasTransform {
public:
    static constexpr float kMinZoom = 0.05f, kMaxZoom = 16.0f;
    static constexpr std::array kStops{0.1f, 0.125f, 0.25f, 0.333f, 0.5f, 0.667f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f};

    float zoom() const { return zoom_; }
    float pan_x() const { return pan_x_; }
    float pan_y() const { return pan_y_; }
    void set(float zoom, float pan_x, float pan_y);
    void set_origin(float x, float y) { origin_x_ = x, origin_y_ = y; }  // where the panel begins on the screen, each frame
    // At 100 % and its multiples the frame lies on whole pixels of the screen, so that none of its own is blurred over two. Only where it is shown,
    // and with it the mouse: pan and zoom stay as they are.
    void sharpen(bool on) { sharpen_ = on; }

    // screen = origin + pan + frame * zoom
    float to_screen_x(float frame_x) const { return start(origin_x_ + pan_x_) + frame_x * shown_zoom(); }
    float to_screen_y(float frame_y) const { return start(origin_y_ + pan_y_) + frame_y * shown_zoom(); }
    float to_frame_x(float screen_x) const { return sharp() ? (screen_x - start(origin_x_ + pan_x_)) / shown_zoom() : (screen_x - origin_x_ - pan_x_) / zoom_; }
    float to_frame_y(float screen_y) const { return sharp() ? (screen_y - start(origin_y_ + pan_y_)) / shown_zoom() : (screen_y - origin_y_ - pan_y_) / zoom_; }

    void pan_by(float dx, float dy) { pan_x_ += dx, pan_y_ += dy; }
    void zoom_at(float zoom, float screen_x, float screen_y);  // what is at that place of the screen stays there
    float step(int direction) const;                           // the next stop above (> 0) or below
    // The region of the frame at (x, y) in the middle of a panel, with a margin of screen pixels, and no larger than `max_zoom`.
    void fit(float x, float y, float width, float height, float view_width, float view_height, float margin, float max_zoom);

private:
    // The wheel comes back to 100 % only nearly.
    bool sharp() const { return sharpen_ && zoom_ > 0.5f && std::abs(zoom_ - std::round(zoom_)) < 1e-4f; }
    float shown_zoom() const { return sharp() ? std::round(zoom_) : zoom_; }
    float start(float screen) const { return sharp() ? std::floor(screen + 0.5f) : screen; }

    bool sharpen_ = false;
    float zoom_ = 1, pan_x_ = 0, pan_y_ = 0, origin_x_ = 0, origin_y_ = 0;
};

}  // namespace mason::editor::uidoc
