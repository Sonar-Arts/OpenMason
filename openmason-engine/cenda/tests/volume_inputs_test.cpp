// Mason volume inputs (mvi_*, OpenMason #185) over a fake GL that keeps texture contents and records draws: noise
// bytes, what a streamed map asks for and where it lands, a column cache's schedule and GL state. That the noise is
// the Java engine's and that pictures are right is VolumeNoiseParityTest's and VolumeInputsGlTest's (Java). Plain CHECKs.

#include "cenda/render.h"
#include "mason/volume_inputs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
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
constexpr Enum kTex2d = 0x0DE1;

struct Texture {
    int width = 0, height = 0, cell = 0;
    std::vector<unsigned char> data;
    int writes = 0;  // cells
};

struct Drawn {
    unsigned program;
    unsigned framebuffer;
    int viewport[4];
};

struct Fake {
    std::map<unsigned, Texture> textures;
    std::map<unsigned, unsigned> bound;     // unit -> 2D texture
    std::map<unsigned, unsigned> samplers;  // unit -> sampler
    std::map<Enum, int> unpack{{0x0CF5, 4}, {0x0CF2, 0}, {0x0CF3, 0}, {0x0CF4, 0}, {0x806D, 0}, {0x806E, 0}};
    std::map<Enum, bool> on;
    std::map<std::string, int> locations;
    std::vector<Drawn> draws;
    std::vector<float> grids;
    unsigned active = 0, program = 0, array = 0, draw_fbo = 0, read_fbo = 0, unpack_buffer = 0, next = 100;
    int viewport[4] = {1, 2, 3, 4};
    unsigned char depth_mask = 1;
    int mipmaps = 0;
} fake;

