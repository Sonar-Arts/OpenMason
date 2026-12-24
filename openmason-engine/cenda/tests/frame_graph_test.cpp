// The Mason frame graph (mfg_*, OpenMason #132): declaring and ordering passes without GL, then a
// frame over a fake GL that keeps the state and the blits a real one would: the baseline between
// passes, when a scene copy is taken and when it is shared, the guard's report. Plain CHECKs.

#include "cenda/render.h"
#include "mason/frame.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#if defined(_WIN32) && !defined(_WIN64)
#define FAKE_GLAPI __stdcall
#else
#define FAKE_GLAPI
#endif

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

bool error_mentions(const char* text) { return std::strstr(mfg_last_error(), text) != nullptr; }

// ---- the fake GL --------------------------------------------------------------------------------

using Enum = unsigned int;

constexpr Enum kDepthTest = 0x0B71, kDepthFunc = 0x0B74, kDepthMask = 0x0B72, kBlend = 0x0BE2, kCull = 0x0B44,
               kScissor = 0x0C11, kOffsetFill = 0x8037, kViewport = 0x0BA2, kColorMask = 0x0C23,
               kProgram = 0x8B8D, kVertexArray = 0x85B5, kActiveTexture = 0x84E0, kTexture0 = 0x84C0,
               kTextureBinding = 0x8069, kDrawFbo = 0x8CA6, kReadFbo = 0x8CA8 + 2, kSampler = 0x8919,
               kSrcRgb = 0x80C9, kDstRgb = 0x80C8, kSrcAlpha = 0x80CB, kDstAlpha = 0x80CA, kEqRgb = 0x8009,
               kEqAlpha = 0x883D, kLess = 0x0201, kLequal = 0x0203, kFramebuffer = 0x8D40,
               kReadTarget = 0x8CA8, kDrawTarget = 0x8CA9, kDepthBit = 0x100, kColorBit = 0x4000;

struct Blit {
    unsigned read;
    unsigned mask;
    int rect[4];
};

struct Fake {
    std::map<Enum, bool> enabled;
    std::map<Enum, int> value;
    int viewport[4] = {0, 0, 0, 0};
    unsigned char depth_mask = 1;
    unsigned char color_mask[4] = {1, 1, 1, 1};
    std::map<int, unsigned> texture;  // by unit
    std::map<int, unsigned> sampler;  // by unit
    unsigned next_name = 100;
    int deleted_textures = 0;
    std::vector<Blit> blits;
    int active() const {
        auto at = value.find(kActiveTexture);
        return at == value.end() ? 0 : at->second - static_cast<int>(kTexture0);
    }
} fake;

