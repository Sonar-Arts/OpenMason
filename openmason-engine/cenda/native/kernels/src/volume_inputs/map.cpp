// Streamed wrap-around maps (mason/volume_inputs.h, 2), and what the volume inputs share.

#include "inputs.hpp"

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <vector>

namespace mason::volume_inputs {

const Format* format_of(int32_t format) {
    static constexpr Format kFormats[] = {
        {gl::R8, gl::RED, gl::UNSIGNED_BYTE, 1, 1},      {gl::RGBA8, gl::RGBA, gl::UNSIGNED_BYTE, 4, 4},
        {gl::R16F, gl::RED, gl::FLOAT, 4, 2},            {gl::RG16F, gl::RG, gl::FLOAT, 8, 4},
        {gl::RGB16F, gl::RGB, gl::FLOAT, 12, 6},         {gl::RGBA16F, gl::RGBA, gl::FLOAT, 16, 8},
    };
    return format >= MVI_R8 && format <= MVI_RGBA16F ? &kFormats[format] : nullptr;
}

int32_t fail(int32_t code, const std::string& why) {
    cenda::render::set_error(why);
    return code;
}

namespace {
constexpr std::array<gl::GLenum, 4> kUnpack = {gl::UNPACK_ALIGNMENT, gl::UNPACK_ROW_LENGTH, gl::UNPACK_SKIP_ROWS,
                                               gl::UNPACK_SKIP_PIXELS};
}

TextureScope::TextureScope(gl::GLenum target) : target_(target) {
    const gl::Api& g = gl::api();
    g.glGetIntegerv(target == gl::TEXTURE_3D ? gl::TEXTURE_BINDING_3D : gl::TEXTURE_BINDING_2D, &texture_);
    g.glGetIntegerv(gl::PIXEL_UNPACK_BUFFER_BINDING, &unpack_buffer_);
    if (unpack_buffer_ != 0) g.glBindBuffer(gl::PIXEL_UNPACK_BUFFER, 0);
    for (size_t i = 0; i < kUnpack.size(); i++) {
        g.glGetIntegerv(kUnpack[i], &unpack_[i]);
        g.glPixelStorei(kUnpack[i], i == 0 ? 1 : 0);
    }
}

TextureScope::~TextureScope() {
    const gl::Api& g = gl::api();
    for (size_t i = 0; i < kUnpack.size(); i++) g.glPixelStorei(kUnpack[i], unpack_[i]);
    if (unpack_buffer_ != 0) g.glBindBuffer(gl::PIXEL_UNPACK_BUFFER, static_cast<gl::GLuint>(unpack_buffer_));
    g.glBindTexture(target_, static_cast<gl::GLuint>(texture_));
}

}  // namespace mason::volume_inputs

using namespace mason::volume_inputs;

namespace {

constexpr int32_t kMaxSize = 8192;
constexpr int64_t kFarthest = int64_t{1} << 60;  // cells or tiles: sums stay in range

struct Rect {
    int64_t x, z;
    int32_t width, height;
};

struct Place {
    int64_t x = 0, z = 0;
    bool held = false;
};

int32_t wrap(int64_t v, int32_t n) {
    const auto r = static_cast<int32_t>(v % n);
    return r < 0 ? r + n : r;
}

bool in_range(int64_t x, int64_t z) { return std::max(std::abs(x), std::abs(z)) <= kFarthest; }

// What a window at (x, z) covers and the one at (from_x, from_z) does not: the new columns over the whole
// height, then the new rows of the columns both have.
void exposed(int64_t from_x, int64_t from_z, int64_t x, int64_t z, int32_t w, int32_t h, std::vector<Rect>& out) {
    const int64_t dx = x - from_x;
    const int64_t dz = z - from_z;
    if (std::abs(dx) >= w || std::abs(dz) >= h) {
        out.push_back({x, z, w, h});
        return;
    }
    const auto columns = static_cast<int32_t>(std::abs(dx));
    const auto rows = static_cast<int32_t>(std::abs(dz));
    if (columns != 0) out.push_back({dx > 0 ? from_x + w : x, z, columns, h});
    if (rows != 0) out.push_back({std::max(from_x, x), dz > 0 ? from_z + h : z, w - columns, rows});
}

}  // namespace

