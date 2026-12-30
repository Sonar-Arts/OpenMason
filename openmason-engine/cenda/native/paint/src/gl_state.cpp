#include "gl_state.hpp"

#include <cstdio>
#include <iterator>
#include <utility>

#if defined(_WIN32) && !defined(_WIN64)
#  define MASON_GLAPI __stdcall
#else
#  define MASON_GLAPI
#endif

namespace mason::gl {

namespace {

using Enum = unsigned int;

struct Functions {
    void(MASON_GLAPI* GetIntegerv)(Enum, int*);
    void(MASON_GLAPI* GetFloatv)(Enum, float*);
    unsigned char(MASON_GLAPI* IsEnabled)(Enum);
    void(MASON_GLAPI* Enable)(Enum);
    void(MASON_GLAPI* Disable)(Enum);
    void(MASON_GLAPI* UseProgram)(unsigned);
    void(MASON_GLAPI* BindVertexArray)(unsigned);
    void(MASON_GLAPI* BindBuffer)(Enum, unsigned);
    void(MASON_GLAPI* BindFramebuffer)(Enum, unsigned);
    void(MASON_GLAPI* ActiveTexture)(Enum);
    void(MASON_GLAPI* BindTexture)(Enum, unsigned);
    void(MASON_GLAPI* BindSampler)(unsigned, unsigned);
    void(MASON_GLAPI* Viewport)(int, int, int, int);
    void(MASON_GLAPI* Scissor)(int, int, int, int);
    void(MASON_GLAPI* BlendFuncSeparate)(Enum, Enum, Enum, Enum);
    void(MASON_GLAPI* BlendEquationSeparate)(Enum, Enum);
    void(MASON_GLAPI* BlendColor)(float, float, float, float);
    void(MASON_GLAPI* ClearColor)(float, float, float, float);
    void(MASON_GLAPI* ColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);
    void(MASON_GLAPI* DepthMask)(unsigned char);
    void(MASON_GLAPI* DepthFunc)(Enum);
    void(MASON_GLAPI* StencilMask)(unsigned);
    void(MASON_GLAPI* StencilFuncSeparate)(Enum, Enum, int, unsigned);
    void(MASON_GLAPI* StencilMaskSeparate)(Enum, unsigned);
    void(MASON_GLAPI* StencilOpSeparate)(Enum, Enum, Enum, Enum);
    void(MASON_GLAPI* PolygonMode)(Enum, Enum);
    void(MASON_GLAPI* PolygonOffset)(float, float);
    void(MASON_GLAPI* FrontFace)(Enum);
    void(MASON_GLAPI* PixelStorei)(Enum, int);
};

Functions gl{};
bool is_loaded = false;

constexpr Enum kFront = 0x0404, kBack = 0x0405, kFrontAndBack = 0x0408, kFill = 0x1B02;
constexpr Enum kCurrentProgram = 0x8B8D, kVertexArrayBinding = 0x85B5, kArrayBufferBinding = 0x8894, kElementArrayBufferBinding = 0x8895, kDrawFramebufferBinding = 0x8CA6,
               kReadFramebufferBinding = 0x8CAA, kActiveTexture = 0x84E0, kPixelUnpackBufferBinding = 0x88EF, kPixelPackBufferBinding = 0x88ED, kFrontFace = 0x0B46, kDepthFunc = 0x0B74,
               kDepthWritemask = 0x0B72, kPolygonMode = 0x0B40, kViewport = 0x0BA2, kScissorBox = 0x0C10, kColorWritemask = 0x0C23, kBlendColor = 0x8005, kColorClearValue = 0x0C22,
               kPolygonOffsetFactor = 0x8038, kPolygonOffsetUnits = 0x2A00, kTextureBinding2d = 0x8069, kSamplerBinding = 0x8919;
constexpr Enum kArrayBuffer = 0x8892, kElementArrayBuffer = 0x8893, kPixelPackBuffer = 0x88EB, kPixelUnpackBuffer = 0x88EC, kDrawFramebuffer = 0x8CA9, kReadFramebuffer = 0x8CA8,
               kFramebuffer = 0x8D40, kTexture0 = 0x84C0, kTexture2d = 0x0DE1;
constexpr Enum kBlendFuncs[] = {0x80C9, 0x80C8, 0x80CB, 0x80CA};  // source RGB, destination RGB, source alpha, destination alpha
constexpr Enum kBlendEquations[] = {0x8009, 0x883D};              // RGB, alpha
// Function, reference, value mask, write mask, fail, depth fail, pass.
constexpr Enum kStencilFront[] = {0x0B92, 0x0B97, 0x0B93, 0x0B98, 0x0B94, 0x0B95, 0x0B96}, kStencilBack[] = {0x8800, 0x8CA3, 0x8CA4, 0x8CA5, 0x8801, 0x8802, 0x8803};

constexpr Enum kScissorTest = 0x0C11, kBlend = 0x0BE2, kDepthTest = 0x0B71, kStencilTest = 0x0B90, kCullFace = 0x0B44, kFramebufferSrgb = 0x8DB9, kPolygonOffsetFill = 0x8037, kColorLogicOp = 0x0BF2;
constexpr std::array<Enum, 13> kSwitches{kScissorTest, kBlend, kDepthTest, kStencilTest, kCullFace, kFramebufferSrgb, 0x809D /* multisample */, 0x8F9D /* primitive restart */, kPolygonOffsetFill,
                                         0x2A02 /* polygon offset line */, 0x0BD0 /* dither */, kColorLogicOp, 0x809E /* sample alpha to coverage */};
constexpr Enum kUnpackAlignment = 0x0CF5, kUnpackRowLength = 0x0CF2, kUnpackSkipRows = 0x0CF3, kUnpackSkipPixels = 0x0CF4, kPackAlignment = 0x0D05, kPackRowLength = 0x0D02;
constexpr std::array<Enum, 12> kPixelStore{kUnpackAlignment, kUnpackRowLength, kUnpackSkipRows, kUnpackSkipPixels, 0x806E /* unpack image height */, 0x806D /* unpack skip images */,
                                           kPackAlignment, kPackRowLength, 0x0D03 /* pack skip rows */, 0x0D04 /* pack skip pixels */, 0x806C /* pack image height */, 0x806B /* pack skip images */};

int number(Enum what) {
    int v = 0;
    gl.GetIntegerv(what, &v);
    return v;
}
unsigned name(int v) { return static_cast<unsigned>(v); }
unsigned char flag(int v) { return v != 0 ? 1 : 0; }

}  // namespace

bool load(GetProc get_proc) {
    bool all = true;
    const auto find = [&]<typename F>(F& function, const char* called) {
        function = reinterpret_cast<F>(get_proc(called));
        all = all && function != nullptr;
    };
#define MASON_FIND(function) find(gl.function, "gl" #function)
    MASON_FIND(GetIntegerv);
    MASON_FIND(GetFloatv);
    MASON_FIND(IsEnabled);
    MASON_FIND(Enable);
    MASON_FIND(Disable);
    MASON_FIND(UseProgram);
    MASON_FIND(BindVertexArray);
    MASON_FIND(BindBuffer);
    MASON_FIND(BindFramebuffer);
    MASON_FIND(ActiveTexture);
    MASON_FIND(BindTexture);
    MASON_FIND(BindSampler);
    MASON_FIND(Viewport);
    MASON_FIND(Scissor);
    MASON_FIND(BlendFuncSeparate);
    MASON_FIND(BlendEquationSeparate);
    MASON_FIND(BlendColor);
    MASON_FIND(ClearColor);
    MASON_FIND(ColorMask);
    MASON_FIND(DepthMask);
    MASON_FIND(DepthFunc);
    MASON_FIND(StencilMask);
    MASON_FIND(StencilFuncSeparate);
    MASON_FIND(StencilMaskSeparate);
    MASON_FIND(StencilOpSeparate);
    MASON_FIND(PolygonMode);
    MASON_FIND(PolygonOffset);
    MASON_FIND(FrontFace);
    MASON_FIND(PixelStorei);
#undef MASON_FIND
    return is_loaded = all;
}

bool loaded() { return is_loaded; }

State::State()
    : program_(number(kCurrentProgram)), vertex_array_(number(kVertexArrayBinding)), array_buffer_(number(kArrayBufferBinding)), element_buffer_(number(kElementArrayBufferBinding)),
      draw_frame_(number(kDrawFramebufferBinding)), read_frame_(number(kReadFramebufferBinding)), unit_(number(kActiveTexture)), unpack_buffer_(number(kPixelUnpackBufferBinding)),
      pack_buffer_(number(kPixelPackBufferBinding)), front_face_(number(kFrontFace)), depth_func_(number(kDepthFunc)), depth_mask_(number(kDepthWritemask)) {
    gl.GetIntegerv(kViewport, viewport_);
    gl.GetIntegerv(kScissorBox, scissor_);
    gl.GetIntegerv(kColorWritemask, color_mask_);
    gl.GetIntegerv(kPolygonMode, polygon_mode_);  // front, back; a core context reports both alike
    gl.GetFloatv(kBlendColor, blend_color_);
    gl.GetFloatv(kColorClearValue, clear_color_);
    gl.GetFloatv(kPolygonOffsetFactor, &polygon_offset_[0]);
    gl.GetFloatv(kPolygonOffsetUnits, &polygon_offset_[1]);
    for (std::size_t i = 0; i < std::size(kBlendFuncs); ++i) blend_func_[i] = number(kBlendFuncs[i]);
    for (std::size_t i = 0; i < std::size(kBlendEquations); ++i) blend_equation_[i] = number(kBlendEquations[i]);
    const auto stencil = [](const Enum(&of)[7]) { return Stencil{number(of[0]), number(of[1]), number(of[2]), number(of[3]), number(of[4]), number(of[5]), number(of[6])}; };
    front_ = stencil(kStencilFront);
    back_ = stencil(kStencilBack);
    for (std::size_t i = 0; i < kSwitches.size(); ++i) on_[i] = gl.IsEnabled(kSwitches[i]) != 0;
    for (std::size_t i = 0; i < kPixelStore.size(); ++i) pixel_store_[i] = number(kPixelStore[i]);
    for (std::size_t u = 0; u < textures_.size(); ++u) {
        gl.ActiveTexture(kTexture0 + static_cast<Enum>(u));
        textures_[u] = number(kTextureBinding2d);
        samplers_[u] = number(kSamplerBinding);
    }
    gl.ActiveTexture(name(unit_));
}

void State::restore() const {
    gl.UseProgram(name(program_));
    gl.BindVertexArray(name(vertex_array_));
    gl.BindBuffer(kArrayBuffer, name(array_buffer_));
    // Part of the caller's vertex array: Skia may have bound one while that was still current, before it switched to its own.
    gl.BindBuffer(kElementArrayBuffer, name(element_buffer_));
    gl.BindFramebuffer(kDrawFramebuffer, name(draw_frame_));
    gl.BindFramebuffer(kReadFramebuffer, name(read_frame_));
    gl.Viewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
    gl.Scissor(scissor_[0], scissor_[1], scissor_[2], scissor_[3]);
    for (std::size_t i = 0; i < kSwitches.size(); ++i) (on_[i] ? gl.Enable : gl.Disable)(kSwitches[i]);
    gl.BlendFuncSeparate(name(blend_func_[0]), name(blend_func_[1]), name(blend_func_[2]), name(blend_func_[3]));
    gl.BlendEquationSeparate(name(blend_equation_[0]), name(blend_equation_[1]));
    gl.BlendColor(blend_color_[0], blend_color_[1], blend_color_[2], blend_color_[3]);
    gl.ClearColor(clear_color_[0], clear_color_[1], clear_color_[2], clear_color_[3]);
    gl.ColorMask(flag(color_mask_[0]), flag(color_mask_[1]), flag(color_mask_[2]), flag(color_mask_[3]));
    gl.DepthMask(flag(depth_mask_));
    gl.DepthFunc(name(depth_func_));
    for (const auto& [face, s] : {std::pair(kFront, front_), std::pair(kBack, back_)}) {
        gl.StencilFuncSeparate(face, name(s.func), s.ref, name(s.value_mask));
        gl.StencilMaskSeparate(face, name(s.write_mask));
        gl.StencilOpSeparate(face, name(s.fail), name(s.depth_fail), name(s.pass));
    }
    // 0: the context did not say. Two modes there are only in a compatibility context, which knows the faces apart.
    if (polygon_mode_[0] != 0 && (polygon_mode_[0] == polygon_mode_[1] || polygon_mode_[1] == 0)) {
        gl.PolygonMode(kFrontAndBack, name(polygon_mode_[0]));
    } else if (polygon_mode_[0] != 0) {
        gl.PolygonMode(kFront, name(polygon_mode_[0]));
        gl.PolygonMode(kBack, name(polygon_mode_[1]));
    }
    gl.PolygonOffset(polygon_offset_[0], polygon_offset_[1]);
    gl.FrontFace(name(front_face_));
    for (std::size_t u = 0; u < textures_.size(); ++u) {
        gl.ActiveTexture(kTexture0 + static_cast<Enum>(u));
        gl.BindTexture(kTexture2d, name(textures_[u]));
        gl.BindSampler(static_cast<unsigned>(u), name(samplers_[u]));
    }
    gl.ActiveTexture(name(unit_));
    gl.BindBuffer(kPixelUnpackBuffer, name(unpack_buffer_));
    gl.BindBuffer(kPixelPackBuffer, name(pack_buffer_));
    for (std::size_t i = 0; i < kPixelStore.size(); ++i) gl.PixelStorei(kPixelStore[i], pixel_store_[i]);
}

void reset_to_baseline(uint32_t framebuffer, int width, int height, bool report) {
    gl.UseProgram(0);
    gl.BindVertexArray(0);
    gl.BindBuffer(kArrayBuffer, 0);
    gl.BindBuffer(kElementArrayBuffer, 0);
    gl.BindFramebuffer(kFramebuffer, framebuffer);
    for (int unit = State::kUnits - 1; unit >= 0; --unit) {
        gl.ActiveTexture(kTexture0 + static_cast<Enum>(unit));
        if (report) {
            const int sampler = number(kSamplerBinding), texture = number(kTextureBinding2d);
            if (sampler != 0 || texture != 0) std::printf("[skia] unit %d after paint: sampler=%d tex2d=%d\n", unit, sampler, texture);
        }
        gl.BindSampler(static_cast<unsigned>(unit), 0);
        gl.BindTexture(kTexture2d, 0);
    }
    for (const Enum off : {kScissorTest, kStencilTest, kDepthTest, kCullFace}) gl.Disable(off);
    gl.DepthMask(1);
    gl.ColorMask(1, 1, 1, 1);
    gl.StencilMask(0xFF);
    for (const Enum off : {kPolygonOffsetFill, kFramebufferSrgb, kColorLogicOp}) gl.Disable(off);
    gl.PolygonMode(kFrontAndBack, kFill);
    gl.Enable(kBlend);
    constexpr Enum kFuncAdd = 0x8006, kSrcAlpha = 0x0302, kOneMinusSrcAlpha = 0x0303;
    gl.BlendEquationSeparate(kFuncAdd, kFuncAdd);
    gl.BlendFuncSeparate(kSrcAlpha, kOneMinusSrcAlpha, kSrcAlpha, kOneMinusSrcAlpha);
    gl.BlendColor(0, 0, 0, 0);
    gl.BindBuffer(kPixelUnpackBuffer, 0);
    gl.BindBuffer(kPixelPackBuffer, 0);
    for (const Enum alignment : {kUnpackAlignment, kPackAlignment}) gl.PixelStorei(alignment, 4);
    for (const Enum none : {kUnpackRowLength, kUnpackSkipRows, kUnpackSkipPixels, kPackRowLength}) gl.PixelStorei(none, 0);
    if (width > 0 && height > 0) gl.Viewport(0, 0, width, height);
}

}  // namespace mason::gl
