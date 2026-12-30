#include "view/ui_surface.hpp"

#include "view/gl_state.hpp"

#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef MASON_EDITOR_PAINT
#include "mason/paint.h"
#endif

namespace mason::editor {

namespace {

constexpr int kStep = 32;  // of sizes: dragging an edge does not make a new texture for every pixel
int rounded(int v) { return (v + kStep - 1) / kStep * kStep; }

}  // namespace

void UiSurface::set_path(Path path) {
    if (path == path_) return;
    release();
    path_ = path;
}

void UiSurface::paint(int width, int height, const std::function<void(mp_surface&)>& draw) {
    if (width < 1 || height < 1) return;
    if (!uidoc::paint_problem().empty()) throw std::runtime_error(uidoc::paint_problem());
    if (path_ == Path::gpu) {
        if (texture_ == 0 || rounded(width) != allocated_width_ || rounded(height) != allocated_height_) {
            const KeepGlState keep;
            allocate(rounded(width), rounded(height));
        }
        width_ = width;
        height_ = height;
        return paint_on_gpu(draw);
    }
    const KeepGlState keep;
    allocate(rounded(width), rounded(height));
    width_ = width;
    height_ = height;
    if (!raster_ || raster_->width() != width || raster_->height() != height) raster_ = std::make_unique<uidoc::RasterSurface>(width, height);
    draw(raster_->get());
    const auto pixels = raster_->pixels();
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, pixels.row_bytes / 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, pixels.bgra ? GL_BGRA : GL_RGBA, GL_UNSIGNED_BYTE, pixels.data);
}

// The texture, and for the graphics card the frame Skia paints into.
void UiSurface::allocate(int width, int height) {
    if (texture_ != 0 && width == allocated_width_ && height == allocated_height_) return;
    free_picture();
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    allocated_width_ = width;
    allocated_height_ = height;
    if (path_ != Path::gpu) return;

    glGenRenderbuffers(1, &stencil_);
    glBindRenderbuffer(GL_RENDERBUFFER, stencil_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &frame_);
    glBindFramebuffer(GL_FRAMEBUFFER, frame_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, stencil_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        free_picture();
        throw std::runtime_error("no framebuffer for a UI document");
    }
}

void UiSurface::release() {
    if (texture_ == 0 && !uses_context_) return;
    const KeepGlState keep;
    free_picture();
    leave_context();
}

void UiSurface::free_picture() {
    raster_.reset();
    free_skia_surface();
    glDeleteFramebuffers(1, &frame_);
    glDeleteRenderbuffers(1, &stencil_);
    glDeleteTextures(1, &texture_);
    frame_ = stencil_ = texture_ = 0;
    allocated_width_ = allocated_height_ = 0;
}

// --- Skia on the graphics card -------------------------------------------------------------------------------------

#ifdef MASON_EDITOR_PAINT

namespace {
// One for all surfaces, for as long as one uses it.
mp_gl_context* shared_context = nullptr;
int users = 0;

// Skia asks for EGL's functions, too. GLX has an address for every name, also for those it does not know: calling one crashes.
mp_gl_proc gl_function(const char* name) { return std::string_view(name).starts_with("egl") ? nullptr : glfwGetProcAddress(name); }
}  // namespace

int UiSurface::skia_contexts() { return shared_context != nullptr; }

void UiSurface::paint_on_gpu(const std::function<void(mp_surface&)>& draw) {
    if (!uses_context_) {
        if (shared_context == nullptr) shared_context = mp_gl_context_create(gl_function, 0);
        if (shared_context == nullptr) throw std::runtime_error(mp_last_error());
        ++users;
        uses_context_ = true;
    }
    if (gpu_ == nullptr) gpu_ = mp_gl_frame_create(shared_context);
    const mp_gl_target target{frame_, allocated_width_, allocated_height_, 1, MP_GL_RESTORE};
    mp_surface* const surface = gpu_ == nullptr ? nullptr : mp_gl_frame_begin(gpu_, &target);
    if (surface == nullptr) throw std::runtime_error(mp_last_error());
    struct End {
        mp_gl_frame* frame;
        ~End() { mp_gl_frame_end(frame); }
    } const end{gpu_};
    draw(*surface);
}

void UiSurface::free_skia_surface() { mp_gl_frame_destroy(std::exchange(gpu_, nullptr)); }

void UiSurface::leave_context() {
    if (std::exchange(uses_context_, false) && --users == 0) mp_gl_context_destroy(std::exchange(shared_context, nullptr));
}

#else

int UiSurface::skia_contexts() { return 0; }
void UiSurface::paint_on_gpu(const std::function<void(mp_surface&)>&) {}
void UiSurface::free_skia_surface() {}
void UiSurface::leave_context() {}

#endif

}  // namespace mason::editor