int cell_bytes(Enum format, Enum type) {
    const int channels = format == 0x1903 ? 1 : format == 0x8227 ? 2 : format == 0x1907 ? 3 : 4;
    return channels * (type == 0x1406 ? 4 : 1);
}

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_active(Enum unit) { fake.active = unit - 0x84C0; }
void FAKE_GLAPI fk_bind_texture(Enum t, unsigned id) {
    if (t == kTex2d) fake.bound[fake.active] = id;
}
void FAKE_GLAPI fk_bind_sampler(unsigned unit, unsigned id) { fake.samplers[unit] = id; }
void FAKE_GLAPI fk_bind_buffer(Enum t, unsigned id) {
    if (t == 0x88EC) fake.unpack_buffer = id;
}
void FAKE_GLAPI fk_pixel_store(Enum name, int v) { fake.unpack[name] = v; }
void FAKE_GLAPI fk_image(Enum, int, int, int w, int h, int, Enum format, Enum type, const void* pixels) {
    Texture& t = fake.textures[fake.bound[fake.active]];
    t = {w, h, cell_bytes(format, type), {}, 0};
    t.data.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(t.cell), 0xEE);
    if (pixels != nullptr) std::memcpy(t.data.data(), pixels, t.data.size());
}
void FAKE_GLAPI fk_sub_image(Enum, int, int x, int y, int w, int h, Enum format, Enum type, const void* pixels) {
    Texture& t = fake.textures[fake.bound[fake.active]];
    CHECK(fake.unpack_buffer == 0 && fake.unpack[0x0CF5] == 1 && fake.unpack[0x0CF3] == 0 && fake.unpack[0x0CF4] == 0);
    CHECK(cell_bytes(format, type) == t.cell);
    CHECK(x >= 0 && y >= 0 && w > 0 && h > 0 && x + w <= t.width && y + h <= t.height);
    const int row = fake.unpack[0x0CF2] != 0 ? fake.unpack[0x0CF2] : w;
    for (int j = 0; j < h; j++) {
        std::memcpy(t.data.data() + static_cast<size_t>((y + j) * t.width + x) * static_cast<size_t>(t.cell),
                    static_cast<const unsigned char*>(pixels) + static_cast<size_t>(j * row) * static_cast<size_t>(t.cell),
                    static_cast<size_t>(w) * static_cast<size_t>(t.cell));
    }
    t.writes += w * h;
}
void FAKE_GLAPI fk_mipmap(Enum) { fake.mipmaps++; }
void FAKE_GLAPI fk_enable(Enum what) { fake.on[what] = true; }
void FAKE_GLAPI fk_disable(Enum what) { fake.on[what] = false; }
unsigned char FAKE_GLAPI fk_is_enabled(Enum what) { return fake.on[what] ? 1 : 0; }
void FAKE_GLAPI fk_depth_mask(unsigned char v) { fake.depth_mask = v; }
void FAKE_GLAPI fk_bind_framebuffer(Enum t, unsigned id) {
    if (t != 0x8CA8) fake.draw_fbo = id;
    if (t != 0x8CA9) fake.read_fbo = id;
}
Enum FAKE_GLAPI fk_status(Enum) { return 0x8CD5; }
void FAKE_GLAPI fk_viewport(int x, int y, int w, int h) {
    const int v[4] = {x, y, w, h};
    std::copy_n(v, 4, fake.viewport);
}
void FAKE_GLAPI fk_use_program(unsigned id) { fake.program = id; }
void FAKE_GLAPI fk_bind_array(unsigned id) { fake.array = id; }
void FAKE_GLAPI fk_uniform3fv(int, int count, const float* v) { fake.grids.assign(v, v + 3 * count); }
void FAKE_GLAPI fk_draw(Enum, int, int count) {
    CHECK(count == 3 && !fake.on[0x0B71] && !fake.on[0x0BE2] && !fake.on[0x0B44] && !fake.on[0x0C11] && fake.depth_mask == 0);
    Drawn d{fake.program, fake.draw_fbo, {}};
    std::copy_n(fake.viewport, 4, d.viewport);
    fake.draws.push_back(d);
}
void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    *out = 0;
    if (name == 0x821B) *out = 4;
    if (name == 0x821C) *out = 1;
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
    if (name == 0x84E0) *out = static_cast<int>(fake.active + 0x84C0);
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x8069) *out = static_cast<int>(fake.bound[fake.active]);
    if (name == 0x8919) *out = static_cast<int>(fake.samplers[fake.active]);
    if (name == 0x8CA6) *out = static_cast<int>(fake.draw_fbo);
    if (name == 0x8CAA) *out = static_cast<int>(fake.read_fbo);
    if (name == 0x88EF) *out = static_cast<int>(fake.unpack_buffer);
    if (name == 0x0BA2) std::copy_n(fake.viewport, 4, out);
    if (fake.unpack.count(name) != 0) *out = fake.unpack[name];
}
void FAKE_GLAPI fk_get_booleanv(Enum name, unsigned char* out) {
    std::fill_n(out, name == 0x0C23 ? 4 : 1, name == 0x0B72 ? fake.depth_mask : static_cast<unsigned char>(1));
}
unsigned FAKE_GLAPI fk_create(Enum) { return fake.next++; }
unsigned FAKE_GLAPI fk_create_program() { return fake.next++; }
void FAKE_GLAPI fk_get_iv(unsigned, Enum name, int* out) { *out = name == 0x8B81 || name == 0x8B82 ? 1 : 0; }
int FAKE_GLAPI fk_location(unsigned, const char* name) {
    return fake.locations.emplace(name, static_cast<int>(fake.locations.size()) + 1).first->second;
}
void FAKE_GLAPI fk_nothing() {}

