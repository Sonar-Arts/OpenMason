// What is under the cursor: the models a view has just drawn, drawn once more into a few pixels around it, with numbers for
// colours. So what is hidden cannot be picked, and poses, shape keys, hidden parts and moved models count as they are seen.
// Both sides of a face can be picked, as both are drawn.
//
// at() waits for the graphics card: for clicks. soon() never waits and answers for a frame or two ago: for hovering.
#pragma once

#include "model/pick_table.hpp"
#include "view/camera.hpp"

#include <memory>
#include <span>

namespace mason::editor {

enum PickKinds : unsigned { kPickFaces = 1, kPickEdges = 2, kPickVertices = 4 };

struct PickQuery {
    float x = 0, y = 0;                // pixels of the picture, y downwards
    unsigned kinds = kPickFaces;
    float reach = 6;                   // how far an edge may be, in pixels
    float vertex_size = 7;             // a vertex is a disc of this many pixels
    friend bool operator==(const PickQuery&, const PickQuery&) = default;
};

struct Picked {
    struct Hit {
        int scene = -1;  // which of the view's
        int id = -1;     // the PickTable's number
        explicit operator bool() const { return id >= 0; }
        friend bool operator==(const Hit&, const Hit&) = default;
    };
    Hit face, edge, vertex;
    std::optional<Vec3> point;  // where the face was hit, in the world
};

// A PickTable on the GPU.
class GpuPickTable {
public:
    explicit GpuPickTable(const PickTable& table);
    ~GpuPickTable();
    GpuPickTable(const GpuPickTable&) = delete;
    GpuPickTable& operator=(const GpuPickTable&) = delete;

private:
    friend class PickPass;
    unsigned buffers_[2]{}, textures_[2]{};  // triangles, vertices
};

// One model of the picture, as it was drawn.
struct Pickable {
    const mmd_mesh* mesh = nullptr;
    const mmd_plan* plan = nullptr;
    const GpuPickTable* table = nullptr;  // null: it is left out
    std::vector<float> joints;            // 16 each
    std::vector<std::uint64_t> parts;     // a bit for each that shows
    Mat4 placed = identity();
    std::int32_t mask = 0;  // of the plan: what of it shows
    bool cage = false;      // edges and vertices are picked on all of the mesh, without its shape keys
    std::uint64_t version = 0;  // of a mesh that is edited: another one when it is
};

class PickPass {
public:
    PickPass();  // GL; throws std::runtime_error
    ~PickPass();
    PickPass(const PickPass&) = delete;
    PickPass& operator=(const PickPass&) = delete;

    struct Picture {
        Mat4 view, projection;
        int width, height;
        std::span<const Pickable> models;
        std::uint64_t version;  // another number when anything of it is different
    };
    Picked at(const Picture& picture, const PickQuery& query);
    // The latest answer. Nothing until there is one.
    std::optional<Picked> soon(const Picture& picture, const PickQuery& query);

private:
    struct Asked {
        PickQuery query;
        std::uint64_t version = 0;
        Mat4 view{}, projection{};
        int width = 0, height = 0, reach = 0;  // pixels on each side of the cursor
        friend bool operator==(const Asked&, const Asked&) = default;
    };
    static Asked asked(const Picture& picture, const PickQuery& query);
    void draw(const Picture& picture, const Asked& a);
    void replay(unsigned program, unsigned mode, const Picture& picture, const Mat4& projection, float point_size, bool cage);
    static std::size_t bytes_of(const Asked& a);
    void read(const Asked& a, std::uintptr_t into);  // an address, or an offset in the bound pack buffer
    static Picked answer(const Asked& a, const std::byte* data);

    unsigned faces_ = 0, edges_ = 0, vertices_ = 0;                // programs
    unsigned frames_[3]{}, numbers_[3]{}, depths_[3]{};            // of faces, edges, vertices
    unsigned joints_ = 0, joints_buffer_ = 0;
    unsigned transfer_ = 0;
    void* fence_ = nullptr;
    Asked waiting_, answered_;
    std::optional<Picked> latest_;
};

}  // namespace mason::editor