void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    if (name == kViewport) {
        std::memcpy(out, fake.viewport, sizeof(fake.viewport));
    } else if (name == kTextureBinding) {
        *out = static_cast<int>(fake.texture[fake.active()]);
    } else if (name == kSampler) {
        *out = static_cast<int>(fake.sampler[fake.active()]);
    } else if (name == kActiveTexture) {
        *out = fake.active() + static_cast<int>(kTexture0);
    } else {
        *out = fake.value[name];
    }
}
unsigned char FAKE_GLAPI fk_is_enabled(Enum cap) { return fake.enabled[cap] ? 1 : 0; }
void FAKE_GLAPI fk_enable(Enum cap) { fake.enabled[cap] = true; }
void FAKE_GLAPI fk_disable(Enum cap) { fake.enabled[cap] = false; }
void FAKE_GLAPI fk_depth_mask(unsigned char flag) { fake.depth_mask = flag; }
void FAKE_GLAPI fk_depth_func(Enum func) { fake.value[kDepthFunc] = static_cast<int>(func); }
void FAKE_GLAPI fk_viewport(int x, int y, int w, int h) {
    fake.viewport[0] = x;
    fake.viewport[1] = y;
    fake.viewport[2] = w;
    fake.viewport[3] = h;
}
void FAKE_GLAPI fk_get_booleanv(Enum name, unsigned char* out) {
    if (name == kDepthMask) *out = fake.depth_mask;
    if (name == kColorMask) std::memcpy(out, fake.color_mask, 4);
}
void FAKE_GLAPI fk_color_mask(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    fake.color_mask[0] = r;
    fake.color_mask[1] = g;
    fake.color_mask[2] = b;
    fake.color_mask[3] = a;
}
void FAKE_GLAPI fk_blend_func(Enum sc, Enum dc, Enum sa, Enum da) {
    fake.value[kSrcRgb] = static_cast<int>(sc);
    fake.value[kDstRgb] = static_cast<int>(dc);
    fake.value[kSrcAlpha] = static_cast<int>(sa);
    fake.value[kDstAlpha] = static_cast<int>(da);
}
void FAKE_GLAPI fk_blend_equation(Enum rgb, Enum alpha) {
    fake.value[kEqRgb] = static_cast<int>(rgb);
    fake.value[kEqAlpha] = static_cast<int>(alpha);
}
void FAKE_GLAPI fk_use_program(unsigned program) { fake.value[kProgram] = static_cast<int>(program); }
void FAKE_GLAPI fk_bind_vertex_array(unsigned vao) { fake.value[kVertexArray] = static_cast<int>(vao); }
void FAKE_GLAPI fk_active_texture(Enum unit) { fake.value[kActiveTexture] = static_cast<int>(unit); }
void FAKE_GLAPI fk_bind_texture(Enum, unsigned texture) { fake.texture[fake.active()] = texture; }
void FAKE_GLAPI fk_bind_framebuffer(Enum target, unsigned fbo) {
    if (target == kFramebuffer || target == kDrawTarget) fake.value[kDrawFbo] = static_cast<int>(fbo);
    if (target == kFramebuffer || target == kReadTarget) fake.value[kReadFbo] = static_cast<int>(fbo);
}
void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next_name++;
}
void FAKE_GLAPI fk_delete_textures(int n, const unsigned*) { fake.deleted_textures += n; }
void FAKE_GLAPI fk_delete_framebuffers(int, const unsigned*) {}
void FAKE_GLAPI fk_attachment(Enum, Enum attachment, Enum name, int* out) {
    // A scene target with 24-bit depth and no stencil.
    bool depth = attachment == 0x8D00 || attachment == 0x1801;
    if (name == 0x8CD0) *out = depth ? 0x1702 : 0;
    if (name == 0x8216) *out = 24;
    if (name == 0x8217) *out = 0;
}
void FAKE_GLAPI fk_blit(int x0, int y0, int x1, int y1, int, int, int, int, unsigned mask, Enum) {
    fake.blits.push_back(Blit{static_cast<unsigned>(fake.value[kReadFbo]), mask, {x0, y0, x1, y1}});
}
Enum FAKE_GLAPI fk_get_error() { return 0; }
void FAKE_GLAPI fk_tex_image(Enum, int, int, int, int, int, Enum, Enum, const void*) {}
void FAKE_GLAPI fk_tex_parameteri(Enum, Enum, int) {}
void FAKE_GLAPI fk_framebuffer_texture(Enum, Enum, Enum, unsigned, int) {}
void FAKE_GLAPI fk_draw_buffer(Enum) {}
void FAKE_GLAPI fk_unused() {}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> table = {
        {"glGetIntegerv", reinterpret_cast<cx_gl_proc>(&fk_get_integerv)},
        {"glIsEnabled", reinterpret_cast<cx_gl_proc>(&fk_is_enabled)},
        {"glEnable", reinterpret_cast<cx_gl_proc>(&fk_enable)},
        {"glDisable", reinterpret_cast<cx_gl_proc>(&fk_disable)},
        {"glDepthMask", reinterpret_cast<cx_gl_proc>(&fk_depth_mask)},
        {"glDepthFunc", reinterpret_cast<cx_gl_proc>(&fk_depth_func)},
        {"glViewport", reinterpret_cast<cx_gl_proc>(&fk_viewport)},
        {"glGetBooleanv", reinterpret_cast<cx_gl_proc>(&fk_get_booleanv)},
        {"glColorMask", reinterpret_cast<cx_gl_proc>(&fk_color_mask)},
        {"glBlendFuncSeparate", reinterpret_cast<cx_gl_proc>(&fk_blend_func)},
        {"glBlendEquationSeparate", reinterpret_cast<cx_gl_proc>(&fk_blend_equation)},
        {"glUseProgram", reinterpret_cast<cx_gl_proc>(&fk_use_program)},
        {"glBindVertexArray", reinterpret_cast<cx_gl_proc>(&fk_bind_vertex_array)},
        {"glActiveTexture", reinterpret_cast<cx_gl_proc>(&fk_active_texture)},
        {"glBindTexture", reinterpret_cast<cx_gl_proc>(&fk_bind_texture)},
        {"glBindFramebuffer", reinterpret_cast<cx_gl_proc>(&fk_bind_framebuffer)},
        {"glGenTextures", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glGenFramebuffers", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glDeleteTextures", reinterpret_cast<cx_gl_proc>(&fk_delete_textures)},
        {"glDeleteFramebuffers", reinterpret_cast<cx_gl_proc>(&fk_delete_framebuffers)},
        {"glGetFramebufferAttachmentParameteriv", reinterpret_cast<cx_gl_proc>(&fk_attachment)},
        {"glBlitFramebuffer", reinterpret_cast<cx_gl_proc>(&fk_blit)},
        {"glGetError", reinterpret_cast<cx_gl_proc>(&fk_get_error)},
        {"glTexImage2D", reinterpret_cast<cx_gl_proc>(&fk_tex_image)},
        {"glTexParameteri", reinterpret_cast<cx_gl_proc>(&fk_tex_parameteri)},
        {"glFramebufferTexture2D", reinterpret_cast<cx_gl_proc>(&fk_framebuffer_texture)},
        {"glDrawBuffer", reinterpret_cast<cx_gl_proc>(&fk_draw_buffer)},
    };
    auto at = table.find(name);
    return at != table.end() ? at->second : &fk_unused;  // present, never called by the graph
}