template <typename F>
cx_gl_proc proc(F* f) {
    return reinterpret_cast<cx_gl_proc>(f);
}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> known = {
        {"glGenTextures", proc(&fk_gen)},
        {"glGenFramebuffers", proc(&fk_gen)},
        {"glGenVertexArrays", proc(&fk_gen)},
        {"glGenBuffers", proc(&fk_gen)},
        {"glActiveTexture", proc(&fk_active)},
        {"glBindTexture", proc(&fk_bind_texture)},
        {"glBindSampler", proc(&fk_bind_sampler)},
        {"glBindBuffer", proc(&fk_bind_buffer)},
        {"glPixelStorei", proc(&fk_pixel_store)},
        {"glTexImage2D", proc(&fk_image)},
        {"glTexSubImage2D", proc(&fk_sub_image)},
        {"glGenerateMipmap", proc(&fk_mipmap)},
        {"glEnable", proc(&fk_enable)},
        {"glDisable", proc(&fk_disable)},
        {"glIsEnabled", proc(&fk_is_enabled)},
        {"glDepthMask", proc(&fk_depth_mask)},
        {"glBindFramebuffer", proc(&fk_bind_framebuffer)},
        {"glCheckFramebufferStatus", proc(&fk_status)},
        {"glViewport", proc(&fk_viewport)},
        {"glUseProgram", proc(&fk_use_program)},
        {"glBindVertexArray", proc(&fk_bind_array)},
        {"glUniform3fv", proc(&fk_uniform3fv)},
        {"glDrawArrays", proc(&fk_draw)},
        {"glGetIntegerv", proc(&fk_get_integerv)},
        {"glGetBooleanv", proc(&fk_get_booleanv)},
        {"glCreateShader", proc(&fk_create)},
        {"glCreateProgram", proc(&fk_create_program)},
        {"glGetShaderiv", proc(&fk_get_iv)},
        {"glGetProgramiv", proc(&fk_get_iv)},
        {"glGetUniformLocation", proc(&fk_location)},
        {"glGetStringi", nullptr},
    };
    auto at = known.find(name);
    return at != known.end() ? at->second : proc(&fk_nothing);
}

// ---- noise --------------------------------------------------------------------------------------

uint64_t digest(const void* data, size_t size) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < size; i++) h = (h ^ static_cast<const unsigned char*>(data)[i]) * 0x100000001B3ULL;
    return h;
}

void test_noise() {
    constexpr int kSize = 32;
    std::vector<uint8_t> shape(kSize * kSize * kSize * 2);
    std::vector<uint8_t> detail(kSize * kSize * kSize);
    std::vector<float> curl(64 * 64 * 2);
    CHECK(mvi_noise_shape(kSize, shape.data()) == MVI_OK && mvi_noise_detail(kSize, detail.data()) == MVI_OK);
    CHECK(mvi_noise_curl(64, curl.data()) == MVI_OK);
    // Clouds must be the same on every machine: the Java engine's bytes (VolumeNoiseParityTest pins the same digests).
    CHECK(digest(shape.data(), shape.size()) == 0x00F269B1AEE281D0ULL);
    CHECK(digest(detail.data(), detail.size()) == 0xCDD8079257811169ULL);
    CHECK(digest(curl.data(), curl.size() * sizeof(float)) == 0xFBE123E45133592FULL);

    // Across the wrap the volume changes no faster than inside it, and every quarter of the range is used.
    for (int channel = 0; channel < 3; channel++) {
        const auto at = [&](int x, int y, int z) {
            const auto i = static_cast<size_t>((z * kSize + y) * kSize + x);
            return static_cast<int>(channel < 2 ? shape[i * 2 + static_cast<size_t>(channel)] : detail[i]);
        };
        int64_t seam = 0;
        int64_t inside = 0;
        std::array<int, 4> quarters{};
        for (int z = 0; z < kSize; z++) {
            for (int y = 0; y < kSize; y++) {
                seam += std::abs(at(kSize - 1, y, z) - at(0, y, z));
                inside += std::abs(at(kSize / 2 - 1, y, z) - at(kSize / 2, y, z));
                for (int x = 0; x < kSize; x++) quarters[static_cast<size_t>(at(x, y, z) / 64)]++;
            }
        }
        CHECK(2 * seam < 3 * inside);
        for (const int q : quarters) CHECK(q > kSize * kSize * kSize / 50);
    }
    float longest = 0;
    for (size_t i = 0; i < curl.size(); i += 2) longest = std::max(longest, std::hypot(curl[i], curl[i + 1]));
    CHECK(std::fabs(longest - 1.0F) < 1e-4F);

    CHECK(mvi_noise_shape(1, shape.data()) == MVI_ERR_ARG && mvi_noise_detail(257, detail.data()) == MVI_ERR_ARG);
    CHECK(mvi_noise_curl(64, nullptr) == MVI_ERR_ARG && std::strlen(mvi_last_error()) > 0);

    mvi_noise* noise = mvi_noise_create(8, 8, 16);
    mvi_noise_info info{};
    CHECK(noise != nullptr && mvi_noise_get(noise, &info) == MVI_OK);
    CHECK(info.shape != 0 && info.detail != 0 && info.curl != 0 && info.detail_mean > 0.2F && info.detail_mean < 0.8F);
    mvi_noise_destroy(noise);
}