struct mvi_map {
    mvi_map_desc desc{};
    std::array<const Format*, MVI_MAP_TEXTURES> formats{};
    std::array<gl::GLuint, MVI_MAP_TEXTURES> textures{};
    int64_t gpu_bytes = 0;

    bool placed = false;  // the window holds cells
    int64_t x = 0, z = 0;
    std::vector<Place> places;  // of the tiles, row by row

    // Handed out, not uploaded.
    std::vector<Rect> pending;
    std::array<std::vector<float>, MVI_MAP_TEXTURES> staging;  // floats for their alignment
    int64_t next_x = 0, next_z = 0;
    Place* pending_tile = nullptr;

    [[nodiscard]] int32_t tiles_x() const { return desc.width / desc.tile; }
    [[nodiscard]] int32_t tiles_z() const { return desc.height / desc.tile; }
    [[nodiscard]] size_t place_of(int64_t tx, int64_t tz) const {
        return static_cast<size_t>(wrap(tz, tiles_z())) * static_cast<size_t>(tiles_x()) + static_cast<size_t>(wrap(tx, tiles_x()));
    }

    void hand_out(mvi_fill* out) {
        size_t cells = 0;
        for (const Rect& r : pending) cells += static_cast<size_t>(r.width) * static_cast<size_t>(r.height);
        for (int i = 0; i < desc.texture_count; i++) {
            const auto t = static_cast<size_t>(i);
            staging[t].resize((cells * static_cast<size_t>(formats[t]->cell_bytes) + sizeof(float) - 1) / sizeof(float));
        }
        size_t first = 0;
        for (const Rect& r : pending) {
            *out = {r.x, r.z, r.width, r.height, {}};
            for (int i = 0; i < desc.texture_count; i++) out->data[i] = cell(static_cast<size_t>(i), first);
            first += static_cast<size_t>(r.width) * static_cast<size_t>(r.height);
            out++;
        }
    }

    [[nodiscard]] std::byte* cell(size_t texture, size_t index) {
        return reinterpret_cast<std::byte*>(staging[texture].data()) + index * static_cast<size_t>(formats[texture]->cell_bytes);
    }

    // The pending rectangles, each split where it crosses the textures' edges.
    void write() {
        const gl::Api& g = gl::api();
        const TextureScope scope(gl::TEXTURE_2D);
        for (int i = 0; i < desc.texture_count; i++) {
            const auto t = static_cast<size_t>(i);
            g.glBindTexture(gl::TEXTURE_2D, textures[t]);
            size_t first = 0;
            for (const Rect& r : pending) {
                const int32_t tx = wrap(r.x, desc.width);
                const int32_t tz = wrap(r.z, desc.height);
                const int32_t w = std::min(r.width, desc.width - tx);
                const int32_t h = std::min(r.height, desc.height - tz);
                g.glPixelStorei(gl::UNPACK_ROW_LENGTH, r.width);
                const auto piece = [&](int32_t from_x, int32_t from_z, int32_t to_x, int32_t to_z, int32_t pw, int32_t ph) {
                    if (pw <= 0 || ph <= 0) return;
                    const size_t at = first + static_cast<size_t>(from_z) * static_cast<size_t>(r.width) + static_cast<size_t>(from_x);
                    g.glTexSubImage2D(gl::TEXTURE_2D, 0, to_x, to_z, pw, ph, formats[t]->layout, formats[t]->type, cell(t, at));
                };
                piece(0, 0, tx, tz, w, h);
                piece(0, h, tx, 0, w, r.height - h);
                piece(w, 0, 0, tz, r.width - w, h);
                piece(w, h, 0, 0, r.width - w, r.height - h);
                first += static_cast<size_t>(r.width) * static_cast<size_t>(r.height);
            }
        }
    }

    void clear(Place& place) {
        const auto at = static_cast<int64_t>(&place - places.data());
        pending.assign(1, {at % tiles_x() * desc.tile, at / tiles_x() * desc.tile, desc.tile, desc.tile});
        std::array<mvi_fill, MVI_MAP_FILLS> unused{};
        hand_out(unused.data());
        for (int i = 0; i < desc.texture_count; i++) std::fill(staging[static_cast<size_t>(i)].begin(), staging[static_cast<size_t>(i)].end(), 0.0F);
        write();
        pending.clear();
        pending_tile = nullptr;
        place.held = false;
    }
};