constexpr unsigned kScene = 7;
constexpr mfg_target kTarget = {kScene, {4, 8, 640, 360}};

void check_baseline() {
    CHECK(fake.value[kDrawFbo] == static_cast<int>(kScene) && fake.value[kReadFbo] == static_cast<int>(kScene));
    CHECK(std::memcmp(fake.viewport, kTarget.viewport, sizeof(fake.viewport)) == 0);
    CHECK(fake.enabled[kDepthTest] && !fake.enabled[kBlend] && !fake.enabled[kCull] && !fake.enabled[kScissor]
          && !fake.enabled[kOffsetFill]);
    CHECK(fake.value[kDepthFunc] == static_cast<int>(kLess) && fake.depth_mask == 1);
    CHECK(fake.color_mask[0] == 1 && fake.color_mask[3] == 1);
    CHECK(fake.value[kSrcRgb] == 0x0302 && fake.value[kDstRgb] == 0x0303 && fake.value[kEqRgb] == 0x8006);
    CHECK(fake.value[kProgram] == 0 && fake.value[kVertexArray] == 0 && fake.active() == 0);
}

// Everything a careless pass can leave behind.
void make_a_mess() {
    fk_bind_framebuffer(kFramebuffer, 55);
    fk_viewport(0, 0, 16, 16);
    fk_enable(kBlend);
    fk_enable(kCull);
    fk_enable(kScissor);
    fk_enable(kOffsetFill);
    fk_disable(kDepthTest);
    fk_depth_mask(0);
    fk_depth_func(kLequal);
    fk_color_mask(0, 0, 0, 0);
    fk_blend_func(1, 1, 1, 1);
    fk_blend_equation(0x800B, 0x800B);
    fk_use_program(9);
    fk_bind_vertex_array(9);
    fk_active_texture(kTexture0 + 5);
}

std::string names_in_order(const mfg_graph* g, const std::vector<std::string>& names) {
    std::vector<int32_t> ids(16, -1);
    int32_t n = mfg_order(g, ids.data(), 16);
    std::string text;
    for (int32_t i = 0; i < n; i++) {
        for (const std::string& name : names) {
            if (mfg_find(g, name.c_str()) == ids[static_cast<size_t>(i)]) text += name + " ";
        }
    }
    return text;
}