// ---- streamed maps ------------------------------------------------------------------------------

constexpr int kW = 16, kH = 12;

float value(int64_t x, int64_t z) { return static_cast<float>(x * 1000 + z); }

int fill_and_upload(mvi_map* map, const mvi_fill* fills, int count) {
    int cells = 0;
    for (int i = 0; i < count; i++) {
        auto* a = static_cast<float*>(fills[i].data[0]);
        auto* b = static_cast<uint8_t*>(fills[i].data[1]);
        for (int j = 0; j < fills[i].height; j++) {
            for (int k = 0; k < fills[i].width; k++) {
                *a++ = value(fills[i].x + k, fills[i].z + j);
                *b++ = static_cast<uint8_t>(fills[i].x + k + 3 * (fills[i].z + j));
                cells++;
            }
        }
    }
    CHECK(mvi_map_upload(map) == MVI_OK);
    return cells;
}

int64_t floor_mod(int64_t v, int64_t n) { return (v % n + n) % n; }

void check_window(const uint32_t* textures, int64_t x0, int64_t z0) {
    const Texture& a = fake.textures[textures[0]];
    const Texture& b = fake.textures[textures[1]];
    int wrong = 0;
    for (int64_t z = z0; z < z0 + kH; z++) {
        for (int64_t x = x0; x < x0 + kW; x++) {
            const auto at = static_cast<size_t>(floor_mod(z, kH) * kW + floor_mod(x, kW));
            float v = 0;
            std::memcpy(&v, a.data.data() + at * 4, 4);
            if (v != value(x, z) || b.data[at] != static_cast<uint8_t>(x + 3 * z)) wrong++;
        }
    }
    CHECK(wrong == 0);
}

void host_bindings() {
    fake.active = 5;
    fake.bound[5] = 77;
    fake.unpack = {{0x0CF5, 4}, {0x0CF2, 9}, {0x0CF3, 2}, {0x0CF4, 3}, {0x806D, 5}, {0x806E, 6}};
    fake.unpack_buffer = 44;
}
void check_host_bindings() {
    CHECK(fake.active == 5 && fake.bound[5] == 77 && fake.unpack_buffer == 44);
    CHECK((fake.unpack == std::map<Enum, int>{{0x0CF5, 4}, {0x0CF2, 9}, {0x0CF3, 2}, {0x0CF4, 3}, {0x806D, 5}, {0x806E, 6}}));
}

