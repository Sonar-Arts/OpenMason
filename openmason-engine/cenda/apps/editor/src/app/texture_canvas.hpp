// The canvas of the Texture Editor: the texture as large as it is zoomed, the grid, what is selected or moved, and the mouse on it.
#pragma once

#include "app/ui.hpp"
#include "paint/painter.hpp"

namespace mason::editor {

class TextureCanvas {
public:
    TextureCanvas() = default;
    ~TextureCanvas();
    TextureCanvas(const TextureCanvas&) = delete;
    TextureCanvas& operator=(const TextureCanvas&) = delete;

    // Into the rest of the current window. Something is open.
    void draw(paint::Painter& painter, bool grid, float grid_opacity);
    const std::optional<paint::Point>& hovered() const { return hovered_; }  // the pixel under the mouse
    paint::OnScreen on_screen() const { return on_; }  // of the last frame

private:
    void upload(const std::shared_ptr<const paint::Pixels>& picture);
    void draw_grid(int width, int height, float opacity) const;
    void draw_axes(const paint::Symmetry& symmetry, int width, int height) const;
    void draw_selection(const paint::Painter& painter) const;
    void draw_grips(const paint::Move& move, const paint::Box& box) const;
    void take_mouse(paint::Painter& painter);
    void catch_mouse(bool caught);
    ImVec2 at(float x, float y) const { return {on_.x + on_.pan_x + x * on_.zoom, on_.y + on_.pan_y + y * on_.zoom}; }

    unsigned texture_ = 0;
    int width_ = 0, height_ = 0;
    std::shared_ptr<const paint::Pixels> shown_;
    paint::OnScreen on_;
    std::optional<paint::Point> hovered_;
    bool panning_ = false;
    ImVec2 last_mouse_;
    // While something is turned the pointer is hidden and stays where it was.
    GLFWwindow* caught_ = nullptr;
    double caught_x_ = 0, caught_y_ = 0;
};

}  // namespace mason::editor
