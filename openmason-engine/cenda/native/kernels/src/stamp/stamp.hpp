// Block stamps (mason/stamp.h): what the baking, the shapes, the world's models and the display meshes share.
#pragma once

#include "mason/stamp.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mason::stamp {

inline constexpr int32_t kSides = 6;
enum Side : int32_t { kTop, kBottom, kNorth, kSouth, kEast, kWest };

// Buckets: the flush faces, the interior ones, then what pokes out through each side; six of each, by the side the
// geometry points along.
inline constexpr int32_t kFlush = 0;
inline constexpr int32_t kInterior = 1;
inline constexpr int32_t kProtruding = 2;
constexpr int32_t bucket(int32_t place, int32_t side) { return place * kSides + side; }

// 0 = X, 1 = Y, 2 = Z.
constexpr int32_t axis_of(int32_t side) { return side <= kBottom ? 1 : side <= kSouth ? 2 : 0; }
constexpr bool is_positive(int32_t side) { return side == kTop || side == kSouth || side == kEast; }
constexpr int32_t side_of(int32_t axis, bool positive) {
    if (axis == 0) return positive ? kEast : kWest;
    if (axis == 1) return positive ? kTop : kBottom;
    return positive ? kSouth : kNorth;
}
constexpr int32_t opposite(int32_t side) { return side ^ 1; }

using Vertices = std::vector<mbs_vertex>;

struct Stamp {
    std::array<uint32_t, MBS_BUCKETS + 1> start{};  // of each bucket in `vertices`
    Vertices vertices;                              // three a triangle
    uint32_t occludes = 0;                          // bit = side

    [[nodiscard]] uint32_t count(int32_t at) const {
        const auto b = static_cast<size_t>(at);
        return start[b + 1] - start[b];
    }
    [[nodiscard]] const mbs_vertex* first(int32_t at) const { return vertices.data() + start[static_cast<size_t>(at)]; }
};

using Buckets = std::array<Vertices, MBS_BUCKETS>;
Stamp pack(const Buckets& buckets, uint32_t occludes);

// A mesh three vertices a triangle, each triangle with its normal and the side it points along.
struct Faces {
    Vertices vertices;  // layers not set
    std::vector<int8_t> side;
    std::vector<bool> flush;
    [[nodiscard]] size_t triangles() const { return side.size(); }
};
Faces classify(const mbs_mesh& mesh, float raise);

bool upright(const mbs_mesh& mesh);

int32_t side_layer(const mbs_layers& layers, int32_t side);
// Of a triangle that is not flush: `id` is the authored face id of it.
int32_t authored_layer(const mbs_layers& layers, int32_t id, int32_t side);

Stamp bake(const mbs_mesh& mesh, const mbs_layers& layers);
Stamp turned(const Stamp& from, int32_t turns);
Stamp flipped(const Stamp& from);
Stamp other_half(const Stamp& from, int32_t side);
Stamp joined(const Stamp& half, const Stamp& other);

bool same(const Stamp& a, const Stamp& b);
// What mbs_cube says; `faces` (or nullptr) gets each side's texture.
int32_t cube(const Stamp& stamp, cv_face_tex* faces);

std::vector<cv_model_quad> quads(const Stamp& stamp, const mbs_look& look, bool* clipped);

// ---- the ABI's edges

int32_t fail(int32_t code, const std::string& why);
// Why a mesh or its layers cannot be used, or nullptr.
const char* problem(const mbs_mesh* mesh);
const char* problem(const mbs_layers* layers);

template <typename F>
int32_t guarded(F&& f) {
    try {
        return f();
    } catch (const std::exception& e) {  // only memory runs out in here
        return fail(MBS_ERR_MEMORY, e.what());
    }
}

}  // namespace mason::stamp

struct mbs_set {
    struct Block {
        std::vector<std::pair<std::string, int32_t>> states;  // as they were put
        int32_t own = MBS_NONE;
    };
    std::vector<std::unique_ptr<const mason::stamp::Stamp>> stamps;
    std::map<int32_t, Block> blocks;
    std::unordered_map<std::string, std::map<int32_t, int32_t>> by_state;  // block -> stamp
};
