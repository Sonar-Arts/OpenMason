// Shared by the tile array's files (mason/tile_array.h).
#pragma once

#include "mason/tile_array.h"

#include "../render/gl_api.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace mason::tile_array {

struct Faces {
    std::array<int32_t, 6> sides{-1, -1, -1, -1, -1, -1};
    std::map<int32_t, int32_t> authored;  // face id -> layer

    bool operator==(const Faces&) const = default;
};

struct Block {
    Faces own;
    std::map<std::string, Faces, std::less<>> states;

    bool operator==(const Block&) const = default;
};

using Table = std::vector<std::unique_ptr<const Block>>;  // by block id

struct Fill {
    std::vector<uint8_t> images;  // scaled to the tile, one after the other
    std::vector<uint8_t> layers;
    int32_t image_count = 0;
    int32_t layer_count = 0;
    std::unordered_map<uint64_t, std::vector<int32_t>> by_content;  // hash -> layers
    std::vector<std::unique_ptr<Block>> blocks;
};

// The GL texture; its calls restore the state they change.
class Texture {
public:
    // Replaces what it holds. Refuses, changing nothing, more layers than the GL has.
    int32_t upload(const std::vector<uint8_t>& layers, int32_t layer_count, int32_t tile);
    void destroy();
    [[nodiscard]] uint32_t name() const { return name_; }

private:
    cenda::gl::GLuint name_ = 0;
};

int32_t fail(int32_t code, const std::string& why);

}  // namespace mason::tile_array

struct mta_tiles {
    int32_t tile = 0;
    size_t tile_bytes = 0;
    std::unique_ptr<mason::tile_array::Fill> fill;
    mason::tile_array::Texture texture;
    std::vector<uint8_t> layers;  // committed
    int32_t layer_count = 0;
    bool uploaded = false;
    // Lookups read `table` without a lock. A table that was replaced stays in `tables`, since a lookup may still be in
    // it: fills after the first come from edited assets, and a table is a few kilobytes.
    std::atomic<const mason::tile_array::Table*> table{nullptr};
    std::vector<std::unique_ptr<const mason::tile_array::Table>> tables;
};
