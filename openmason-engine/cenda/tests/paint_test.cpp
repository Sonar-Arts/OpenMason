// MasonPaint (mp_*) through its C ABI: handshake, the Skia pin, raster surfaces, error paths. No Skia header
// here on purpose: this is what a host sees.
#include "mason/paint.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

void handshake() {
    CHECK(mp_abi_version() == MP_ABI_VERSION);
    // The pin is cmake/MasonSkia.cmake's: the library must be the Skia it names.
    CHECK(mp_skia_milestone() == MASON_SKIA_MILESTONE);
    CHECK(std::string(mp_skia_release()) == MASON_SKIA_RELEASE);
    CHECK(std::string(mp_skia_release()).rfind("m" + std::to_string(mp_skia_milestone()), 0) == 0);
    CHECK(mp_last_error() != nullptr);
}

void raster() {
    mp_surface* s = mp_raster_create(5, 3);
    CHECK(s != nullptr);
    if (s == nullptr) return;
    int32_t w = 0, h = 0, row = 0, bgra = -1;
    CHECK(mp_surface_info(s, &w, &h, &row, &bgra) == MP_OK);
    CHECK(w == 5 && h == 3 && row >= 20 && (bgra == 0 || bgra == 1));
    CHECK(mp_surface_info(s, nullptr, nullptr, nullptr, nullptr) == MP_OK);

    std::vector<uint8_t> px(5 * 3 * 4, 0xEE);
    CHECK(mp_surface_read_pixels(s, px.data(), static_cast<int64_t>(px.size())) == 60);
    for (uint8_t v : px) CHECK(v == 0);  // a new surface is transparent black

    // Half-transparent red is stored premultiplied: alpha 0x80, red 0x80, in N32 order.
    CHECK(mp_surface_clear(s, 0x80FF0000u) == MP_OK);
    CHECK(mp_surface_read_pixels(s, px.data(), static_cast<int64_t>(px.size())) == 60);
    const std::size_t red = bgra != 0 ? 2 : 0, blue = bgra != 0 ? 0 : 2;
    for (std::size_t i = 0; i < px.size(); i += 4) {
        CHECK(px[i + red] == 0x80 && px[i + 1] == 0 && px[i + blue] == 0 && px[i + 3] == 0x80);
    }
    CHECK(mp_surface_flush(s) == MP_OK);

    // Drawing lands on the live pixels.
    mp_paint green{};
    green.argb = 0xFF00FF00u;
    green.alpha = 1.0f;
    mp_draw_rect(s, 1, 1, 3, 2, &green);
    CHECK(mp_surface_color_at(s, 1, 1) == 0xFF00FF00u && mp_surface_color_at(s, 3, 1) != 0xFF00FF00u);
    CHECK(mp_surface_color_at(s, 5, 0) == 0);
    CHECK(static_cast<const uint8_t*>(mp_surface_pixels(s))[row + 4 + 1] == 0xFF);
    CHECK(mp_save(s) == 1 && mp_save_count(s) == 2);
    mp_restore_to(s, 1);
    CHECK(mp_save_count(s) == 1);

    // Too small a buffer.
    CHECK(mp_surface_read_pixels(s, px.data(), 59) == MP_ERR_ARG);
    CHECK(mp_surface_read_pixels(s, nullptr, 60) == MP_ERR_ARG);
    mp_surface_destroy(s);
}

