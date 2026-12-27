// Which material, and which rectangle of its texture, each face shows.
#pragma once

#include "common.hpp"
#include "int_map.hpp"

#include <array>
#include <optional>

namespace mason::edit {

struct Mapping {
    co_face_mapping map{};
    bool authored = false;  // draws the face's own UVs (CO_MESH_MAPPING_AUTHORED_UVS)
    bool operator==(const Mapping& o) const;
};

struct Material {
    int32_t id = 0;
    int32_t texture = 0;
    int32_t layer = 0;
    bool emissive = false;
    uint32_t tint = 0xFFFFFFFFu;
    std::optional<std::array<float, 4>> base;
    std::string name = "Default";
    bool operator==(const Material& o) const;
};

class Textures {
public:
    static constexpr int32_t kDefault = 0;  // the material that is always there

    Textures() { clear(); }

    const IntMap<Mapping>& mappings() const { return mappings_; }
    const IntMap<Material>& materials() const { return materials_; }
    // The material a face shows, or the default.
    int32_t material_of(int32_t face) const;

    void clear();
    void map(const Mapping& mapping);
    bool unmap(int32_t face) { return mappings_.erase(face); }
    // The whole texture. False when the material is unknown, and the default one took its place.
    bool map_whole(int32_t face, int32_t material);
    void split(int32_t face, int32_t first, int32_t second, float t, bool along_u);

    struct Renumbered {
        int32_t from, to;  // to < 0 = gone
    };
    void renumber(std::span<const Renumbered> faces);

    void set(Material material) { materials_[material.id] = std::move(material); }
    bool remove(int32_t material) { return material != kDefault && materials_.erase(material); }

    // Another model's textures, in the order they were captured.
    void restore(const Textures& from);
    bool same_as(const Textures& o) const;

    // As co_mesh_set_mappings takes them.
    struct Table {
        std::vector<co_face_mapping> maps;
        std::vector<int32_t> flags;
    };
    Table table() const;

    struct Packed {
        int32_t faces = 0, shelves = 0;
        float used = 0;
    };
    // `derived` has the topology of the mesh.
    Packed pack(const co_mesh* derived);

private:
    IntMap<Mapping> mappings_;
    IntMap<Material> materials_;
};

}  // namespace mason::edit