// ---- tests --------------------------------------------------------------------------------------

void test_declaring() {
    CHECK(mfg_abi_version() == MFG_ABI_VERSION);
    mfg_graph* g = mfg_create();
    CHECK(mfg_add(g, "opaque", 0, MFG_SCENE_DEPTH | MFG_SCENE_COLOR) == 0);
    CHECK(mfg_add(g, "water", MFG_SCENE_DEPTH, MFG_SCENE_COLOR) == 1);
    CHECK(mfg_insert(g, MFG_BEFORE, "opaque", "shadow", 0, 0) == 2);
    CHECK(mfg_insert(g, MFG_AFTER, "opaque", "decals", MFG_SCENE_DEPTH, MFG_SCENE_COLOR) == 3);
    CHECK(mfg_insert(g, MFG_AFTER, "water", "post", MFG_SCENE_COLOR, MFG_SCENE_COLOR) == 4);
    const std::vector<std::string> names = {"opaque", "water", "shadow", "decals", "post"};
    CHECK(names_in_order(g, names) == "shadow opaque decals water post ");

    CHECK(mfg_add(g, "water", 0, 0) == MFG_ERR_ARG && error_mentions("already declared"));
    CHECK(mfg_add(g, "", 0, 0) == MFG_ERR_ARG);
    CHECK(mfg_add(g, std::string(64, 'x').c_str(), 0, 0) == MFG_ERR_ARG);
    CHECK(mfg_add(g, "x", 4, 0) == MFG_ERR_ARG && error_mentions("unknown resource"));
    CHECK(mfg_insert(g, MFG_AFTER, "nowhere", "x", 0, 0) == MFG_ERR_ARG && error_mentions("nowhere"));
    CHECK(mfg_insert(g, 7, "water", "x", 0, 0) == MFG_ERR_ARG);
    CHECK(mfg_find(g, "x") == MFG_ERR_ARG);
    CHECK(names_in_order(g, names) == "shadow opaque decals water post ");  // failures change nothing

    CHECK(mfg_remove(g, "decals") == MFG_OK);
    CHECK(mfg_remove(g, "decals") == MFG_ERR_ARG);
    CHECK(mfg_add(g, "decals", 0, 0) == 5);  // an id is never handed out twice
    CHECK(mfg_order(g, nullptr, 0) == 5);
    CHECK(mfg_frame_begin(g, &kTarget) == MFG_ERR_GL && error_mentions("cx_gl_load"));
    mfg_destroy(g);
    mfg_destroy(nullptr);
}

void test_order_of_calls() {
    mfg_graph* g = mfg_create();
    int32_t a = mfg_add(g, "a", 0, 0), b = mfg_add(g, "b", 0, 0);
    uint32_t out[2];
    CHECK(mfg_pass_begin(g, a) == MFG_ERR_STATE);
    CHECK(mfg_frame_end(g) == MFG_ERR_STATE);
    const mfg_target empty = {1, {0, 0, 0, 10}};
    CHECK(mfg_frame_begin(g, &empty) == MFG_ERR_ARG);
    CHECK(mfg_frame_begin(g, &kTarget) == MFG_OK);
    CHECK(mfg_frame_begin(g, &kTarget) == MFG_ERR_STATE);
    CHECK(mfg_add(g, "c", 0, 0) == MFG_ERR_STATE && mfg_remove(g, "a") == MFG_ERR_STATE);
    CHECK(mfg_scene(g, 0, out) == MFG_ERR_STATE);
    CHECK(mfg_pass_end(g, 0) == MFG_ERR_STATE);
    CHECK(mfg_pass_begin(g, 99) == MFG_ERR_ARG);
    CHECK(mfg_pass_begin(g, b) == MFG_OK);
    CHECK(mfg_pass_begin(g, b) == MFG_ERR_STATE && error_mentions("still open"));
    CHECK(mfg_frame_end(g) == MFG_ERR_STATE);
    CHECK(mfg_guard(g, 1) == MFG_ERR_STATE);
    CHECK(mfg_scene(g, MFG_SCENE_DEPTH, out) == MFG_ERR_ARG && error_mentions("did not declare"));
    CHECK(mfg_pass_end(g, MFG_SCENE_COLOR) == MFG_ERR_ARG && error_mentions("did not declare"));
    CHECK(mfg_pass_end(g, 0) == MFG_OK);
    CHECK(mfg_pass_begin(g, a) == MFG_ERR_STATE && error_mentions("comes before"));
    CHECK(mfg_pass_begin(g, b) == MFG_ERR_STATE);
    CHECK(mfg_frame_end(g) == MFG_OK);
    CHECK(mfg_frame_begin(g, &kTarget) == MFG_OK && mfg_pass_begin(g, a) == MFG_OK);  // a new frame starts over
    mfg_destroy(g);
}

