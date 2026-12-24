// Terrain meshes by region: one vertex buffer, one vertex array and one draw call for all meshes of a region.
#pragma once

#include "../int3_key.hpp"
#include "buffers.hpp"
#include "mason/cull.h"
#include "mason/terrain.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mason::terrain {

class Region;
class RegionSet;

// The render origin: positions a shader sees are relative to it.
struct Origin {
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;
    bool operator==(const Origin&) const = default;
};
inline Origin origin_of(const int64_t v[3]) { return Origin{v[0], v[1], v[2]}; }

// Exact in integers, so the float is exact near the origin wherever in the world that is.
inline float relative(int64_t block, int64_t origin) { return static_cast<float>(block - origin); }

struct Box {
    float min[3];
    float max[3];
};

// The six planes of a view-projection matrix, unit normals pointing in.
struct Frustum {
    float planes[24];
    explicit Frustum(const float view_projection[16]);
    [[nodiscard]] bool sees(const float origin[3], const float min[3], const float max[3]) const {
        return mcl_box_visible(planes, origin, min, max) != 0;
    }
};

struct FormatInfo {
    int32_t stride;   // bytes a vertex; a pulled quad counts as 4
    bool pulled;
    float scale;      // attribute 5's w: the position unit, or the tag the shaders pick the decoder by
    int64_t y_shift;  // added to the region's y (COMPACT20 stores y around 512)
};
const FormatInfo& format_info(int32_t format);

// The draw commands of one region, for a multi-draw from CPU memory.
struct DrawBatch {
    std::vector<gl::GLsizei> counts;
    std::vector<const void*> offsets;
    std::vector<gl::GLint> bases;

    void clear();
    void add(const mcl_mesh& record, int32_t index_bytes);
    void draw(gl::GLenum index_type) const;
    [[nodiscard]] int32_t size() const { return static_cast<int32_t>(counts.size()); }
};

}  // namespace mason::terrain

// One mesh in a region (the C ABI's opaque handle). What listing one reads comes first: thousands are listed a frame.
struct mtr_mesh {
    mason::terrain::Region* region = nullptr;
    int32_t first_vertex = 0;
    int32_t first_index = 0;
    int32_t index_count = 0;
    int32_t commands = 1;         // more for quads past what one draw's indices reach
    const void* owner = nullptr;  // the host's, for deciding what draws
    mason::terrain::Segment* vertices = nullptr;
    mason::terrain::Segment* indices = nullptr;  // null: quads
    mason::terrain::Box box{};
    int32_t live_index = 0;
};

namespace mason::terrain {

// Meshes in blocks, so that those uploaded together lie together.
class MeshPool {
public:
    mtr_mesh* take();
    void give(mtr_mesh* mesh) { free_.push_back(mesh); }

private:
    static constexpr size_t kBlock = 256;
    std::vector<std::unique_ptr<mtr_mesh[]>> blocks_;
    std::vector<mtr_mesh*> free_;
};

class Region {
public:
    Region(Context& context, MeshPool& pool, int32_t format, int32_t index_bytes, const mvr_arena& policy,
           const cenda::Int3& key, const Origin& corner);
    ~Region();
    Region(const Region&) = delete;
    Region& operator=(const Region&) = delete;

    mtr_mesh* add(const void* vertices, int32_t vertex_count, const void* indices, int32_t index_count,
                  const Box& box, const void* owner);
    void remove(mtr_mesh* mesh);
    bool trim();

    // Binds the vertex array and the quad records, attribute 5 relative to `origin`.
    void bind(const Origin& origin);
    // The region's corner as the shader sees it (without a format's shift).
    void corner_in(const Origin& origin, float out[3]) const;

    // One culling record per draw command, meshes in live order; `version` changes with the list.
    std::vector<mcl_mesh>& records();
    // The mesh of each record.
    [[nodiscard]] const std::vector<const mtr_mesh*>& record_meshes() const { return record_meshes_; }
    [[nodiscard]] int32_t version() const { return version_; }
    void append(const mtr_mesh& mesh, DrawBatch& batch) const;
    [[nodiscard]] int64_t generation() const {
        return (static_cast<int64_t>(vertices_.generation()) << 32) | (indices_ != nullptr ? indices_->generation() : 0);
    }
    // Changes whenever a mesh comes, goes or moves.
    [[nodiscard]] std::pair<int32_t, int32_t> layout() const {
        return {vertices_.layout().revision(), indices_ != nullptr ? indices_->layout().revision() : 0};
    }

