// Which sprite textures exist, which layer of the texture array each has, and the pixels of every layer. No GL.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mason::particles {

// Every texture, and every frame of a flipbook, is a square layer of its own: nothing bleeds into a neighbour under
// filtering or mips. Pixels are premultiplied, so neither darkens an edge with the colour of what is transparent.
class SpriteLayout {
public:
    explicit SpriteLayout(int32_t cell) : cell_(cell) {}

    // width * height colours 0xRRGGBBAA, straight alpha, top row first; scaled to the cell: averaged when it shrinks,
    // texels repeated when it grows by a whole number, blended otherwise. Returns its layer; a name given before keeps its own.
    int32_t add(const std::string& name, int32_t width, int32_t height, const uint32_t* rgba);

    [[nodiscard]] int32_t layer_of(const std::string& name) const {
        const auto at = layers_.find(name);
        return at != layers_.end() ? at->second : -1;
    }
    [[nodiscard]] int32_t cell() const { return cell_; }
    [[nodiscard]] int32_t layer_count() const { return static_cast<int32_t>(layers_.size()); }
    // Layer after layer, R G B A bytes.
    [[nodiscard]] const std::vector<uint8_t>& pixels() const { return pixels_; }

private:
    int32_t cell_;
    std::map<std::string, int32_t> layers_;
    std::vector<uint8_t> pixels_;
};

}  // namespace mason::particles