void test_baseline_and_guard() {
    mfg_graph* g = mfg_create();
    int32_t a = mfg_add(g, "a", 0, MFG_SCENE_COLOR), b = mfg_add(g, "b", 0, 0), c = mfg_add(g, "c", 0, 0);
    make_a_mess();
    CHECK(mfg_guard(g, 1) == MFG_OK);
    fake.sampler[2] = 31;  // there before the frame: not the pass's doing
    CHECK(mfg_frame_begin(g, &kTarget) == MFG_OK);
    CHECK(mfg_pass_begin(g, a) == MFG_OK);
    check_baseline();
    fk_use_program(3);  // free to leave
    fk_active_texture(kTexture0 + 3);
    CHECK(mfg_pass_end(g, MFG_SCENE_COLOR) == MFG_OK);
    CHECK(std::string(mfg_leaks(g)).empty());

    CHECK(mfg_pass_begin(g, b) == MFG_OK);
    make_a_mess();
    fake.sampler[1] = 12;
    CHECK(mfg_pass_end(g, 0) == MFG_OK);
    const std::string leaks = mfg_leaks(g);
    for (const char* item : {"draw framebuffer", "read framebuffer", "viewport", "scissor test on", "depth test off",
                             "depth func", "depth writes off", "polygon offset on", "blending on", "blend func",
                             "blend equation", "colour mask", "face culling on", "sampler 12 on unit 1"}) {
        if (leaks.find(item) == std::string::npos) std::fprintf(stderr, "missing leak: %s\n", item);
        CHECK(leaks.find(item) != std::string::npos);
    }
    CHECK(leaks.find("unit 2") == std::string::npos);

    CHECK(mfg_pass_begin(g, c) == MFG_OK);
    check_baseline();
    CHECK(mfg_pass_end(g, 0) == MFG_OK);
    CHECK(std::string(mfg_leaks(g)).empty());  // the sampler was already there when c began
    make_a_mess();
    CHECK(mfg_frame_end(g) == MFG_OK);
    check_baseline();
    fake.sampler.clear();
    mfg_destroy(g);
}

