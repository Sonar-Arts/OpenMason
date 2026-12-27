// Mason tile arrays (mta_*, OpenMason #189) over a fake GL that keeps what was uploaded: layer numbers, scaling, the
// face table's fallbacks, what a refill reports, failed fills, lookups during refills, GL state. That Stonebreak's
// blocks get the layers its Java builder gave them is BlockTextureArrayParityTest's (Stonebreak). Plain CHECKs.

#include "cenda/render.h"
#include "mason/tile_array.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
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

// ---- the fake GL --------------------------------------------------------------------------------

using Enum = unsigned int;
constexpr Enum kArray = 0x8C1A;

struct Fake {
    unsigned bound = 77, unpack_buffer = 78, next = 100;
    std::map<Enum, int> unpack{{0x0CF5, 2}, {0x0CF2, 3}, {0x0CF3, 4}, {0x0CF4, 5}, {0x806D, 6}, {0x806E, 7}};
    std::map<Enum, int> parameters;
    std::vector<unsigned char> texels;
    std::vector<unsigned> deleted;
    unsigned uploaded_to = 0;
    int side = 0, layers = 0, uploads = 0, mipmaps = 0, max_layers = 8;
    float anisotropy = 0;
} fake;

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_delete(int n, const unsigned* names) { fake.deleted.insert(fake.deleted.end(), names, names + n); }
void FAKE_GLAPI fk_bind_texture(Enum target, unsigned id) {
    if (target == kArray) fake.bound = id;
}
void FAKE_GLAPI fk_bind_buffer(Enum target, unsigned id) {
    if (target == 0x88EC) fake.unpack_buffer = id;
}
void FAKE_GLAPI fk_pixel_store(Enum name, int v) { fake.unpack[name] = v; }
void FAKE_GLAPI fk_image3d(Enum target, int level, int internal, int w, int h, int d, int, Enum format, Enum type,
                           const void* pixels) {
    CHECK(target == kArray && level == 0 && internal == 0x8058 && w == h && format == 0x1908 && type == 0x1401);
    CHECK(fake.unpack_buffer == 0);
    for (const auto& [name, value] : fake.unpack) CHECK(value == (name == 0x0CF5 ? 1 : 0));
    const auto* at = static_cast<const unsigned char*>(pixels);
    fake.texels.assign(at, at + static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(d) * 4);
    fake.uploaded_to = fake.bound;
    fake.side = w;
    fake.layers = d;
    fake.uploads++;
}
void FAKE_GLAPI fk_mipmap(Enum target) {
    CHECK(target == kArray && fake.bound == fake.uploaded_to);
    fake.mipmaps++;
}
void FAKE_GLAPI fk_parameter(Enum, Enum name, int v) { fake.parameters[name] = v; }
void FAKE_GLAPI fk_parameter_fv(Enum, Enum name, const float* v) {
    if (name == 0x84FE) fake.anisotropy = *v;
}
void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    *out = 0;
    if (name == 0x821B) *out = 4;
    if (name == 0x821C) *out = 1;
    if (name == 0x84E0) *out = 0x84C0;
    if (name == 0x88FF) *out = fake.max_layers;
    if (name == 0x8C1D) *out = static_cast<int>(fake.bound);
    if (name == 0x88EF) *out = static_cast<int>(fake.unpack_buffer);
    if (fake.unpack.count(name) != 0) *out = fake.unpack[name];
}
void FAKE_GLAPI fk_get_floatv(Enum name, float* out) { *out = name == 0x84FF ? 16.0F : 0.0F; }
void FAKE_GLAPI fk_nothing() {}

template <typename F>
cx_gl_proc proc(F* f) {
    return reinterpret_cast<cx_gl_proc>(f);
}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> known = {
        {"glGenTextures", proc(&fk_gen)},
        {"glDeleteTextures", proc(&fk_delete)},
        {"glBindTexture", proc(&fk_bind_texture)},
        {"glBindBuffer", proc(&fk_bind_buffer)},
        {"glPixelStorei", proc(&fk_pixel_store)},
        {"glTexImage3D", proc(&fk_image3d)},
        {"glGenerateMipmap", proc(&fk_mipmap)},
        {"glTexParameteri", proc(&fk_parameter)},
        {"glTexParameterfv", proc(&fk_parameter_fv)},
        {"glGetIntegerv", proc(&fk_get_integerv)},
        {"glGetFloatv", proc(&fk_get_floatv)},
        {"glGetStringi", nullptr},
    };
    auto at = known.find(name);
    return at != known.end() ? at->second : proc(&fk_nothing);
}