void objects() {
    const uint8_t pixel[4] = {10, 20, 30, 255};
    mp_object* image = mp_image_from_pixels(pixel, 1, 1, 4, MP_RGBA_PREMUL);
    int32_t w = 0, h = 0;
    CHECK(image != nullptr && mp_image_size(image, &w, &h) == MP_OK && w == 1 && h == 1);
    uint8_t back[4] = {};
    CHECK(mp_image_read_pixels(image, MP_RGBA_UNPREMUL, back, 4) == MP_OK && std::memcmp(back, pixel, 4) == 0);
    CHECK(mp_image_read_pixels(image, MP_RGBA_UNPREMUL, back, 3) == MP_ERR_ARG);
    // The wrong kind of object is an error, never a cast.
    CHECK(mp_font_create(image, 12) == nullptr);
    CHECK(mp_font_measure(image, "a", 1) == 0.0f);
    mp_object* shader = mp_shader_image(image, 1, 1, 0, nullptr);
    CHECK(shader != nullptr && mp_image_size(shader, &w, &h) == MP_ERR_ARG);
    mp_object_destroy(image);  // the shader keeps it alive
    mp_object_destroy(shader);

    const uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(mp_image_from_encoded(junk, sizeof junk) == nullptr);
    CHECK(std::strlen(mp_last_error()) > 0);
    CHECK(mp_typeface_from_data(junk, sizeof junk) == nullptr);
    CHECK(mp_decode_pixels(junk, sizeof junk, MP_N32_PREMUL, &w, &h, nullptr, 0) == MP_ERR_FORMAT);
    CHECK(mp_effect_create("nonsense", 8) == nullptr);
    const uint8_t verbs[2] = {'M', 'L'};
    const float points[3] = {0, 0, 1};
    CHECK(mp_path_create(verbs, 2, points, 3) == nullptr);
    mp_object_destroy(nullptr);
}

// A 2 x 1 GIF of two frames: red and green for 330 ms, then blue in the second pixel alone for 50 ms.
void frames() {
    const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a', 2, 0, 1, 0, 0x91, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0,
                           0x21, 0xF9, 4, 4, 33, 0, 0, 0, 0x2C, 0, 0, 0, 0, 2, 0, 1, 0, 0, 2, 2, 0x44, 0x0A, 0,
                           0x21, 0xF9, 4, 4, 5, 0, 0, 0, 0x2C, 1, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x54, 0x01, 0, 0x3B};
    const auto size = static_cast<int64_t>(sizeof gif);
    CHECK(mp_frame_count(gif, size) == 2);
    const uint32_t none = 0;
    CHECK(mp_frame_count(reinterpret_cast<const uint8_t*>(&none), 4) == MP_ERR_FORMAT);
    int32_t w = 0, h = 0, millis = 0;
    uint8_t px[8] = {};
    CHECK(mp_decode_frame(gif, size, 0, MP_RGBA_UNPREMUL, &w, &h, &millis, px, 8) == MP_OK && w == 2 && h == 1 && millis == 330);
    CHECK(px[0] == 255 && px[1] == 0 && px[5] == 255 && px[4] == 0);
    CHECK(mp_decode_frame(gif, size, 1, MP_RGBA_UNPREMUL, &w, &h, &millis, px, 8) == MP_OK && millis == 50);
    CHECK(px[0] == 255 && px[6] == 255 && px[5] == 0);  // the first pixel is what is left of the frame before
    CHECK(mp_decode_frame(gif, size, 2, MP_RGBA_UNPREMUL, &w, &h, &millis, px, 8) == MP_ERR_ARG);
}

// The stone is the same wherever it is asked for: the runtime's "panel" is this one (ui_looks.cpp).
void stone() {
    mp_surface* s = mp_raster_create(40, 40);
    const float box[4] = {4, 4, 24, 24};
    const uint32_t colors[7] = {0xFF6B6B6B, 0xFF1F1F1F, 0x38FFFFFF, 0x55000000, 0x66000000, 0x38000000, 0x22FFFFFF};
    mp_draw_stone(s, box, 4, colors);
    CHECK(mp_surface_color_at(s, 1, 1) == 0 && mp_surface_color_at(s, 16, 4) != 0xFF6B6B6B);  // outside; the rim
    CHECK(mp_surface_color_at(s, 16, 30) >> 24 != 0 && mp_surface_color_at(s, 16, 30) >> 24 != 255);  // a shadow below
    int plain = 0, speckled = 0;
    for (int y = 8; y < 24; ++y) for (int x = 8; x < 24; ++x) ++(mp_surface_color_at(s, x, y) == 0xFF6B6B6B ? plain : speckled);
    CHECK(plain > 50 && speckled > 10);
    const uint32_t fill_only[7] = {0xFF6B6B6B, 0, 0, 0, 0, 0, 0};
    mp_surface_clear(s, 0);
    mp_draw_stone(s, box, 4, fill_only);
    CHECK(mp_surface_color_at(s, 16, 30) == 0 && mp_surface_color_at(s, 16, 4) == 0xFF6B6B6B && mp_surface_color_at(s, 12, 12) == 0xFF6B6B6B);
    mp_surface_destroy(s);
}