namespace {

template <typename F>
int32_t guarded(const mvi_map* map, F&& f) {
    try {
        cenda::render::clear_error();
        if (map == nullptr) return fail(MVI_ERR_ARG, "null map");
        return f();
    } catch (const std::exception& e) {
        return fail(MVI_ERR_STATE, e.what());
    }
}

// Null when the map has tiles and these may be asked about.
const char* tile_problem(const mvi_map& map, int64_t x, int64_t z) {
    if (map.desc.tile == 0) return "the map has no tiles";
    return in_range(x, z) ? nullptr : "a tile is too far out";
}

}  // namespace

extern "C" {

int32_t mvi_abi_version(void) { return MVI_ABI_VERSION; }
const char* mvi_last_error(void) { return cenda::render::last_error(); }

mvi_map* mvi_map_create(const mvi_map_desc* desc) {
    try {
        cenda::render::clear_error();
        if (desc == nullptr || desc->width < 1 || desc->height < 1 || std::max(desc->width, desc->height) > kMaxSize
            || desc->texture_count < 1 || desc->texture_count > MVI_MAP_TEXTURES) {
            fail(MVI_ERR_ARG, "a map needs 1 .. 8192 cells a side and 1 .. 4 textures");
            return nullptr;
        }
        if (desc->tile < 0 || (desc->tile > 0 && (desc->width % desc->tile != 0 || desc->height % desc->tile != 0))) {
            fail(MVI_ERR_ARG, "a map's tiles must divide it");
            return nullptr;
        }
        auto map = std::make_unique<mvi_map>();
        map->desc = *desc;
        for (int i = 0; i < desc->texture_count; i++) {
            const auto t = static_cast<size_t>(i);
            map->formats[t] = format_of(desc->formats[i]);
            if (map->formats[t] == nullptr) {
                fail(MVI_ERR_ARG, "unknown map format");
                return nullptr;
            }
        }
        if (desc->tile > 0) map->places.resize(static_cast<size_t>(map->tiles_x()) * static_cast<size_t>(map->tiles_z()));
        if (!cenda::render::require_gl()) return nullptr;

        const mason::StateGuard guard("streamed map create");
        const gl::Api& g = gl::api();
        const TextureScope scope(gl::TEXTURE_2D);
        const auto cells = static_cast<size_t>(desc->width) * static_cast<size_t>(desc->height);
        const std::vector<std::byte> zeros(cells * 16);
        const gl::GLenum edge = desc->clamp != 0 ? gl::CLAMP_TO_EDGE : gl::REPEAT;
        g.glGenTextures(desc->texture_count, map->textures.data());
        for (int i = 0; i < desc->texture_count; i++) {
            const Format& f = *map->formats[static_cast<size_t>(i)];
            g.glBindTexture(gl::TEXTURE_2D, map->textures[static_cast<size_t>(i)]);
            g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(f.internal), desc->width, desc->height, 0, f.layout,
                           f.type, zeros.data());
            g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR));
            g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
            g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(edge));
            g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(edge));
            map->gpu_bytes += static_cast<int64_t>(cells) * f.texel_bytes;
        }
        return map.release();
    } catch (const std::exception& e) {
        fail(MVI_ERR_STATE, e.what());
        return nullptr;
    }
}

void mvi_map_destroy(mvi_map* map) {
    if (map == nullptr) return;
    if (gl::loaded()) gl::api().glDeleteTextures(map->desc.texture_count, map->textures.data());
    delete map;
}

int32_t mvi_map_textures(const mvi_map* map, uint32_t out[MVI_MAP_TEXTURES]) {
    if (map == nullptr || out == nullptr) return fail(MVI_ERR_ARG, "null map");
    std::copy(map->textures.begin(), map->textures.end(), out);
    return map->desc.texture_count;
}

int64_t mvi_map_gpu_bytes(const mvi_map* map) { return map != nullptr ? map->gpu_bytes : 0; }