void test_map() {
    host_bindings();
    const mvi_map_desc desc{kW, kH, 2, {MVI_R16F, MVI_R8}, 0, 0, 0};
    mvi_map* map = mvi_map_create(&desc);
    CHECK(map != nullptr && mvi_map_gpu_bytes(map) == kW * kH * 3);
    uint32_t textures[MVI_MAP_TEXTURES] = {};
    CHECK(mvi_map_textures(map, textures) == 2);
    CHECK(std::all_of(fake.textures[textures[0]].data.begin(), fake.textures[textures[0]].data.end(), [](unsigned char c) { return c == 0; }));

    mvi_fill fills[MVI_MAP_FILLS];
    const int64_t far = int64_t{1} << 40;
    const int64_t path[][2] = {{0, 0},   {3, 0},   {1, 0},  {1, 5},           {1, 1},          {4, -6},           {-1, 3},
                               {14, 14}, {40, 14}, {40, 14}, {far, -far + 5}, {far + 2, -far}, {far - 13, -far + 11}};
    int64_t x = 0;
    int64_t z = 0;
    bool first = true;
    for (const auto& to : path) {
        const int count = mvi_map_move(map, to[0], to[1], 0, fills);
        CHECK(count >= 0 && count <= MVI_MAP_FILLS);
        // Exactly the new cells, none twice.
        std::set<std::pair<int64_t, int64_t>> expected;
        for (int64_t j = to[1]; j < to[1] + kH; j++) {
            for (int64_t i = to[0]; i < to[0] + kW; i++) {
                const bool old = !first && i >= x && i < x + kW && j >= z && j < z + kH;
                const bool overlap = !first && std::abs(to[0] - x) < kW && std::abs(to[1] - z) < kH;
                if (!overlap || !old) expected.insert({i, j});
            }
        }
        std::set<std::pair<int64_t, int64_t>> asked;
        for (int f = 0; f < count; f++) {
            for (int64_t j = 0; j < fills[f].height; j++) {
                for (int64_t i = 0; i < fills[f].width; i++) asked.insert({fills[f].x + i, fills[f].z + j});
            }
        }
        CHECK(asked == expected);
        const int before = fake.textures[textures[0]].writes;
        const int cells = fill_and_upload(map, fills, count);
        CHECK(cells == static_cast<int>(expected.size()) && fake.textures[textures[0]].writes - before == cells);
        check_window(textures, to[0], to[1]);
        x = to[0];
        z = to[1];
        first = false;
    }
    // A host that never uploads has not moved: the next move asks for the same cells again.
    CHECK(mvi_map_move(map, x + 2, z, 0, fills) == 1);
    CHECK(mvi_map_move(map, x + 2, z, 0, fills) == 1 && fills[0].width == 2);
    fill_and_upload(map, fills, 1);
    check_window(textures, x + 2, z);
    CHECK(mvi_map_move(map, x + 2, z, 1, fills) == 1 && fills[0].width == kW && fills[0].height == kH);  // another field
    fill_and_upload(map, fills, 1);
    check_host_bindings();
    CHECK(mvi_map_tiles(map, 0, 0, 1, nullptr, 0) == MVI_ERR_ARG);
    CHECK(mvi_map_move(map, int64_t{1} << 62, 0, 0, fills) == MVI_ERR_ARG);
    mvi_map_destroy(map);

    const mvi_map_desc still{4, 1, 1, {MVI_RGB16F}, 0, 1, 0};
    map = mvi_map_create(&still);
    CHECK(mvi_map_move(map, 1, 0, 0, fills) == MVI_ERR_ARG && mvi_map_move(map, 0, 0, 1, fills) == 1);
    CHECK(mvi_map_upload(map) == MVI_OK);
    mvi_map_destroy(map);

    const mvi_map_desc uneven{10, 9, 1, {MVI_R8}, 3, 0, 0};
    const mvi_map_desc unknown{10, 9, 1, {17}, 0, 0, 0};
    CHECK(mvi_map_create(nullptr) == nullptr && mvi_map_create(&uneven) == nullptr && mvi_map_create(&unknown) == nullptr);
}