// --- The GL state a host keeps around its own work, on a GL that only remembers -----------------------------------------

struct FakeGl {
    std::map<unsigned, std::array<float, 4>> values;  // by the name glGet has for them
    std::map<unsigned, bool> on;
    std::map<int, int> element_buffers;  // of each vertex array
    std::array<int, 32> textures{}, samplers{};
    bool operator==(const FakeGl&) const = default;

    int unit() { return static_cast<int>(values[0x84E0][0]) - 0x84C0; }
    void set(unsigned name, float a, float b = 0, float c = 0, float d = 0) { values[name] = {a, b, c, d}; }
} gl;

template <typename T>
void get(unsigned name, T* out) {
    if (name == 0x8069) return void(*out = static_cast<T>(gl.textures[static_cast<std::size_t>(gl.unit())]));
    if (name == 0x8919) return void(*out = static_cast<T>(gl.samplers[static_cast<std::size_t>(gl.unit())]));
    if (name == 0x8895) return void(*out = static_cast<T>(gl.element_buffers[static_cast<int>(gl.values[0x85B5][0])]));
    const int count = name == 0x0BA2 || name == 0x0C10 || name == 0x0C23 || name == 0x8005 || name == 0x0C22 ? 4 : name == 0x0B40 ? 2 : 1;
    for (int i = 0; i < count; ++i) out[i] = static_cast<T>(gl.values[name][static_cast<std::size_t>(i)]);
}

// A lambda as a plain function (MSVC knows several calling conventions for one, so not by its unary plus).
template <typename L, typename R, typename... A>
auto plain(L f, R (L::*)(A...) const) {
    R (*const p)(A...) = f;
    return p;
}

