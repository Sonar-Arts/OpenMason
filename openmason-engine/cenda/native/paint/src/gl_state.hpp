// The GL state a foreign renderer changes, read and put back: Skia leaves bindings, samplers and pixel store parameters behind that nobody
// expects. Knows no Skia: the editor compiles it a second time, for what it draws itself. GL 3.3, on the thread the context is current on.
#pragma once

#include <array>
#include <cstdint>

namespace mason::gl {

using Proc = void (*)();
using GetProc = Proc (*)(const char* name);

// Looks up the functions used here; false when the driver lacks one. Again after a context was made anew.
bool load(GetProc get_proc);
bool loaded();

// Everything Skia may change. Reading it waits for the driver's thread, so only around such a renderer.
class State {
public:
    static constexpr int kUnits = 16;  // Skia may touch so many texture units

    State();  // as it is now
    void restore() const;

private:
    struct Stencil {
        int func, ref, value_mask, write_mask, fail, depth_fail, pass;
    };
    int program_, vertex_array_, array_buffer_, element_buffer_, draw_frame_, read_frame_, unit_, unpack_buffer_, pack_buffer_, front_face_, depth_func_, depth_mask_;
    int viewport_[4]{}, scissor_[4]{}, blend_func_[4]{}, blend_equation_[2]{}, color_mask_[4]{}, polygon_mode_[2]{};
    float blend_color_[4]{}, clear_color_[4]{}, polygon_offset_[2]{};
    Stencil front_, back_;
    std::array<bool, 13> on_{};
    std::array<int, 12> pixel_store_{};
    std::array<int, kUnits> textures_{}, samplers_{};
};

// What the game's renderers rely on after a UI was painted: `framebuffer` bound with a viewport over all of it, nothing else bound, blending
// with straight alpha, no tests. Skia (GL 3.3) samples through sampler objects and leaves them bound: a CLAMP_TO_EDGE one on the unit of the
// block textures overrides their GL_REPEAT, and every merged terrain quad smears. So all units Skia may use are cleared.
// `report` prints what was still bound on them.
void reset_to_baseline(uint32_t framebuffer, int width, int height, bool report);

}  // namespace mason::gl
