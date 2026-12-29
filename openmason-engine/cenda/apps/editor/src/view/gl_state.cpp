#include "view/gl_state.hpp"

#include <cstddef>
#include <utility>

namespace mason::editor {

namespace {
int number(GLenum what) {
    int v = 0;
    glGetIntegerv(what, &v);
    return v;
}
unsigned name(int v) { return static_cast<unsigned>(v); }
}  // namespace

KeepGlState::KeepGlState()
    : program_(number(GL_CURRENT_PROGRAM)), vertex_array_(number(GL_VERTEX_ARRAY_BINDING)), array_buffer_(number(GL_ARRAY_BUFFER_BINDING)), element_buffer_(number(GL_ELEMENT_ARRAY_BUFFER_BINDING)),
      draw_frame_(number(GL_DRAW_FRAMEBUFFER_BINDING)), read_frame_(number(GL_READ_FRAMEBUFFER_BINDING)), unit_(number(GL_ACTIVE_TEXTURE)), unpack_buffer_(number(GL_PIXEL_UNPACK_BUFFER_BINDING)),
      pack_buffer_(number(GL_PIXEL_PACK_BUFFER_BINDING)), front_face_(number(GL_FRONT_FACE)), depth_func_(number(GL_DEPTH_FUNC)), depth_mask_(number(GL_DEPTH_WRITEMASK)),
      front_{number(GL_STENCIL_FUNC), number(GL_STENCIL_REF), number(GL_STENCIL_VALUE_MASK), number(GL_STENCIL_WRITEMASK), number(GL_STENCIL_FAIL), number(GL_STENCIL_PASS_DEPTH_FAIL),
             number(GL_STENCIL_PASS_DEPTH_PASS)},
      back_{number(GL_STENCIL_BACK_FUNC), number(GL_STENCIL_BACK_REF), number(GL_STENCIL_BACK_VALUE_MASK), number(GL_STENCIL_BACK_WRITEMASK), number(GL_STENCIL_BACK_FAIL),
            number(GL_STENCIL_BACK_PASS_DEPTH_FAIL), number(GL_STENCIL_BACK_PASS_DEPTH_PASS)} {
    glGetIntegerv(GL_POLYGON_MODE, polygon_mode_);
    glGetIntegerv(GL_VIEWPORT, viewport_);
    glGetIntegerv(GL_SCISSOR_BOX, scissor_);
    glGetIntegerv(GL_COLOR_WRITEMASK, color_mask_);
    glGetFloatv(GL_BLEND_COLOR, blend_color_);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_color_);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &polygon_offset_[0]);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &polygon_offset_[1]);
    constexpr GLenum kFunc[] = {GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA, GL_BLEND_DST_ALPHA};
    for (std::size_t i = 0; i < 4; ++i) blend_func_[i] = number(kFunc[i]);
    blend_equation_[0] = number(GL_BLEND_EQUATION_RGB);
    blend_equation_[1] = number(GL_BLEND_EQUATION_ALPHA);
    for (std::size_t i = 0; i < kSwitches.size(); ++i) on_[i] = glIsEnabled(kSwitches[i]) != 0;
    for (std::size_t i = 0; i < kPixelStore.size(); ++i) pixel_store_[i] = number(kPixelStore[i]);
    for (std::size_t u = 0; u < textures_.size(); ++u) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
        textures_[u] = number(GL_TEXTURE_BINDING_2D);
        samplers_[u] = number(GL_SAMPLER_BINDING);
    }
    glActiveTexture(name(unit_));
}

KeepGlState::~KeepGlState() {
    glUseProgram(name(program_));
    glBindVertexArray(name(vertex_array_));
    glBindBuffer(GL_ARRAY_BUFFER, name(array_buffer_));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, name(element_buffer_));  // of that vertex array
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, name(draw_frame_));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, name(read_frame_));
    glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
    glScissor(scissor_[0], scissor_[1], scissor_[2], scissor_[3]);
    for (std::size_t i = 0; i < kSwitches.size(); ++i) (on_[i] ? glEnable : glDisable)(kSwitches[i]);
    glBlendFuncSeparate(name(blend_func_[0]), name(blend_func_[1]), name(blend_func_[2]), name(blend_func_[3]));
    glBlendEquationSeparate(name(blend_equation_[0]), name(blend_equation_[1]));
    glBlendColor(blend_color_[0], blend_color_[1], blend_color_[2], blend_color_[3]);
    glClearColor(clear_color_[0], clear_color_[1], clear_color_[2], clear_color_[3]);
    glColorMask(color_mask_[0] != 0, color_mask_[1] != 0, color_mask_[2] != 0, color_mask_[3] != 0);
    glDepthMask(depth_mask_ != 0);
    glDepthFunc(name(depth_func_));
    for (const auto& [face, s] : {std::pair(static_cast<GLenum>(GL_FRONT), front_), std::pair(static_cast<GLenum>(GL_BACK), back_)}) {
        glStencilFuncSeparate(face, name(s.func), s.ref, name(s.value_mask));
        glStencilMaskSeparate(face, name(s.write_mask));
        glStencilOpSeparate(face, name(s.fail), name(s.depth_fail), name(s.pass));
    }
    if (polygon_mode_[0] != 0) glPolygonMode(GL_FRONT_AND_BACK, name(polygon_mode_[0]));
    glPolygonOffset(polygon_offset_[0], polygon_offset_[1]);
    glFrontFace(name(front_face_));
    for (std::size_t u = 0; u < textures_.size(); ++u) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(u));
        glBindTexture(GL_TEXTURE_2D, name(textures_[u]));
        glBindSampler(static_cast<GLuint>(u), name(samplers_[u]));
    }
    glActiveTexture(name(unit_));
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, name(unpack_buffer_));
    glBindBuffer(GL_PIXEL_PACK_BUFFER, name(pack_buffer_));
    for (std::size_t i = 0; i < kPixelStore.size(); ++i) glPixelStorei(kPixelStore[i], pixel_store_[i]);
}

}  // namespace mason::editor