void test_scene_copies() {
    constexpr int32_t kDepth = MFG_SCENE_DEPTH, kColor = MFG_SCENE_COLOR, kBoth = MFG_SCENE_DEPTH | MFG_SCENE_COLOR;
    mfg_graph* g = mfg_create();
    int32_t opaque = mfg_add(g, "opaque", 0, kBoth), clouds = mfg_add(g, "clouds", kDepth, kColor),
            glass = mfg_add(g, "glass", 0, kBoth), smoke = mfg_add(g, "smoke", kDepth, kColor),
            water = mfg_add(g, "water", kBoth, kBoth), murk = mfg_add(g, "murk", kBoth, kColor);
    CHECK(mfg_gpu_bytes(g) == 0);
    fake.blits.clear();
    uint32_t out[2] = {1, 1}, again[2];
    int32_t copies[2];

    CHECK(mfg_frame_begin(g, &kTarget) == MFG_OK);
    CHECK(mfg_pass_begin(g, opaque) == MFG_OK && mfg_pass_end(g, kBoth) == MFG_OK);
    CHECK(fake.blits.empty());  // nobody asked

    CHECK(mfg_pass_begin(g, clouds) == MFG_OK);
    make_a_mess();  // the pass may be on its own target by the time it asks
    fake.texture[0] = 77;
    CHECK(mfg_scene(g, kDepth, out) == MFG_OK);
    CHECK(out[0] != 0 && out[1] == 0);
    CHECK(fake.blits.size() == 1 && fake.blits[0].mask == kDepthBit && fake.blits[0].read == kScene);
    CHECK(fake.blits[0].rect[0] == 4 && fake.blits[0].rect[1] == 8 && fake.blits[0].rect[2] == 644
          && fake.blits[0].rect[3] == 368);
    // Nothing the pass set has moved.
    CHECK(fake.value[kDrawFbo] == 55 && fake.value[kReadFbo] == 55 && fake.active() == 5 && fake.texture[0] == 77);
    CHECK(mfg_scene(g, kDepth, again) == MFG_OK && again[0] == out[0] && fake.blits.size() == 1);
    CHECK(mfg_pass_end(g, kColor) == MFG_OK);

    // Glass found nothing to draw: smoke shares the clouds' depth copy, and water needs colour alone.
    CHECK(mfg_pass_begin(g, glass) == MFG_OK && mfg_pass_end(g, 0) == MFG_OK);
    CHECK(mfg_pass_begin(g, smoke) == MFG_OK && mfg_scene(g, kDepth, again) == MFG_OK);
    CHECK(again[0] == out[0] && fake.blits.size() == 1);
    CHECK(mfg_pass_end(g, kColor) == MFG_OK);
    CHECK(mfg_pass_begin(g, water) == MFG_OK && mfg_scene(g, kBoth, again) == MFG_OK);
    CHECK(again[0] == out[0] && again[1] != 0);
    CHECK(fake.blits.size() == 2 && fake.blits[1].mask == kColorBit);
    CHECK(mfg_pass_end(g, kBoth) == MFG_OK);
    CHECK(mfg_pass_begin(g, murk) == MFG_OK && mfg_scene(g, kBoth, again) == MFG_OK);  // both are stale now
    CHECK(fake.blits.size() == 4);
    CHECK(mfg_pass_end(g, kColor) == MFG_OK && mfg_frame_end(g) == MFG_OK);
    CHECK(mfg_copies(g, copies) == MFG_OK && copies[0] == 2 && copies[1] == 2);
    CHECK(mfg_gpu_bytes(g) == 640 * 360 * (4 + 8));

    // A new frame trusts no copy of the last one; glass that did draw makes smoke's stale.
    CHECK(mfg_frame_begin(g, &kTarget) == MFG_OK);
    CHECK(mfg_copies(g, copies) == MFG_OK && copies[0] == 0 && copies[1] == 0);
    CHECK(mfg_pass_begin(g, clouds) == MFG_OK && mfg_scene(g, kDepth, out) == MFG_OK && mfg_pass_end(g, kColor) == MFG_OK);
    CHECK(mfg_pass_begin(g, glass) == MFG_OK && mfg_pass_end(g, kBoth) == MFG_OK);
    CHECK(mfg_pass_begin(g, smoke) == MFG_OK && mfg_scene(g, kDepth, out) == MFG_OK && mfg_pass_end(g, 0) == MFG_OK);
    CHECK(mfg_frame_end(g) == MFG_OK);
    CHECK(mfg_copies(g, copies) == MFG_OK && copies[0] == 2 && copies[1] == 0);

    // A resize through the colour copy alone must not leave the depth copy at the old size.
    const mfg_target small = {kScene, {0, 0, 320, 180}};
    CHECK(mfg_frame_begin(g, &small) == MFG_OK && mfg_pass_begin(g, water) == MFG_OK);
    CHECK(mfg_scene(g, kColor, out) == MFG_OK && mfg_scene(g, kDepth, out) == MFG_OK);
    CHECK(mfg_gpu_bytes(g) == 320 * 180 * (4 + 8));
    CHECK(mfg_pass_end(g, 0) == MFG_OK && mfg_frame_end(g) == MFG_OK);
    int deleted = fake.deleted_textures;
    mfg_destroy(g);
    CHECK(fake.deleted_textures == deleted + 2);
}

}  // namespace

int main() {
    test_declaring();
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    test_order_of_calls();
    test_baseline_and_guard();
    test_scene_copies();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("frame_graph: ok");
    return 0;
}