    [[nodiscard]] bool empty() const { return meshes_.empty(); }
    [[nodiscard]] int32_t mesh_count() const { return static_cast<int32_t>(meshes_.size()); }
    [[nodiscard]] int32_t command_count() const { return commands_; }
    [[nodiscard]] int64_t index_count() const { return indices_live_; }
    [[nodiscard]] int64_t bytes() const;
    [[nodiscard]] int64_t used_bytes() const;
    [[nodiscard]] int64_t copied_bytes() const;
    [[nodiscard]] gl::GLenum index_type() const { return index_bytes_ == 4 ? gl::UNSIGNED_INT : gl::UNSIGNED_SHORT; }
    [[nodiscard]] const cenda::Int3& key() const { return key_; }
    [[nodiscard]] const Origin& corner() const { return corner_; }
    [[nodiscard]] const Context& context() const { return context_; }
    void info(const mtr_mesh& mesh, int64_t out[6]) const;

    // Which draw list the region is in, and where.
    uint64_t listed = 0;
    int32_t list_index = 0;
    // What the GPU culler remembers of it.
    mcl_region* cull_state();

private:
    void point_vertex_array();
    void write_origin(const Origin& origin);
    static void command(const mtr_mesh& mesh, int32_t k, mcl_mesh& out);
    // Takes over where the arenas put the meshes, once they have moved them.
    void follow_moves();

    Context& context_;
    MeshPool& pool_;
    const FormatInfo& format_;
    int32_t format_id_;
    int32_t index_bytes_;  // of the element buffer in use
    cenda::Int3 key_;
    Origin corner_;
    BufferArena vertices_;
    std::unique_ptr<BufferArena> indices_;
    std::vector<mtr_mesh*> meshes_;
    int32_t commands_ = 0;
    int64_t indices_live_ = 0;
    int32_t version_ = 0;
    int64_t followed_ = 0;

    std::vector<mcl_mesh> records_;
    std::vector<const mtr_mesh*> record_meshes_;
    std::pair<int32_t, int32_t> records_layout_{-1, -1};

    gl::GLuint vertex_array_ = 0;
    gl::GLuint quad_texture_ = 0;
    gl::GLuint origin_buffer_ = 0;
    int64_t pointed_ = -1;  // the arenas' generations the vertex array was recorded for
    Origin written_;
    mcl_region* cull_state_ = nullptr;
};

// Puts back what drawing regions changed.
void end_draws(const Context& context);

// Regions of one format by key.
class RegionSet {
public:
    RegionSet(Context& context, int32_t format, int32_t index_bytes, int32_t pool);

    mtr_mesh* add(const cenda::Int3& key, const Origin& corner, const void* vertices, int32_t vertex_count,
                  const void* indices, int32_t index_count, const Box& box, const void* owner);
    // Frees empty regions, then trims one.
    void trim();
    void clear();

    [[nodiscard]] const std::vector<Region*>& regions() const { return list_; }
    [[nodiscard]] int32_t index_bytes() const { return index_bytes_; }
    [[nodiscard]] int32_t format() const { return format_; }
    [[nodiscard]] Context& context() const { return context_; }

private:
    Context& context_;
    MeshPool pool_;  // outlives the regions
    int32_t format_;
    int32_t index_bytes_;
    mvr_arena policy_{};
    std::unordered_map<cenda::Int3, std::unique_ptr<Region>, cenda::Int3Hash> by_key_;
    std::vector<Region*> list_;
};

// Meshes picked for drawing: grouped by region, both in the order they came. Their commands are written as they are
// listed and drawn as often as wanted.
class DrawList {
public:
    void clear();
    void add(mtr_mesh* mesh);
    void remove(const mtr_mesh* mesh);
    void sort_near_to_far(const double eye[3]);
    // One multi-draw per region. Adds to the two counters.
    void draw(const Origin& origin, int32_t& draws, int32_t& commands);
    [[nodiscard]] bool empty() const { return used_ == 0; }

private:
    struct Group {
        Region* region = nullptr;
        std::vector<const mtr_mesh*> meshes;
        DrawBatch commands;
        std::pair<int32_t, int32_t> layout{-1, -1};  // of the region, when they were written
        double distance = 0;
    };
    static void write_commands(Group& group);

    uint64_t stamp_ = 0;
    std::vector<Group> groups_;  // the first `used_` are this list's; the rest keep their memory
    size_t used_ = 0;
};

}  // namespace mason::terrain
