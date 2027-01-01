// The picture of a UI document in a texture: painted by Skia on the graphics card, or on the CPU and uploaded. The same pixels as in the
// game either way, but for windows of their own (a panel dragged out) only the second: on Mesa under XWayland the first flickers there.
// Whatever GL state Skia changes is put back. Needs the GL context, also to go.
#pragma once

#include "uidoc/paint_objects.hpp"

#include <functional>

struct mp_gl_frame;

namespace mason::editor {

class UiSurface {
public:
    enum class Path { gpu, raster };
    explicit UiSurface(Path path = Path::gpu) : path_(path) {}
    ~UiSurface() { release(); }
    UiSurface(const UiSurface&) = delete;
    UiSurface& operator=(const UiSurface&) = delete;

    Path path() const { return path_; }
    void set_path(Path path);  // another one: the picture is gone until the next paint()

    // `draw` fills all of the surface; what it throws goes on. Throws std::runtime_error when there can be no surface.
    void paint(int width, int height, const std::function<void(mp_surface&)>& draw);
    // The last picture: from (0, 0), its top left, to (u1, v1). 0: there is none.
    unsigned texture() const { return texture_; }
    float u1() const { return allocated_width_ == 0 ? 0 : static_cast<float>(width_) / static_cast<float>(allocated_width_); }
    float v1() const { return allocated_height_ == 0 ? 0 : static_cast<float>(height_) / static_cast<float>(allocated_height_); }

    static int skia_contexts();  // 0 or 1: all share one, with its glyphs and pictures

private:
    void allocate(int width, int height);
    void paint_on_gpu(const std::function<void(mp_surface&)>& draw);
    void free_picture();
    void free_skia_surface();
    void leave_context();
    void release();

    Path path_;
    std::unique_ptr<uidoc::RasterSurface> raster_;
    mp_gl_frame* gpu_ = nullptr;  // on `frame_`
    bool uses_context_ = false;
    unsigned texture_ = 0, frame_ = 0, stencil_ = 0;
    int width_ = 0, height_ = 0, allocated_width_ = 0, allocated_height_ = 0;
};

}  // namespace mason::editor
