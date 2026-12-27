// Tile arrays (mason/tile_array.h): images to layers, and the table of faces.

#include "tile_array.hpp"

#include <omformat/image.hpp>

#include <cstring>
#include <exception>
#include <new>
#include <span>
#include <utility>

namespace mason::tile_array {

namespace {
thread_local std::string t_error;
}

int32_t fail(int32_t code, const std::string& why) {
    t_error = why;
    return code;
}

namespace {

template <typename F>
int32_t guarded(F&& f) {
    try {
        return f();
    } catch (const std::exception& e) {  // only memory runs out in here
        return fail(MTA_ERR_MEMORY, e.what());
    }
}

int32_t add_image(mta_tiles& t, const uint8_t* rgba, int32_t width, int32_t height) {
    Fill& fill = *t.fill;
    const size_t at = fill.images.size();
    fill.images.resize(at + t.tile_bytes);
    uint8_t* to = fill.images.data() + at;
    const int64_t twice = 2 * int64_t{t.tile};
    for (int64_t y = 0; y < t.tile; y++) {
        const uint8_t* row = rgba + (2 * y + 1) * height / twice * width * 4;
        for (int64_t x = 0; x < t.tile; x++, to += 4) std::memcpy(to, row + (2 * x + 1) * width / twice * 4, 4);
    }
    return fill.image_count++;
}

uint64_t content_hash(const uint8_t* data, size_t size) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < size; i++) h = (h ^ data[i]) * 0x100000001B3ULL;
    return h;
}

int32_t add_layer(mta_tiles& t, int32_t image, bool unique) {
    Fill& fill = *t.fill;
    const uint8_t* pixels = fill.images.data() + static_cast<size_t>(image) * t.tile_bytes;
    std::vector<int32_t>* same = unique ? nullptr : &fill.by_content[content_hash(pixels, t.tile_bytes)];
    if (same != nullptr) {
        for (const int32_t layer : *same) {
            if (std::memcmp(fill.layers.data() + static_cast<size_t>(layer) * t.tile_bytes, pixels, t.tile_bytes) == 0) {
                return layer;
            }
        }
    }
    if (fill.layer_count == MTA_MAX_LAYERS) return fail(MTA_ERR_FULL, "too many layers");
    fill.layers.insert(fill.layers.end(), pixels, pixels + t.tile_bytes);
    if (same != nullptr) same->push_back(fill.layer_count);
    return fill.layer_count++;
}

Faces& faces_of(Fill& fill, int32_t block, const char* state) {
    const auto id = static_cast<size_t>(block);
    if (fill.blocks.size() <= id) fill.blocks.resize(id + 1);
    if (fill.blocks[id] == nullptr) fill.blocks[id] = std::make_unique<Block>();
    return state == nullptr ? fill.blocks[id]->own : fill.blocks[id]->states[state];
}

bool moved(const Table& before, const Table& now) {
    for (size_t id = 0; id < before.size(); id++) {
        if (before[id] != nullptr && (id >= now.size() || now[id] == nullptr || *before[id] != *now[id])) return true;
    }
    return false;
}

const Block* block_of(const mta_tiles* t, int32_t block) {
    const Table* table = t == nullptr ? nullptr : t->table.load(std::memory_order_acquire);
    if (table == nullptr || block < 0 || static_cast<size_t>(block) >= table->size()) return nullptr;
    return (*table)[static_cast<size_t>(block)].get();
}

const Faces* state_of(const Block& block, const char* state) {
    if (state == nullptr || block.states.empty()) return nullptr;
    const auto at = block.states.find(std::string_view(state));
    return at == block.states.end() ? nullptr : &at->second;
}

int32_t side(const Block& block, const Faces* state, int32_t face) {
    if (face < 0 || face >= 6) return 0;
    const auto f = static_cast<size_t>(face);
    if (state != nullptr && state->sides[f] >= 0) return state->sides[f];
    return block.own.sides[f] >= 0 ? block.own.sides[f] : 0;
}

bool filling(const mta_tiles* t) { return t != nullptr && t->fill != nullptr; }

int32_t no_fill() { return fail(MTA_ERR_ARG, "no fill has begun"); }

}  // namespace

}  // namespace mason::tile_array

using namespace mason::tile_array;