mp_gl_proc fake_gl(const char* called) {
    const auto as = [](auto f) { return reinterpret_cast<mp_gl_proc>(plain(f, &decltype(f)::operator())); };
    using U = unsigned;
    using B = unsigned char;
    static const std::map<std::string, mp_gl_proc> functions{
        {"glGetIntegerv", as([](U n, int* v) { get(n, v); })}, {"glGetFloatv", as([](U n, float* v) { get(n, v); })},
        {"glIsEnabled", as([](U n) -> B { return gl.on[n]; })}, {"glEnable", as([](U n) { gl.on[n] = true; })}, {"glDisable", as([](U n) { gl.on[n] = false; })},
        {"glUseProgram", as([](U v) { gl.set(0x8B8D, static_cast<float>(v)); })}, {"glBindVertexArray", as([](U v) { gl.set(0x85B5, static_cast<float>(v)); })},
        {"glBindBuffer", as([](U target, U v) {
             if (target == 0x8893) gl.element_buffers[static_cast<int>(gl.values[0x85B5][0])] = static_cast<int>(v);
             else gl.set(target == 0x8892 ? 0x8894 : target == 0x88EB ? 0x88ED : 0x88EF, static_cast<float>(v));
         })},
        {"glBindFramebuffer", as([](U target, U v) {
             if (target != 0x8CA8) gl.set(0x8CA6, static_cast<float>(v));
             if (target != 0x8CA9) gl.set(0x8CAA, static_cast<float>(v));
         })},
        {"glActiveTexture", as([](U v) { gl.set(0x84E0, static_cast<float>(v)); })}, {"glBindTexture", as([](U, U v) { gl.textures[static_cast<std::size_t>(gl.unit())] = static_cast<int>(v); })},
        {"glBindSampler", as([](U u, U v) { gl.samplers[u] = static_cast<int>(v); })},
        {"glViewport", as([](int a, int b, int c, int d) { gl.set(0x0BA2, static_cast<float>(a), static_cast<float>(b), static_cast<float>(c), static_cast<float>(d)); })},
        {"glScissor", as([](int a, int b, int c, int d) { gl.set(0x0C10, static_cast<float>(a), static_cast<float>(b), static_cast<float>(c), static_cast<float>(d)); })},
        {"glBlendFuncSeparate", as([](U a, U b, U c, U d) {
             gl.set(0x80C9, static_cast<float>(a)), gl.set(0x80C8, static_cast<float>(b)), gl.set(0x80CB, static_cast<float>(c)), gl.set(0x80CA, static_cast<float>(d));
         })},
        {"glBlendEquationSeparate", as([](U a, U b) { gl.set(0x8009, static_cast<float>(a)), gl.set(0x883D, static_cast<float>(b)); })},
        {"glBlendColor", as([](float a, float b, float c, float d) { gl.set(0x8005, a, b, c, d); })}, {"glClearColor", as([](float a, float b, float c, float d) { gl.set(0x0C22, a, b, c, d); })},
        {"glColorMask", as([](B a, B b, B c, B d) { gl.set(0x0C23, a, b, c, d); })}, {"glDepthMask", as([](B v) { gl.set(0x0B72, v); })}, {"glDepthFunc", as([](U v) { gl.set(0x0B74, static_cast<float>(v)); })},
        {"glStencilMask", as([](U v) { gl.set(0x0B98, static_cast<float>(v)), gl.set(0x8CA5, static_cast<float>(v)); })},
        {"glStencilFuncSeparate", as([](U face, U f, int ref, U mask) {
             const bool front = face == 0x0404;
             gl.set(front ? 0x0B92 : 0x8800, static_cast<float>(f)), gl.set(front ? 0x0B97 : 0x8CA3, static_cast<float>(ref)), gl.set(front ? 0x0B93 : 0x8CA4, static_cast<float>(mask));
         })},
        {"glStencilMaskSeparate", as([](U face, U v) { gl.set(face == 0x0404 ? 0x0B98 : 0x8CA5, static_cast<float>(v)); })},
        {"glStencilOpSeparate", as([](U face, U a, U b, U c) {
             const unsigned at = face == 0x0404 ? 0x0B94 : 0x8801;
             gl.set(at, static_cast<float>(a)), gl.set(at + 1, static_cast<float>(b)), gl.set(at + 2, static_cast<float>(c));
         })},
        {"glPolygonMode", as([](U face, U v) {
             auto& mode = gl.values[0x0B40];
             if (face != 0x0405) mode[0] = static_cast<float>(v);
             if (face != 0x0404 && mode[1] != 0) mode[1] = static_cast<float>(v);  // 0: a core context that names one mode only
         })},
        {"glPolygonOffset", as([](float a, float b) { gl.set(0x8038, a), gl.set(0x2A00, b); })}, {"glFrontFace", as([](U v) { gl.set(0x0B46, static_cast<float>(v)); })},
        {"glPixelStorei", as([](U n, int v) { gl.set(n, static_cast<float>(v)); })}};
    const auto known = functions.find(called);
    return known == functions.end() ? nullptr : known->second;
}

// Everything a State keeps, each at another value for another seed.
void set_everything(int seed) {
    int next = seed;
    const auto v = [&] { return static_cast<float>(++next % 97 + 1); };
    for (const unsigned name : std::initializer_list<unsigned>{0x8B8D, 0x85B5, 0x8894, 0x8CA6, 0x8CAA, 0x88EF, 0x88ED, 0x0B46, 0x0B74, 0x80C9, 0x80C8, 0x80CB, 0x80CA, 0x8009, 0x883D, 0x0B92, 0x0B97, 0x0B93, 0x0B98, 0x0B94, 0x0B95, 0x0B96,
                                0x8800, 0x8CA3, 0x8CA4, 0x8CA5, 0x8801, 0x8802, 0x8803, 0x8038, 0x2A00, 0x0CF5, 0x0CF2, 0x0CF3, 0x0CF4, 0x806E, 0x806D, 0x0D05, 0x0D02, 0x0D03, 0x0D04, 0x806C, 0x806B}) {
        gl.set(name, v());
    }
    for (const unsigned name : std::initializer_list<unsigned>{0x0BA2, 0x0C10, 0x8005, 0x0C22}) gl.values[name] = {v(), v(), v(), v()};
    for (const unsigned name : std::initializer_list<unsigned>{0x0C11, 0x0BE2, 0x0B71, 0x0B90, 0x0B44, 0x8DB9, 0x809D, 0x8F9D, 0x8037, 0x2A02, 0x0BD0, 0x0BF2, 0x809E}) gl.on[name] = (seed & 1) != 0;
    gl.values[0x0C23] = {static_cast<float>(seed & 1), 1, static_cast<float>(seed & 1), 0};
    gl.set(0x0B72, static_cast<float>(seed & 1));
    gl.element_buffers[static_cast<int>(gl.values[0x85B5][0])] = seed;
    for (int i = 0; i < 16; ++i) gl.textures[static_cast<std::size_t>(i)] = seed + i, gl.samplers[static_cast<std::size_t>(i)] = seed * 3 + i;
    gl.set(0x84E0, static_cast<float>(0x84C0 + seed % 16));
}