void test_tiles() {
    constexpr int kTile = 4, kSide = 5;
    const mvi_map_desc desc{kTile * kSide, kTile * kSide, 1, {MVI_R16F}, kTile, 0, 0};
    mvi_map* map = mvi_map_create(&desc);
    uint32_t textures[MVI_MAP_TEXTURES] = {};
    mvi_map_textures(map, textures);
    const Texture& t = fake.textures[textures[0]];
    const auto at = [&](int64_t tx, int64_t tz) {  // a tile's first cell
        float v = 0;
        std::memcpy(&v, t.data.data() + static_cast<size_t>(floor_mod(tz, kSide) * kTile * t.width + floor_mod(tx, kSide) * kTile) * 4, 4);
        return v;
    };
    const auto put = [&](int64_t tx, int64_t tz) {
        mvi_fill f{};
        CHECK(mvi_map_tile(map, tx, tz, &f) == MVI_OK && f.width == kTile && f.x == tx * kTile && f.z == tz * kTile);
        std::fill_n(static_cast<float*>(f.data[0]), kTile * kTile, value(tx, tz) + 1);
        CHECK(mvi_map_upload(map) == MVI_OK);
    };
    std::vector<int64_t> want(3 * 25);
    CHECK(mvi_map_tiles(map, 0, 0, 2, want.data(), 25) == 25 && want[0] == -2 && want[1] == -2 && want[2] == 0 && want[3] == -1);
    CHECK(mvi_map_tiles(map, 0, 0, 3, want.data(), 25) == MVI_ERR_ARG);  // more than the map has room for
    for (int i = 0; i < 25; i++) {
        if (i != 7) put(want[static_cast<size_t>(3 * i)], want[static_cast<size_t>(3 * i + 1)]);
    }
    CHECK(mvi_map_tiles(map, 0, 0, 2, want.data(), 25) == 1 && want[0] == 0 && want[1] == -1 && want[2] == 0);
    CHECK(at(2, 2) == value(2, 2) + 1 && at(-2, 1) == value(-2, 1) + 1);
    // One step on: a new column of tiles, whose places the old one's tiles still hold.
    CHECK(mvi_map_tiles(map, 1, 0, 2, want.data(), 25) == 6 && want[0] == 3 && want[1] == -2 && want[2] == 1);
    CHECK(at(3, -2) == value(-2, -2) + 1);
    CHECK(mvi_map_tile_missing(map, 3, -2) == MVI_OK && at(3, -2) == 0);
    CHECK(mvi_map_tile_missing(map, 2, 2) == MVI_OK && at(2, 2) == value(2, 2) + 1);  // held: not missing
    put(3, -1);
    CHECK(mvi_map_tiles(map, 1, 0, 2, want.data(), 25) == 5 && want[2] == 0);
    CHECK(mvi_map_clear_tiles(map) == MVI_OK && at(3, -1) == 0 && at(2, 2) == 0);
    CHECK(mvi_map_tiles(map, 1, 0, 2, want.data(), 25) == 25);
    check_host_bindings();
    mvi_map_destroy(map);
}

// ---- column caches ------------------------------------------------------------------------------

constexpr int kTexels = 64;

mvi_columns_desc columns_desc() {
    static const char* const modules[] = {"void volColumn() {}", "void volColumn() {}"};
    static const mvi_column_target targets[] = {{0, MVI_RGBA16F, 0, 27}, {0, MVI_RGBA16F, 4, 28}, {1, MVI_R8, 0, -1}};
    static const mvi_column_grid grids[] = {{4.0F, 16, 1}, {12.0F, 16, 4}};
    return {"vert", "#version 330 core\n// @volume-module\n", modules, targets, grids, 2, 3, 2, kTexels};
}

