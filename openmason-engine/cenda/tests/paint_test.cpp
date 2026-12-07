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

    // Too small a buffer, bytes that are no picture.
    CHECK(mp_surface_read_pixels(s, px.data(), 59) == MP_ERR_ARG);
    CHECK(mp_surface_read_pixels(s, nullptr, 60) == MP_ERR_ARG);
    const uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(mp_surface_draw_picture(s, junk, sizeof junk) == MP_ERR_FORMAT);
    CHECK(std::strlen(mp_last_error()) > 0);
    CHECK(mp_surface_draw_picture(s, nullptr, 8) == MP_ERR_ARG);
    CHECK(mp_surface_draw_picture(s, junk, 0) == MP_ERR_ARG);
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
    errors();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("paint: ok");
    return 0;
}