int32_t mvi_map_move(mvi_map* map, int64_t x, int64_t z, int32_t refill, mvi_fill out[MVI_MAP_FILLS]) {
    return guarded(map, [&] {
        if (out == nullptr || !in_range(x, z)) return fail(MVI_ERR_ARG, "a map cannot move there");
        if (map->desc.tile > 0) return fail(MVI_ERR_STATE, "the map is filled by tiles");
        if (map->desc.clamp != 0 && (x != 0 || z != 0)) return fail(MVI_ERR_ARG, "a clamped map does not move");
        map->pending.clear();
        map->pending_tile = nullptr;
        if (!map->placed || refill != 0) {
            map->pending.push_back({x, z, map->desc.width, map->desc.height});
        } else {
            exposed(map->x, map->z, x, z, map->desc.width, map->desc.height, map->pending);
        }
        map->next_x = x;
        map->next_z = z;
        map->hand_out(out);
        return static_cast<int32_t>(map->pending.size());
    });
}

int32_t mvi_map_tiles(const mvi_map* map, int64_t x, int64_t z, int32_t radius, int64_t* out, int32_t capacity) {
    return guarded(map, [&] {
        if (const char* problem = tile_problem(*map, x, z); problem != nullptr) return fail(MVI_ERR_ARG, problem);
        if (radius < 0 || radius > (std::min(map->tiles_x(), map->tiles_z()) - 1) / 2) {
            return fail(MVI_ERR_ARG, "the map has no room for tiles that far around");
        }
        int32_t n = 0;
        for (int64_t tz = z - radius; tz <= z + radius; tz++) {
            for (int64_t tx = x - radius; tx <= x + radius; tx++) {
                const Place& p = map->places[map->place_of(tx, tz)];
                if (p.held && p.x == tx && p.z == tz) continue;
                if (out == nullptr || n >= capacity) return fail(MVI_ERR_ARG, "no room for the tiles");
                out[3 * n] = tx;
                out[3 * n + 1] = tz;
                out[3 * n + 2] = p.held ? 1 : 0;
                n++;
            }
        }
        return n;
    });
}

int32_t mvi_map_tile(mvi_map* map, int64_t x, int64_t z, mvi_fill* out) {
    return guarded(map, [&] {
        if (const char* problem = tile_problem(*map, x, z); problem != nullptr) return fail(MVI_ERR_ARG, problem);
        if (out == nullptr) return fail(MVI_ERR_ARG, "null fill");
        if (!in_range(x * map->desc.tile, z * map->desc.tile)) return fail(MVI_ERR_ARG, "a tile is too far out");
        map->pending.assign(1, {x * map->desc.tile, z * map->desc.tile, map->desc.tile, map->desc.tile});
        map->pending_tile = &map->places[map->place_of(x, z)];
        map->next_x = x;
        map->next_z = z;
        map->hand_out(out);
        return static_cast<int32_t>(MVI_OK);
    });
}

int32_t mvi_map_tile_missing(mvi_map* map, int64_t x, int64_t z) {
    return guarded(map, [&] {
        if (const char* problem = tile_problem(*map, x, z); problem != nullptr) return fail(MVI_ERR_ARG, problem);
        Place& p = map->places[map->place_of(x, z)];
        if (p.held && (p.x != x || p.z != z)) {
            const mason::StateGuard guard("streamed map clear");
            map->clear(p);
        }
        return static_cast<int32_t>(MVI_OK);
    });
}

int32_t mvi_map_clear_tiles(mvi_map* map) {
    return guarded(map, [&] {
        const mason::StateGuard guard("streamed map clear");
        for (Place& p : map->places) {
            if (p.held) map->clear(p);
        }
        return static_cast<int32_t>(MVI_OK);
    });
}

int32_t mvi_map_upload(mvi_map* map) {
    return guarded(map, [&] {
        const mason::StateGuard guard("streamed map upload");
        if (!map->pending.empty()) map->write();
        if (map->pending_tile != nullptr) {
            *map->pending_tile = {map->next_x, map->next_z, true};
        } else if (map->desc.tile == 0 && (map->placed || !map->pending.empty())) {
            map->x = map->next_x;
            map->z = map->next_z;
            map->placed = true;
        }
        map->pending.clear();
        map->pending_tile = nullptr;
        return static_cast<int32_t>(MVI_OK);
    });
}

}  // extern "C"