extern "C" {

int32_t mta_abi_version(void) { return MTA_ABI_VERSION; }
const char* mta_last_error(void) { return t_error.c_str(); }

mta_tiles* mta_create(int32_t tile_size) {
    if (tile_size < 1 || tile_size > MTA_MAX_TILE) {
        fail(MTA_ERR_ARG, "tile size out of range");
        return nullptr;
    }
    auto* made = new (std::nothrow) mta_tiles;
    if (made == nullptr) {
        fail(MTA_ERR_MEMORY, "out of memory");
        return nullptr;
    }
    made->tile = tile_size;
    made->tile_bytes = static_cast<size_t>(tile_size) * static_cast<size_t>(tile_size) * 4;
    return made;
}

void mta_destroy(mta_tiles* tiles) {
    if (tiles == nullptr) return;
    tiles->texture.destroy();
    delete tiles;
}

int32_t mta_begin(mta_tiles* tiles) {
    if (tiles == nullptr) return fail(MTA_ERR_ARG, "null tiles");
    return guarded([&] {
        tiles->fill = std::make_unique<Fill>();
        return static_cast<int32_t>(MTA_OK);
    });
}

int32_t mta_image(mta_tiles* tiles, const uint8_t* bytes, int64_t size) {
    if (!filling(tiles)) return no_fill();
    if (size < 0 || (bytes == nullptr && size > 0)) return fail(MTA_ERR_ARG, "null image");
    return guarded([&] {
        cenda::omformat::RgbaImage image;
        if (!cenda::omformat::decode_image({reinterpret_cast<const std::byte*>(bytes), static_cast<size_t>(size)}, image)) {
            return fail(MTA_ERR_IMAGE, "not a PNG or JPEG image, or a broken one");
        }
        return add_image(*tiles, image.pixels.data(), image.width, image.height);
    });
}

int32_t mta_image_rgba(mta_tiles* tiles, const uint8_t* rgba, int32_t width, int32_t height) {
    if (!filling(tiles)) return no_fill();
    if (rgba == nullptr || width < 1 || height < 1) return fail(MTA_ERR_ARG, "an image without pixels");
    return guarded([&] { return add_image(*tiles, rgba, width, height); });
}

int32_t mta_layer(mta_tiles* tiles, int32_t image, uint32_t flags) {
    if (!filling(tiles)) return no_fill();
    if (image < 0 || image >= tiles->fill->image_count) return fail(MTA_ERR_ARG, "no such image in this fill");
    return guarded([&] { return add_layer(*tiles, image, (flags & MTA_UNIQUE) != 0); });
}

int32_t mta_faces(mta_tiles* tiles, int32_t block, const char* state, const int32_t layers[6]) {
    if (!filling(tiles)) return no_fill();
    if (block < 0 || block > MTA_MAX_BLOCK || layers == nullptr) return fail(MTA_ERR_ARG, "block out of range");
    for (int f = 0; f < 6; f++) {
        if (layers[f] >= tiles->fill->layer_count) return fail(MTA_ERR_ARG, "no such layer in this fill");
    }
    return guarded([&] {
        Faces& faces = faces_of(*tiles->fill, block, state);
        for (size_t f = 0; f < 6; f++) faces.sides[f] = layers[f] < 0 ? -1 : layers[f];
        return static_cast<int32_t>(MTA_OK);
    });
}

int32_t mta_authored(mta_tiles* tiles, int32_t block, const char* state, const int32_t* faces, const int32_t* layers,
                     int32_t count) {
    if (!filling(tiles)) return no_fill();
    if (block < 0 || block > MTA_MAX_BLOCK) return fail(MTA_ERR_ARG, "block out of range");
    if (count < 0 || (count > 0 && (faces == nullptr || layers == nullptr))) return fail(MTA_ERR_ARG, "null faces");
    for (int32_t i = 0; i < count; i++) {
        if (layers[i] < 0 || layers[i] >= tiles->fill->layer_count) return fail(MTA_ERR_ARG, "no such layer in this fill");
    }
    return guarded([&] {
        Faces& to = faces_of(*tiles->fill, block, state);
        for (int32_t i = 0; i < count; i++) to.authored[faces[i]] = layers[i];
        return static_cast<int32_t>(MTA_OK);
    });
}

int32_t mta_commit(mta_tiles* tiles, uint32_t flags) {
    if (!filling(tiles)) return no_fill();
    return guarded([&] {
        Fill& fill = *tiles->fill;
        if (fill.layer_count == 0) return fail(MTA_ERR_ARG, "a fill without layers");
        auto table = std::make_unique<Table>();
        table->reserve(fill.blocks.size());
        for (std::unique_ptr<Block>& block : fill.blocks) table->push_back(std::move(block));
        tiles->tables.reserve(tiles->tables.size() + 1);  // nothing after the upload may fail
        if ((flags & MTA_NO_TEXTURE) == 0) {
            const int32_t status = tiles->texture.upload(fill.layers, fill.layer_count, tiles->tile);
            if (status != MTA_OK) {
                tiles->fill.reset();
                return status;
            }
            tiles->uploaded = true;
        }
        const Table* before = tiles->table.load(std::memory_order_relaxed);
        const int32_t changed = before != nullptr && moved(*before, *table) ? 1 : 0;
        tiles->layers = std::move(fill.layers);
        tiles->layer_count = fill.layer_count;
        tiles->table.store(table.get(), std::memory_order_release);
        tiles->tables.push_back(std::move(table));
        tiles->fill.reset();
        return changed;
    });
}

int32_t mta_layer_of(const mta_tiles* tiles, int32_t block, const char* state, int32_t face) {
    const Block* of = block_of(tiles, block);
    return of == nullptr ? 0 : side(*of, state_of(*of, state), face);
}

int32_t mta_layer_of_authored(const mta_tiles* tiles, int32_t block, const char* state, int32_t authored, int32_t face) {
    const Block* of = block_of(tiles, block);
    if (of == nullptr) return 0;
    const Faces* in_state = state_of(*of, state);
    const Faces& ids = in_state != nullptr && !in_state->authored.empty() ? *in_state : of->own;
    const auto at = ids.authored.find(authored);
    return at != ids.authored.end() ? at->second : side(*of, in_state, face);
}

int32_t mta_get(const mta_tiles* tiles, mta_info* out) {
    if (tiles == nullptr || out == nullptr) return fail(MTA_ERR_ARG, "null tiles");
    *out = {tiles->texture.name(), tiles->layer_count, 0};
    if (tiles->uploaded) {
        for (int64_t side = tiles->tile; side > 0; side /= 2) out->gpu_bytes += side * side * 4 * tiles->layer_count;
    }
    return MTA_OK;
}

int32_t mta_pixels(const mta_tiles* tiles, int32_t layer, uint8_t* out) {
    if (tiles == nullptr || out == nullptr || layer < 0 || layer >= tiles->layer_count) {
        return fail(MTA_ERR_ARG, "no such layer");
    }
    std::memcpy(out, tiles->layers.data() + static_cast<size_t>(layer) * tiles->tile_bytes, tiles->tile_bytes);
    return MTA_OK;
}

}  // extern "C"