void gl_state() {
    CHECK(mp_gl_load(fake_gl) == MP_OK);
    constexpr float kModes[][2] = {{0x1B02, 0x1B02}, {0x1B01, 0}, {0x1B01, 0x1B02}, {0, 0}};  // one for both faces; a core context; a compatibility one with two; one that does not say
    for (const auto& mode : kModes) {
        set_everything(5);
        gl.values[0x0B40] = {mode[0], mode[1], 0, 0};
        const FakeGl before = gl;
        mp_gl_state* const kept = mp_gl_state_keep();
        CHECK(kept != nullptr && gl == before);  // reading changes nothing
        const int callers = static_cast<int>(gl.values[0x85B5][0]);
        gl.element_buffers[callers] = 77;  // bound while the caller's vertex array still was
        set_everything(12);
        if (mode[0] != 0) gl.values[0x0B40] = {0x1B00, mode[1] == 0 ? 0.0f : 0x1B00, 0, 0};
        const int others = static_cast<int>(gl.values[0x85B5][0]);
        mp_gl_state_restore(kept);
        gl.element_buffers.erase(others);  // the other vertex array's own
        CHECK(gl == before);
    }
}

void errors() {
    CHECK(mp_raster_create(0, 4) == nullptr);
    CHECK(mp_raster_create(4, -1) == nullptr);
    CHECK(mp_raster_create(1 << 20, 4) == nullptr);
    CHECK(mp_surface_info(nullptr, nullptr, nullptr, nullptr, nullptr) == MP_ERR_ARG);
    CHECK(mp_surface_clear(nullptr, 0) == MP_ERR_ARG);
    CHECK(mp_surface_flush(nullptr) == MP_ERR_ARG);
    CHECK(mp_surface_read_pixels(nullptr, nullptr, 0) == MP_ERR_ARG);
    mp_surface_destroy(nullptr);
    // GL needs a context; without a getter there is nothing to ask.
    CHECK(mp_gl_load(nullptr) == MP_ERR_ARG && mp_gl_context_create(nullptr, 0) == nullptr);
    CHECK(mp_gl_load([](const char*) -> mp_gl_proc { return nullptr; }) == MP_ERR_GL);
    CHECK(mp_gl_state_keep() == nullptr && std::strlen(mp_last_error()) > 0);
    mp_gl_state_restore(nullptr);
    CHECK(mp_gl_frame_create(nullptr) == nullptr && mp_gl_frame_begin(nullptr, nullptr) == nullptr && mp_gl_frame_end(nullptr) == MP_ERR_ARG);
    mp_gl_frame_destroy(nullptr);
    mp_gl_context_destroy(nullptr);
    // Nothing of the graphics card on a raster surface.
    mp_surface* s = mp_raster_create(4, 4);
    const float all[4] = {0, 0, 4, 4};
    mp_draw_gl_texture(s, 1, 4, 4, 1, all, all, 0);
    CHECK(mp_surface_color_at(s, 2, 2) == 0);
    mp_surface_destroy(s);
    const uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(mp_image_from_omt(junk, sizeof junk) == nullptr && mp_image_from_omt(nullptr, 0) == nullptr);
}

}  // namespace

int main() {
    handshake();
    raster();
    objects();
    frames();
    stone();
    gl_state();
    errors();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("paint: ok");
    return 0;
}