// ---- helpers ------------------------------------------------------------------------------------

constexpr int kTile = 4;
using Pixels = std::vector<uint8_t>;

// Every pixel tells its place: (x, y, tag, 255).
Pixels picture(int width, int height, uint8_t tag) {
    Pixels out;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            for (const int v : {x, y, int{tag}, 255}) out.push_back(static_cast<uint8_t>(v));
        }
    }
    return out;
}

int32_t add(mta_tiles* t, uint8_t tag, int width = kTile, int height = kTile) {
    return mta_image_rgba(t, picture(width, height, tag).data(), width, height);
}

// A layer of its own content.
int32_t layer(mta_tiles* t, uint8_t tag) { return mta_layer(t, add(t, tag), 0); }

using Six = std::array<int32_t, 6>;
constexpr Six all(int32_t v) { return {v, v, v, v, v, v}; }

// ---- tests --------------------------------------------------------------------------------------

void test_layers() {
    mta_tiles* t = mta_create(kTile);
    CHECK(add(t, 1) == MTA_ERR_ARG);  // nothing begun
    CHECK(mta_begin(t) == MTA_OK);
    CHECK(mta_layer(t, add(t, 1), MTA_UNIQUE) == 0);
    const int32_t two = add(t, 2);
    const int32_t three = add(t, 3);
    CHECK(mta_layer(t, three, 0) == 1);           // by use, not by image
    CHECK(mta_layer(t, two, 0) == 2);
    CHECK(mta_layer(t, add(t, 3), 0) == 1);       // equal content
    CHECK(mta_layer(t, add(t, 1), 0) == 3);       // a unique layer is nobody else's
    CHECK(mta_layer(t, two, MTA_UNIQUE) == 4);
    CHECK(mta_layer(t, two, 0) == 2);
    CHECK(mta_layer(t, 99, 0) == MTA_ERR_ARG && mta_layer(t, -1, 0) == MTA_ERR_ARG);
    CHECK(mta_commit(t, MTA_NO_TEXTURE) == 0);
    mta_info info{};
    CHECK(mta_get(t, &info) == MTA_OK && info.layer_count == 5 && info.texture == 0 && info.gpu_bytes == 0);
    Pixels out(kTile * kTile * 4);
    CHECK(mta_pixels(t, 1, out.data()) == MTA_OK && out == picture(kTile, kTile, 3));
    CHECK(mta_pixels(t, 5, out.data()) == MTA_ERR_ARG);
    CHECK(mta_commit(t, MTA_NO_TEXTURE) == MTA_ERR_ARG);  // the fill is over
    CHECK(mta_begin(t) == MTA_OK && mta_commit(t, MTA_NO_TEXTURE) == MTA_ERR_ARG);  // nothing in it
    mta_destroy(t);
}

void test_scaling() {
    mta_tiles* t = mta_create(kTile);
    mta_begin(t);
    // Smaller, larger, odd: the texel under each pixel's centre, x and y apart.
    const int sizes[][2] = {{1, 1}, {2, 8}, {3, 5}, {16, 7}, {4, 4}};
    for (int i = 0; i < 5; i++) CHECK(mta_layer(t, add(t, static_cast<uint8_t>(i), sizes[i][0], sizes[i][1]), 0) == i);
    mta_commit(t, MTA_NO_TEXTURE);
    for (int i = 0; i < 5; i++) {
        Pixels out(kTile * kTile * 4);
        mta_pixels(t, i, out.data());
        bool good = true;
        for (int y = 0; y < kTile; y++) {
            for (int x = 0; x < kTile; x++) {
                const uint8_t* p = out.data() + (y * kTile + x) * 4;
                good = good && p[0] == static_cast<int>((x + 0.5) * sizes[i][0] / kTile)
                       && p[1] == static_cast<int>((y + 0.5) * sizes[i][1] / kTile) && p[2] == i && p[3] == 255;
            }
        }
        CHECK(good);
    }
    mta_destroy(t);
}

