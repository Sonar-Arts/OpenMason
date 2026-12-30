#include "app/agent/texture_pixels.hpp"

#include "view/gl_state.hpp"

#include <algorithm>

namespace mason::editor {

cenda::omformat::RgbaImage pixels_of_texture(unsigned texture, int width, int height, bool upside_down) {
    const KeepGlState keep;
    unsigned frame = 0;
    glGenFramebuffers(1, &frame);
    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    const auto row = static_cast<std::ptrdiff_t>(width) * 4;
    cenda::omformat::RgbaImage out{width, height, std::vector<unsigned char>(static_cast<std::size_t>(row * height))};
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, out.pixels.data());
    glDeleteFramebuffers(1, &frame);
    if (upside_down) {
        for (std::ptrdiff_t top = 0, low = height - 1; top < low; ++top, --low) {
            std::swap_ranges(out.pixels.begin() + top * row, out.pixels.begin() + (top + 1) * row, out.pixels.begin() + low * row);
        }
    }
    return out;
}

}  // namespace mason::editor
