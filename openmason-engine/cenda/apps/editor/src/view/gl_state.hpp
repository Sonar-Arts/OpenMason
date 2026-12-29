// Everything of the GL state that a foreign renderer changes, read now and put back at the end of the scope: Skia leaves bindings, samplers
// and pixel store parameters behind that nobody here expects. Reading it waits for the driver's thread, so only around such a renderer.
#pragma once

#include "view/gl.hpp"

#include <array>

namespace mason::editor {

class KeepGlState {
public:
    KeepGlState();
    ~KeepGlState();
    KeepGlState(const KeepGlState&) = delete;
    KeepGlState& operator=(const KeepGlState&) = delete;

private:
    static constexpr int kUnits = 16;
    static constexpr std::array<GLenum, 13> kSwitches{GL_SCISSOR_TEST, GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE, GL_FRAMEBUFFER_SRGB, GL_MULTISAMPLE, GL_PRIMITIVE_RESTART,
                                                      GL_POLYGON_OFFSET_FILL, GL_POLYGON_OFFSET_LINE, GL_DITHER, GL_COLOR_LOGIC_OP, GL_SAMPLE_ALPHA_TO_COVERAGE};
    static constexpr std::array<GLenum, 12> kPixelStore{GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_IMAGE_HEIGHT, GL_UNPACK_SKIP_IMAGES,
                                                        GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
    struct Stencil {
        int func, ref, value_mask, write_mask, fail, depth_fail, pass;
    };
    int program_, vertex_array_, array_buffer_, element_buffer_, draw_frame_, read_frame_, unit_, unpack_buffer_, pack_buffer_, front_face_, depth_func_, polygon_mode_[2]{};
    int viewport_[4]{}, scissor_[4]{}, blend_func_[4]{}, blend_equation_[2]{}, color_mask_[4]{}, depth_mask_;
    float blend_color_[4]{}, clear_color_[4]{}, polygon_offset_[2]{};
    Stencil front_, back_;
    std::array<bool, kSwitches.size()> on_{};
    std::array<int, kUnits> textures_{}, samplers_{};
    std::array<int, kPixelStore.size()> pixel_store_{};
};

}  // namespace mason::editor
