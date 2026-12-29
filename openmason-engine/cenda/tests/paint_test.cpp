// MasonPaint (mp_*) through its C ABI: handshake, the Skia pin, raster surfaces, error paths. No Skia header
// here on purpose: this is what a host sees.
#include "mason/paint.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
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
    CHECK(mp_gl_context_create(nullptr) == nullptr);
    CHECK(mp_gl_context_reset(nullptr) == MP_ERR_ARG);
    CHECK(mp_gl_surface_wrap(nullptr, 4, 4, 0, 0) == nullptr);
    mp_gl_context_destroy(nullptr);
}

}  // namespace

int main() {
    handshake();
    raster();
    objects();
    frames();
    stone();
    errors();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("paint: ok");
    return 0;
}