void test_encoded() {
    // 2 x 1, RGBA: (255, 0, 0, 255), (0, 0, 255, 128).
    static const unsigned char png[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xF4, 0x22, 0x7F, 0x8A, 0x00, 0x00, 0x00,
        0x0E, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0x00, 0x42, 0x0D, 0x00, 0x0F, 0x7A, 0x03,
        0x7E, 0x77, 0xE9, 0x7F, 0x97, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    mta_tiles* t = mta_create(2);
    mta_begin(t);
    CHECK(mta_image(t, png, 20) == MTA_ERR_IMAGE);
    CHECK(mta_image(t, png, 0) == MTA_ERR_IMAGE && mta_image(t, nullptr, 0) == MTA_ERR_IMAGE);
    CHECK(mta_last_error()[0] != '\0');
    CHECK(mta_layer(t, mta_image(t, png, sizeof png), 0) == 0);  // broken ones took no number
    mta_commit(t, MTA_NO_TEXTURE);
    Pixels out(16);
    mta_pixels(t, 0, out.data());
    CHECK((out == Pixels{255, 0, 0, 255, 0, 0, 255, 128, 255, 0, 0, 255, 0, 0, 255, 128}));
    mta_destroy(t);
}

void test_table() {
    mta_tiles* t = mta_create(kTile);
    CHECK(mta_layer_of(t, 1, nullptr, 0) == 0);  // before any commit
    mta_begin(t);
    for (uint8_t i = 0; i < 9; i++) layer(t, i);
    const Six own{1, 2, 3, -1, 5, 6};
    const Six lit{-1, 7, -1, -1, -1, -1};
    CHECK(mta_faces(t, 5, nullptr, own.data()) == MTA_OK && mta_faces(t, 5, "Lit", lit.data()) == MTA_OK);
    const int32_t ids[3] = {0, 40, 40};
    const int32_t layers[3] = {1, 4, 8};
    CHECK(mta_authored(t, 5, nullptr, ids, layers, 3) == MTA_OK);
    const int32_t lit_id = 41;
    const int32_t lit_layer = 2;
    CHECK(mta_authored(t, 5, "Open", &lit_id, &lit_layer, 1) == MTA_OK);
    const Six beyond = all(9);
    const int32_t nine = 9;
    CHECK(mta_faces(t, 5, nullptr, beyond.data()) == MTA_ERR_ARG && mta_authored(t, 5, nullptr, ids, &nine, 1) == MTA_ERR_ARG);
    CHECK(mta_faces(t, -1, nullptr, own.data()) == MTA_ERR_ARG && mta_faces(t, MTA_MAX_BLOCK + 1, nullptr, own.data()) == MTA_ERR_ARG);
    CHECK(mta_layer_of(t, 5, nullptr, 0) == 0);  // not committed yet
    CHECK(mta_commit(t, MTA_NO_TEXTURE) == 0);

    CHECK(mta_layer_of(t, 5, nullptr, 0) == 1 && mta_layer_of(t, 5, nullptr, 3) == 0);
    CHECK(mta_layer_of(t, 5, "Lit", 1) == 7 && mta_layer_of(t, 5, "Lit", 0) == 1 && mta_layer_of(t, 5, "None", 1) == 2);
    CHECK(mta_layer_of(t, 5, nullptr, 6) == 0 && mta_layer_of(t, 5, nullptr, -1) == 0);
    CHECK(mta_layer_of(t, 4, nullptr, 0) == 0 && mta_layer_of(t, 6, nullptr, 0) == 0 && mta_layer_of(t, -1, nullptr, 0) == 0);
    CHECK(mta_layer_of_authored(t, 5, nullptr, 40, 0) == 8);   // the last one given
    CHECK(mta_layer_of_authored(t, 5, nullptr, 99, 1) == 2);
    CHECK(mta_layer_of_authored(t, 5, "Lit", 40, 1) == 8);     // the state has no ids: the block's
    CHECK(mta_layer_of_authored(t, 5, "Lit", 99, 1) == 7);
    CHECK(mta_layer_of_authored(t, 5, "Open", 41, 0) == 2);
    CHECK(mta_layer_of_authored(t, 5, "Open", 40, 1) == 2);    // the state has ids, not this one: the side
    CHECK(mta_layer_of_authored(t, 9, "Open", 40, 1) == 0);
    mta_destroy(t);
}

// Fills `blocks` blocks after the error tile; block b has layer b on every side, and a state on the first.
int32_t fill(mta_tiles* t, int blocks, int state_layer, uint32_t flags, int first = 1) {
    mta_begin(t);
    for (int i = 0; i <= blocks; i++) layer(t, static_cast<uint8_t>(i));
    for (int b = 1; b <= blocks; b++) mta_faces(t, b, nullptr, all(b).data());
    mta_faces(t, 1, nullptr, all(first).data());
    mta_faces(t, 1, "S", all(state_layer).data());
    return mta_commit(t, flags);
}

void test_refill() {
    mta_tiles* t = mta_create(kTile);
    CHECK(fill(t, 3, 2, MTA_NO_TEXTURE) == 0);
    CHECK(fill(t, 3, 2, MTA_NO_TEXTURE) == 0);
    CHECK(fill(t, 4, 2, MTA_NO_TEXTURE) == 0);  // a new block moves nobody
    CHECK(fill(t, 4, 3, MTA_NO_TEXTURE) == 1);  // a state's layers count
    CHECK(fill(t, 4, 3, MTA_NO_TEXTURE, 2) == 1);
    CHECK(fill(t, 3, 3, MTA_NO_TEXTURE, 2) == 1);  // block 4 is gone
    CHECK(mta_layer_of(t, 4, nullptr, 0) == 0 && mta_layer_of(t, 1, nullptr, 0) == 2);
    mta_begin(t);  // given up
    layer(t, 50);
    CHECK(mta_layer_of(t, 1, nullptr, 0) == 2);
    CHECK(fill(t, 3, 3, MTA_NO_TEXTURE, 2) == 0);
    mta_destroy(t);
}

void test_threads() {
    mta_tiles* t = mta_create(kTile);
    fill(t, 3, 2, MTA_NO_TEXTURE);
    std::atomic<bool> stop{false};
    std::atomic<bool> good{true};
    std::vector<std::thread> readers;
    for (int i = 0; i < 3; i++) {
        readers.emplace_back([&] {
            while (!stop) {
                const int32_t s = mta_layer_of(t, 1, "S", 0);
                if ((s != 2 && s != 3) || mta_layer_of(t, 2, nullptr, 4) != 2) good = false;
            }
        });
    }
    for (int i = 0; i < 200; i++) fill(t, 3, 2 + i % 2, MTA_NO_TEXTURE);
    stop = true;
    for (std::thread& r : readers) r.join();
    CHECK(good);
    mta_destroy(t);
}

void test_texture() {
    const Fake before = fake;
    mta_tiles* t = mta_create(kTile);
    CHECK(fill(t, 3, 2, 0) == 0);
    mta_info info{};
    mta_get(t, &info);
    CHECK(info.texture != 0 && info.texture == fake.uploaded_to && info.layer_count == 4);
    CHECK(info.gpu_bytes == 4 * 4 * (16 + 4 + 1));
    CHECK(fake.side == kTile && fake.layers == 4 && fake.uploads == 1 && fake.mipmaps == 1);
    for (int i = 0; i < 4; i++) {
        Pixels out(kTile * kTile * 4);
        mta_pixels(t, i, out.data());
        CHECK(std::memcmp(fake.texels.data() + static_cast<size_t>(i) * out.size(), out.data(), out.size()) == 0);
    }
    CHECK(fake.parameters[0x2801] == 0x2702 && fake.parameters[0x2800] == 0x2600);
    CHECK(fake.parameters[0x2802] == 0x2901 && fake.parameters[0x2803] == 0x2901 && fake.anisotropy == 8.0F);
    CHECK(fake.bound == before.bound && fake.unpack_buffer == before.unpack_buffer && fake.unpack == before.unpack);

    CHECK(fill(t, 4, 3, 0) == 1 && fake.uploads == 2 && fake.uploaded_to == info.texture);  // the same texture
    CHECK(fill(t, 8, 3, 0) == MTA_ERR_FULL && fake.uploads == 2);  // 9 layers of 8: what was there stays
    mta_get(t, &info);
    CHECK(info.layer_count == 5 && mta_layer_of(t, 4, nullptr, 0) == 4 && mta_layer_of(t, 8, nullptr, 0) == 0);
    mta_destroy(t);
    CHECK(fake.deleted == std::vector<unsigned>{info.texture});
}

}  // namespace

int main() {
    CHECK(mta_abi_version() == MTA_ABI_VERSION);
    CHECK(mta_create(0) == nullptr && mta_create(MTA_MAX_TILE + 1) == nullptr);
    test_layers();
    test_scaling();
    test_encoded();
    test_table();
    test_refill();
    test_threads();
    mta_tiles* t = mta_create(kTile);
    CHECK(fill(t, 1, 1, 0) == MTA_ERR_GL);  // no GL yet
    mta_destroy(t);
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    test_texture();
    if (failures == 0) std::puts("tile_array: ok");
    return failures == 0 ? 0 : 1;
}