void test_columns() {
    host_bindings();
    const mvi_columns_desc desc = columns_desc();
    mvi_columns* c = mvi_columns_create(&desc);
    CHECK(c != nullptr);
    CHECK(mvi_columns_gpu_bytes(c) == int64_t{2 * kTexels * kTexels} * (8 + 8 + 1) + int64_t{2 * kTexels * kTexels} * 8 / 3);
    uint32_t programs[2] = {};
    uint32_t textures[3] = {};
    CHECK(mvi_columns_programs(c, programs, 2) == 2 && mvi_columns_textures(c, textures, 3) == 3);
    CHECK(mvi_columns_textures(c, textures, 2) == MVI_ERR_ARG);
    CHECK(fake.textures[textures[0]].width == 2 * kTexels && fake.textures[textures[0]].height == kTexels);
    CHECK(mvi_columns_draw(c) == MVI_ERR_STATE);
    check_host_bindings();

    // What the host has set, and expects back.
    fake.program = 7;
    fake.array = 8;
    fake.draw_fbo = 11;
    fake.read_fbo = 12;
    fake.depth_mask = 1;
    fake.on = {{0x0B71, true}, {0x0BE2, true}, {0x0B44, false}, {0x0C11, true}};
    fake.bound[27] = 70;
    fake.samplers[28] = 71;
    const int viewport[4] = {5, 6, 70, 80};
    std::copy_n(viewport, 4, fake.viewport);

    const auto frame = [&](int64_t origin_x, float x, float z) {
        const int64_t origin[3] = {origin_x, 0, 0};
        float corners[4] = {};
        const int due = mvi_columns_place(c, origin, x, z, corners);
        for (size_t i = 0; i < 4; i++) {
            const float texel = i < 2 ? 4.0F : 12.0F;
            const float v = i % 2 == 0 ? x : z;
            CHECK(corners[i] == std::floor((v - kTexels * texel / 2) / (16 * texel)) * (16 * texel));
        }
        fake.draws.clear();
        fake.mipmaps = 0;
        CHECK(mvi_columns_draw(c) == MVI_OK && fake.mipmaps == 1 && fake.draws.size() == 2);
        const int width = (due & 2) != 0 ? 2 * kTexels : kTexels;
        for (size_t p = 0; p < fake.draws.size(); p++) {
            const Drawn& d = fake.draws[p];
            CHECK(d.program == programs[p] && d.framebuffer != 11);
            CHECK(d.viewport[0] == 0 && d.viewport[2] == width && d.viewport[3] == kTexels);
        }
        CHECK(fake.grids[0] == corners[0] && fake.grids[2] == 4.0F && fake.grids[4] == corners[3] && fake.grids[5] == 12.0F);
        CHECK(fake.program == 7 && fake.array == 8 && fake.draw_fbo == 11 && fake.read_fbo == 12 && fake.depth_mask == 1);
        CHECK(fake.on[0x0B71] && fake.on[0x0BE2] && !fake.on[0x0B44] && fake.on[0x0C11]);
        CHECK(fake.bound[27] == 70 && fake.bound[28] == 0 && fake.samplers[28] == 71 && fake.active == 5);
        CHECK(std::equal(viewport, viewport + 4, fake.viewport));
        return due;
    };
    CHECK(frame(0, 10, 10) == 3);  // the far grid: at first,
    CHECK(frame(0, 11, 10) == 1);
    CHECK(frame(0, 12, 10) == 1);
    CHECK(frame(0, 13, 10) == 1);
    CHECK(frame(0, 14, 10) == 3);  // every fourth frame,
    CHECK(frame(0, 15, 10) == 1);
    CHECK(frame(0, -1, 10) == 3);  // when its corner moves,
    CHECK(frame(0, -1, 10) == 1);
    CHECK(frame(0, -1, 10) == 3);
    // and when the origin steps: the same corner is then 64 blocks further on.
    CHECK(frame(64, -1, 10) == 3);
    CHECK(frame(64, -1, 10) == 1);

    const int64_t origin[3] = {};
    float corners[4];
    CHECK(mvi_columns_place(c, origin, std::nanf(""), 0, corners) == MVI_ERR_ARG);
    mvi_columns_destroy(c);

    mvi_columns_desc bad = columns_desc();
    bad.frag = "#version 330 core\n";
    CHECK(mvi_columns_create(&bad) == nullptr && std::strstr(mvi_last_error(), "@volume-module") != nullptr);
    bad = columns_desc();
    const mvi_column_target unread[] = {{0, MVI_RGBA16F, 4, -1}, {1, MVI_R8, 0, -1}};
    bad.targets = unread;
    bad.target_count = 2;
    CHECK(mvi_columns_create(&bad) == nullptr);
    bad.target_count = 1;  // the second pass has none
    CHECK(mvi_columns_create(&bad) == nullptr && mvi_columns_create(nullptr) == nullptr);
}

}  // namespace

int main() {
    CHECK(mvi_abi_version() == MVI_ABI_VERSION);
    const mvi_map_desc desc{4, 4, 1, {MVI_R8}, 0, 0, 0};
    CHECK(mvi_map_create(&desc) == nullptr);  // no GL yet
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    test_noise();
    test_map();
    test_tiles();
    test_columns();
    if (failures == 0) std::puts("volume_inputs: ok");
    return failures == 0 ? 0 : 1;
}
