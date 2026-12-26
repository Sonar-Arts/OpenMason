// A model's GPU buffers (mmd_mesh).
#pragma once

#include "abi.hpp"

#include <vector>

namespace mason::model_draw {

// A buffer read through a buffer texture.
struct BufferTexture {
    gl::GLuint buffer = 0;
    gl::GLuint texture = 0;
    int64_t bytes = 0;

    void fill(const void* data, int64_t size, gl::GLenum format, gl::GLenum usage);
    void destroy();
};

}  // namespace mason::model_draw

struct mmd_mesh {
    enum Texture { kInfluences, kRecords, kRecordNormals, kWeights, kRingRanges, kRingData, kRestPositions, kSkinRanges };
    static constexpr int kTextures = 8;  // on units MMD_UNIT_INFLUENCES and up, in this order

    explicit mmd_mesh(bool edited) : dynamic(edited) {}
    ~mmd_mesh();
    mmd_mesh(const mmd_mesh&) = delete;
    mmd_mesh& operator=(const mmd_mesh&) = delete;

    void ensure();
    // A range of an attribute buffer of `total` elements; `held` is what it has now.
    int32_t write(unsigned& buffer, int32_t& held, const void* data, int32_t first, int32_t count, int32_t total,
                  int32_t stride);
    void rebuild_rings(const uint32_t* ranges, const uint16_t* influences, int32_t influence_count);
    void upload_weights(const float* weights, int32_t count);
    void drop_morphs();
    [[nodiscard]] int64_t bytes() const;
    [[nodiscard]] bool has_rings() const { return textures[kRingData].texture != 0; }

    bool dynamic;
    unsigned vertex_array = 0;
    unsigned positions = 0, uvs = 0, normals = 0, elements = 0, skin = 0, morph_ranges = 0;
    int32_t position_count = 0, uv_count = 0, normal_count = 0, index_count = 0, skin_count = 0;
    mason::model_draw::BufferTexture textures[kTextures];
    const cr_morphs* morphs = nullptr;
    std::vector<float> weights;  // as uploaded
    std::vector<float> defaults;
    // The rings are built from the rest mesh: kept for one that is uploaded once.
    std::vector<float> rest;
    std::vector<uint32_t> triangles;
    int64_t uploaded = 0;
};
