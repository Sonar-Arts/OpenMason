// The near world's terrain (mtr_cubes, mason/terrain.h): cube meshes in regions, the camera's visible set, and the
// passes that draw them.

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"
#include "abi.hpp"
#include "region.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <vector>

using namespace mason::terrain;
using mason::StateGuard;

namespace {

constexpr int32_t kCubeBlocks = 32;
constexpr int32_t kRegionShift = 3;  // cubes a region's edge, as a shift
constexpr int32_t kRegionBlocks = kCubeBlocks << kRegionShift;
constexpr int32_t kMaxWalk = 255;  // cv_visible_cubes' limit

struct Cube {
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;
    uint64_t identity = 0;  // of this mesh, never used again; 0 = the slot is free
    bool ready = false;
    int64_t seen = -1;      // the last view that reached it
    int32_t index = 0;      // in the list of live cubes
    mtr_mesh* opaque = nullptr;
    mtr_mesh* cutout = nullptr;
    mtr_mesh* translucent = nullptr;
    mtr_mesh* stamp = nullptr;
    mtr_mesh* water = nullptr;

    [[nodiscard]] bool solid() const { return opaque != nullptr || cutout != nullptr || stamp != nullptr; }
};

// A cube as a list remembers it: the slot may hold another mesh by the time the list is used.
struct CubeRef {
    Cube* cube;
    uint64_t identity;
    [[nodiscard]] bool live() const { return cube->identity == identity; }
};

// Open addressing over full coordinates, for the thousands of look-ups of every view. Linear probing, at most
// half full, deletion without tombstones.
template <typename V>
class CubeMap {
public:
    explicit CubeMap(size_t expected = 64) { slots_.resize(std::bit_ceil(std::max<size_t>(16, expected * 2))); }

    [[nodiscard]] V* find(int64_t x, int64_t y, int64_t z) {
        for (size_t i = home(x, y, z);; i = (i + 1) & (slots_.size() - 1)) {
            Slot& s = slots_[i];
            if (!s.used) return nullptr;
            if (s.x == x && s.y == y && s.z == z) return &s.value;
        }
    }
    [[nodiscard]] const V* find(int64_t x, int64_t y, int64_t z) const {
        return const_cast<CubeMap*>(this)->find(x, y, z);
    }

    void put(int64_t x, int64_t y, int64_t z, V value) {
        if (V* there = find(x, y, z)) {
            *there = value;
            return;
        }
        if ((size_ + 1) * 2 > slots_.size()) {
            std::vector<Slot> old(slots_.size() * 2);
            old.swap(slots_);
            for (const Slot& s : old) {
                if (s.used) insert(s);
            }
        }
        insert(Slot{x, y, z, value, true});
        size_++;
    }

    void erase(int64_t x, int64_t y, int64_t z) {
        const size_t mask = slots_.size() - 1;
        size_t hole = home(x, y, z);
        while (slots_[hole].used && !(slots_[hole].x == x && slots_[hole].y == y && slots_[hole].z == z)) {
            hole = (hole + 1) & mask;
        }
        if (!slots_[hole].used) return;
        for (size_t i = (hole + 1) & mask; slots_[i].used; i = (i + 1) & mask) {
            // An entry moves back into the hole unless its home lies after it.
            const size_t want = home(slots_[i].x, slots_[i].y, slots_[i].z);
            if (((i - want) & mask) >= ((i - hole) & mask)) {
                slots_[hole] = slots_[i];
                hole = i;
            }
        }
        slots_[hole].used = false;
        size_--;
    }

    void clear() {
        for (Slot& s : slots_) s.used = false;
        size_ = 0;
    }

private:
    struct Slot {
        int64_t x = 0;
        int64_t y = 0;
        int64_t z = 0;
        V value{};
        bool used = false;
    };

    [[nodiscard]] size_t home(int64_t x, int64_t y, int64_t z) const {
        return static_cast<size_t>(cenda::hash3(x, y, z)) & (slots_.size() - 1);
    }
    void insert(const Slot& slot) {
        size_t i = home(slot.x, slot.y, slot.z);
        while (slots_[i].used) i = (i + 1) & (slots_.size() - 1);
        slots_[i] = slot;
    }

    std::vector<Slot> slots_;
    size_t size_ = 0;
};

struct Counters {
    int32_t draws = 0;
    int32_t commands = 0;
    int32_t gpu_draws = 0;
    int32_t gpu_commands = 0;
    int32_t regions_skipped = 0;
    int32_t hidden = 0;
    int32_t early = 0;
    int32_t late = 0;
};

constexpr const char* kProxyVertex = R"(#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 u_viewProj;
void main() { gl_Position = u_viewProj * vec4(aPos, 1.0); }
)";
constexpr const char* kProxyFragment = R"(#version 330 core
uniform vec3 u_color;
out vec4 fragColor;
void main() { fragColor = vec4(u_color, 1.0); }
)";

// Boxes of 32 blocks in one draw, their corners written anew each frame.
class ProxyBoxes {
public:
    explicit ProxyBoxes(int32_t capacity) : capacity_(capacity) {}
    ~ProxyBoxes() {
        if (program_ == 0) return;
        const gl::Api& g = gl::api();
        g.glDeleteProgram(program_);
        g.glDeleteVertexArrays(1, &vertex_array_);
        g.glDeleteBuffers(1, &vertices_);
        g.glDeleteBuffers(1, &indices_);
    }

    std::vector<float>& corners() { return corners_; }
    static void add(std::vector<float>& corners, float x, float y, float z) {
        for (int c = 0; c < 8; c++) {
            corners.push_back(x + ((c & 1) != 0 ? 32.0F : 0.0F));
            corners.push_back(y + ((c & 2) != 0 ? 32.0F : 0.0F));
            corners.push_back(z + ((c & 4) != 0 ? 32.0F : 0.0F));
        }
    }

    bool draw(const float view_projection[16], const float color[3]) {
        if (program_ == 0 && (failed_ || !create())) return false;
        const gl::Api& g = gl::api();
        g.glDisable(gl::CULL_FACE);  // the camera may be inside one
        // A little behind: the faces of the loaded cube next door win the shared plane.
        g.glEnable(gl::POLYGON_OFFSET_FILL);
        g.glPolygonOffset(1.0F, 8.0F);
        g.glUseProgram(program_);
        g.glUniformMatrix4fv(at_view_projection_, 1, gl::FALSE_, view_projection);
        g.glUniform3f(at_color_, color[0], color[1], color[2]);
        g.glBindVertexArray(vertex_array_);
        g.glBindBuffer(gl::ARRAY_BUFFER, vertices_);
        g.glBufferData(gl::ARRAY_BUFFER, buffer_bytes(), nullptr, gl::STREAM_DRAW);
        g.glBufferSubData(gl::ARRAY_BUFFER, 0, static_cast<gl::GLsizeiptr>(corners_.size() * sizeof(float)),
                          corners_.data());
        g.glDrawElements(gl::TRIANGLES, static_cast<gl::GLsizei>(corners_.size() / 24 * 36), gl::UNSIGNED_INT, nullptr);
        g.glBindBuffer(gl::ARRAY_BUFFER, 0);
        g.glBindVertexArray(0);
        g.glUseProgram(0);
        g.glPolygonOffset(0.0F, 0.0F);
        g.glDisable(gl::POLYGON_OFFSET_FILL);
        return true;
    }

private:
    [[nodiscard]] gl::GLsizeiptr buffer_bytes() const { return gl::GLsizeiptr{capacity_} * 24 * 4; }

    bool create() {
        // Corners by their bits: x 1, y 2, z 4.
        static constexpr uint32_t kBox[36] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                                              2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
        program_ = cenda::render::link_program(kProxyVertex, kProxyFragment, "terrain stand-ins");
        if (program_ == 0) {
            set_error(cenda::render::last_error());
            failed_ = true;
            return false;
        }
        const gl::Api& g = gl::api();
        at_view_projection_ = g.glGetUniformLocation(program_, "u_viewProj");
        at_color_ = g.glGetUniformLocation(program_, "u_color");
        std::vector<uint32_t> indices;
        indices.reserve(static_cast<size_t>(capacity_) * 36);
        for (int32_t b = 0; b < capacity_; b++) {
            for (uint32_t i : kBox) indices.push_back(static_cast<uint32_t>(b) * 8 + i);
        }
        g.glGenVertexArrays(1, &vertex_array_);
        g.glGenBuffers(1, &vertices_);
        g.glGenBuffers(1, &indices_);
        g.glBindVertexArray(vertex_array_);
        g.glBindBuffer(gl::ARRAY_BUFFER, vertices_);
        g.glBufferData(gl::ARRAY_BUFFER, buffer_bytes(), nullptr, gl::STREAM_DRAW);
        g.glVertexAttribPointer(0, 3, gl::FLOAT, gl::FALSE_, 12, nullptr);
        g.glEnableVertexAttribArray(0);
        g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER, indices_);
        g.glBufferData(gl::ELEMENT_ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(indices.size() * sizeof(uint32_t)),
                       indices.data(), gl::STATIC_DRAW);
        g.glBindVertexArray(0);
        g.glBindBuffer(gl::ARRAY_BUFFER, 0);
        return true;
    }

    int32_t capacity_;
    bool failed_ = false;
    gl::GLuint program_ = 0;
    gl::GLint at_view_projection_ = -1;
    gl::GLint at_color_ = -1;
    gl::GLuint vertex_array_ = 0;
    gl::GLuint vertices_ = 0;
    gl::GLuint indices_ = 0;
    std::vector<float> corners_;
};

}  // namespace

struct mtr_cubes {
    mtr_cubes(Context& c, const mtr_cubes_desc& d)
        : context(c),
          desc(d),
          layers{{c, kCubeQuads, MVR_CUBE_MESH},
                 {c, kWaterQuads, MVR_CUBE_WATER},
                 {c, kStampVertices, MVR_CUBE_STAMP},
                 {c, kCubeQuads, MVR_CUBE_MESH}},
          resident(static_cast<size_t>(d.max_cube_y - d.min_cube_y)),
          proxies(d.max_proxies) {}
    ~mtr_cubes() { mcl_destroy(culler); }
    mtr_cubes(const mtr_cubes&) = delete;
    mtr_cubes& operator=(const mtr_cubes&) = delete;

    Context& context;
    mtr_cubes_desc desc;
    RegionSet layers[MTR_LAYERS];

    std::deque<Cube> slots;  // stable addresses
    std::vector<Cube*> free_slots;
    std::vector<Cube*> live;
    CubeMap<Cube*> by_position{4096};
    CubeMap<bool> ready_columns{1024};
    std::vector<int32_t> resident;  // cubes with a mesh, by height
    uint64_t next_identity = 0;
    bool handover = false;

    // The view.
    int64_t view_number = 0;
    bool walked = false;
    bool walk_failed = false;
    float view_projection[16] = {};
    Origin origin;
    int64_t camera_cube[3] = {0, 0, 0};
    int32_t radius_cubes = 0;
    std::vector<int64_t> visible_xyz;
    std::vector<int64_t> missing_xyz;
    int32_t missing = 0;
    std::vector<CubeRef> visible;
    std::vector<CubeRef> back_to_front;
    std::vector<std::pair<float, int32_t>> order;

    // Drawing.
    mcl_culler* culler = nullptr;
    bool culler_refused = false;
    std::vector<Region*> regions;
    std::vector<int32_t> region_commands;
    DrawList list;
    DrawBatch batch;
    ProxyBoxes proxies;
    std::vector<CubeRef> shadow_cubes;
    std::vector<CubeRef> shadow_face;
    Origin shadow_origin;
    std::vector<mlt_pshadow_cube> shadow_boxes;
    bool occlusion_skipped = false;

    Counters frame;
    Counters last;
    mcl_stats gpu_stats{-1, 0, 0, 0, 0};
    int64_t uploads = 0;
    int64_t drops = 0;
    int64_t failures = 0;

    [[nodiscard]] bool may_draw(const Cube& c) const { return c.ready || !handover; }

    void remove_meshes(Cube& c) {
        for (mtr_mesh** m : {&c.opaque, &c.cutout, &c.translucent, &c.stamp, &c.water}) {
            if (*m != nullptr) (*m)->region->remove(*m);
            *m = nullptr;
        }
    }

    void count_resident(int64_t cy, int32_t delta) {
        if (cy >= desc.min_cube_y && cy < desc.max_cube_y) resident[static_cast<size_t>(cy - desc.min_cube_y)] += delta;
    }

    bool drop(int64_t cx, int64_t cy, int64_t cz) {
        Cube** there = by_position.find(cx, cy, cz);
        if (there == nullptr) return false;
        Cube* c = *there;
        by_position.erase(cx, cy, cz);
        live.back()->index = c->index;
        live[static_cast<size_t>(c->index)] = live.back();
        live.pop_back();
        count_resident(cy, -1);
        remove_meshes(*c);
        c->identity = 0;
        free_slots.push_back(c);
        drops++;
        return true;
    }

    bool accept(const cv_gpu_mesh& m, bool ready);
    void view(cv_world* world, const mtr_view& v, mtr_visible& out);
    bool walk(cv_world* world, const float planes[24], int32_t radius, int64_t& visible_count, int64_t& missing_count);
    [[nodiscard]] int64_t vertical_reach(int64_t cy) const;

    template <typename Draws>
    void draw_solid(const float projection[16], const Origin& from, bool camera, Draws draws);
    gl::GLuint depth_program = 0;  // of the draw_solid in progress
    template <typename Draws>
    int32_t cull_and_draw(const Origin& from, Draws draws);
    template <typename Issue>
    void shade_once(Issue issue) const;
    bool ensure_culler();
    bool read_depth();
    void draw_refs(const std::vector<CubeRef>& refs, int32_t layer, const Origin& from);
};

// ---- meshes in ------------------------------------------------------------------------------------------

bool mtr_cubes::accept(const cv_gpu_mesh& m, bool ready) {
    Box box{};
    std::copy_n(m.aabb_min, 3, box.min);
    std::copy_n(m.aabb_max, 3, box.max);
    const bool sound = box.max[0] >= box.min[0] && box.max[1] >= box.min[1] && box.max[2] >= box.min[2];
    const bool point = std::equal(box.min, box.min + 3, box.max);
    if (!sound || point) {
        // No bounds given: the whole cube.
        const int64_t at[3] = {m.cx, m.cy, m.cz};
        for (int a = 0; a < 3; a++) {
            box.min[a] = static_cast<float>((at[a] & ((1 << kRegionShift) - 1)) * kCubeBlocks);
            box.max[a] = box.min[a] + kCubeBlocks;
        }
    }
    Box waves = box;
    waves.min[1] -= desc.water_reach;
    waves.max[1] += desc.water_reach;

    if (free_slots.empty()) {
        slots.emplace_back();
        free_slots.push_back(&slots.back());
    }
    Cube& c = *free_slots.back();
    remove_meshes(c);  // of a mesh that ran out of memory half way
    const cenda::Int3 key{m.cx >> kRegionShift, m.cy >> kRegionShift, m.cz >> kRegionShift};
    const Origin corner{key.x * kRegionBlocks, key.y * kRegionBlocks, key.z * kRegionBlocks};
    auto place = [&](int32_t layer, const uint8_t* vertices, int32_t count, const Box& b, mtr_mesh*& out) {
        if (count <= 0) return true;
        out = layers[layer].add(key, corner, vertices, count, b, &c);
        return out != nullptr;
    };
    bool ok = place(MTR_LAYER_SOLID, m.quad16[0], m.quad_count[0] * 4, box, c.opaque)
              && place(MTR_LAYER_SOLID, m.quad16[1], m.quad_count[1] * 4, box, c.cutout)
              && place(MTR_LAYER_TRANSLUCENT, m.quad16[2], m.quad_count[2] * 4, box, c.translucent)
              && place(MTR_LAYER_WATER, m.water, m.water_count * 4, waves, c.water);
    if (ok && m.stamp_vertex_count > 0 && m.stamp_index_count > 0) {
        if ((m.stamp_vertex_count & 3) != 0 || m.stamp_index_count != m.stamp_vertex_count / 4 * 6) {
            set_error("a stamp mesh is not whole quads");
            ok = false;
        } else {
            ok = place(MTR_LAYER_STAMP, m.stamp_vertices, m.stamp_vertex_count, box, c.stamp);
        }
    }
    if (!ok) {
        remove_meshes(c);
        failures++;
        return false;
    }
    free_slots.pop_back();
    c.x = m.cx;
    c.y = m.cy;
    c.z = m.cz;
    c.identity = ++next_identity;
    c.ready = ready || ready_columns.find(m.cx, 0, m.cz) != nullptr;
    c.seen = -1;
    c.index = static_cast<int32_t>(live.size());
    live.push_back(&c);
    by_position.put(m.cx, m.cy, m.cz, &c);
    count_resident(m.cy, 1);
    uploads++;
    return true;
}

// ---- the camera's visible set ---------------------------------------------------------------------------

// How far above or below cube layer `cy` a mesh is held: the terrain under a high camera stays loaded at any
// distance, and the walk has to reach it.
int64_t mtr_cubes::vertical_reach(int64_t cy) const {
    int64_t reach = 0;
    for (size_t i = 0; i < resident.size(); i++) {
        if (resident[i] > 0) reach = std::max(reach, std::abs(desc.min_cube_y + static_cast<int64_t>(i) - cy));
    }
    return reach;
}

bool mtr_cubes::walk(cv_world* world, const float planes[24], int32_t radius, int64_t& visible_count,
                     int64_t& missing_count) {
    if (visible_xyz.empty()) visible_xyz.resize(size_t{8192} * 3);
    if (missing_xyz.empty()) missing_xyz.resize(size_t{2048} * 3);
    for (;;) {
        const auto visible_capacity = static_cast<int64_t>(visible_xyz.size() / 3);
        const auto missing_capacity = static_cast<int64_t>(missing_xyz.size() / 3);
        missing_count = 0;
        visible_count = cv_visible_cubes(world, camera_cube[0], camera_cube[1], camera_cube[2], radius, planes,
                                         visible_xyz.data(), visible_capacity, missing_xyz.data(), missing_capacity,
                                         &missing_count);
        if (visible_count >= 0) return true;
        // Short of room in one list, or an error (whose codes are small: no list was that small).
        if (missing_count > missing_capacity) {
            missing_xyz.resize(static_cast<size_t>(std::max(missing_count + 256, missing_capacity * 3 / 2)) * 3);
        } else if (-visible_count > visible_capacity) {
            visible_xyz.resize(static_cast<size_t>(std::max(-visible_count + 256, visible_capacity * 3 / 2)) * 3);
        } else {
            return false;
        }
    }
}

void mtr_cubes::view(cv_world* world, const mtr_view& v, mtr_visible& out) {
    const auto start = std::chrono::steady_clock::now();
    out = mtr_visible{};
    view_number++;
    visible.clear();
    back_to_front.clear();
    missing = 0;
    walked = false;
    std::copy_n(v.view_projection, 16, view_projection);
    origin = origin_of(v.origin);
    for (int a = 0; a < 3; a++) {
        camera_cube[a] = cenda::floor_div64(static_cast<int64_t>(std::floor(v.camera[a])), kCubeBlocks);
    }
    radius_cubes = std::clamp((v.radius + kCubeBlocks - 1) / kCubeBlocks + 1, 1, kMaxWalk);
    const Frustum frustum(view_projection);

    // Outside the world's height nothing lies between the camera and the terrain, and a walk would start among
    // cubes it knows nothing of: every cube in the frustum draws.
    const bool inside = camera_cube[1] >= desc.min_cube_y && camera_cube[1] < desc.max_cube_y;
    if ((desc.flags & MTR_WALK) != 0 && !walk_failed && world != nullptr && inside) {
        // The walk measures from the camera cube's corner.
        float planes[24];
        std::copy_n(frustum.planes, 24, planes);
        for (int p = 0; p < 6; p++) {
            float* n = planes + p * 4;
            n[3] = static_cast<float>(static_cast<double>(n[3])
                                      + n[0] * static_cast<double>(camera_cube[0] * kCubeBlocks - origin.x)
                                      + n[1] * static_cast<double>(camera_cube[1] * kCubeBlocks - origin.y)
                                      + n[2] * static_cast<double>(camera_cube[2] * kCubeBlocks - origin.z));
        }
        out.walk_radius =
            static_cast<int32_t>(std::min<int64_t>(kMaxWalk, std::max<int64_t>(radius_cubes, vertical_reach(camera_cube[1]))));
        int64_t found = 0;
        if (walk(world, planes, out.walk_radius, found, out.missing_total)) {
            walked = true;
            for (int64_t i = 0; i < found; i++) {
                const int64_t* at = visible_xyz.data() + i * 3;
                Cube** there = by_position.find(at[0], at[1], at[2]);
                if (there == nullptr) continue;
                Cube& c = **there;
                c.seen = view_number;
                if (may_draw(c)) visible.push_back({&c, c.identity});
            }
            missing = static_cast<int32_t>(std::min<int64_t>(out.missing_total, desc.max_proxies));
        } else {
            walk_failed = true;
            out.missing_total = 0;
            set_error(cv_last_error());
        }
    }
    if (!walked) {
        static constexpr float kMin[3] = {0, 0, 0};
        static constexpr float kMax[3] = {kCubeBlocks, kCubeBlocks, kCubeBlocks};
        for (Cube* c : live) {
            const float at[3] = {relative(c->x * kCubeBlocks, origin.x), relative(c->y * kCubeBlocks, origin.y),
                                 relative(c->z * kCubeBlocks, origin.z)};
            if (may_draw(*c) && frustum.sees(at, kMin, kMax)) visible.push_back({c, c->identity});
        }
    }
    out.walk_nanos =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();

    // Ice and water draw farthest first.
    order.clear();
    for (size_t i = 0; i < visible.size(); i++) {
        const Cube& c = *visible[i].cube;
        if (c.translucent == nullptr && c.water == nullptr) continue;
        out.translucent += c.translucent != nullptr ? 1 : 0;
        out.water += c.water != nullptr ? 1 : 0;
        const double x = static_cast<double>(c.x * kCubeBlocks + kCubeBlocks / 2) - v.camera[0];
        const double y = static_cast<double>(c.y * kCubeBlocks + kCubeBlocks / 2) - v.camera[1];
        const double z = static_cast<double>(c.z * kCubeBlocks + kCubeBlocks / 2) - v.camera[2];
        order.emplace_back(static_cast<float>(x * x + y * y + z * z), static_cast<int32_t>(i));
    }
    std::sort(order.begin(), order.end(), std::greater<>());
    for (const auto& [distance, i] : order) back_to_front.push_back(visible[static_cast<size_t>(i)]);

    out.walked = walked ? 1 : 0;
    out.cubes = static_cast<int32_t>(visible.size());
    out.missing = missing;
}

// ---- drawing ----------------------------------------------------------------------------------------------

bool mtr_cubes::ensure_culler() {
    if ((desc.flags & MTR_GPU_CULL) == 0 || gl::api43() == nullptr || culler_refused) return false;
    if (culler == nullptr) {
        culler = mcl_create();
        if (culler == nullptr) {
            culler_refused = true;
            set_error(mcl_last_error());
            return false;
        }
        mcl_set_hiz(culler, (desc.flags & MTR_OCCLUSION) != 0 ? 1 : 0);
    }
    return true;
}

// Opaque terrain in a frustum. `draws` says which cubes.
template <typename Draws>
void mtr_cubes::draw_solid(const float projection[16], const Origin& from, bool camera, Draws draws) {
    Frustum frustum(projection);
    // Parallel light: what stands before the view still shades it, however far (the shadow pass clamps its depth).
    if (!camera) frustum.open_near();
    const float lo[3] = {-desc.mesh_reach, -desc.mesh_reach, -desc.mesh_reach};
    const float hi = static_cast<float>(kRegionBlocks) + desc.mesh_reach;
    const float high[3] = {hi, hi, hi};
    regions.clear();
    for (int32_t layer : {MTR_LAYER_SOLID, MTR_LAYER_STAMP}) {
        order.clear();
        const std::vector<Region*>& all = layers[layer].regions();
        for (size_t i = 0; i < all.size(); i++) {
            if (all[i]->empty()) continue;
            float corner[3];
            all[i]->corner_in(from, corner);
            if (!frustum.sees(corner, lo, high)) {
                frame.regions_skipped++;
                continue;
            }
            float distance = 0;  // the render origin is next to the camera
            for (float c : corner) distance += (c + kRegionBlocks / 2.0F) * (c + kRegionBlocks / 2.0F);
            order.emplace_back(distance, static_cast<int32_t>(i));
        }
        // Nearest first, so the depth test rejects what is behind.
        std::sort(order.begin(), order.end());
        for (const auto& [distance, i] : order) regions.push_back(all[static_cast<size_t>(i)]);
    }
    if (regions.empty()) return;

    if (ensure_culler()) {
        if (camera) {
            mcl_begin_early(culler, frustum.planes);
            frame.early = cull_and_draw(from, draws);
            frame.gpu_commands += frame.early;
            if (mcl_hiz(culler) != 0) {
                read_depth();
                mcl_begin_late(culler);
                frame.late = cull_and_draw(from, draws);
            }
        } else {
            mcl_begin_pass(culler, frustum.planes);
            frame.gpu_commands += cull_and_draw(from, draws);
        }
        frame.gpu_draws += static_cast<int32_t>(regions.size());
    } else {
        shade_once([&] {
            for (Region* r : regions) {
                float corner[3];
                r->corner_in(from, corner);
                const std::vector<mcl_mesh>& records = r->records();
                const std::vector<const mtr_mesh*>& meshes = r->record_meshes();
                batch.clear();
                for (size_t i = 0; i < records.size(); i++) {
                    if (draws(*static_cast<const Cube*>(meshes[i]->owner))
                        && frustum.sees(corner, records[i].min, records[i].max)) {
                        batch.add(records[i]);
                    }
                }
                if (batch.size() == 0) continue;
                r->bind(from);
                batch.draw();
                frame.draws++;
                frame.commands += batch.size();
            }
        });
    }
    end_draws(context);
}

// Issues draws, after the same draws for depth alone when the camera pass was given a program for that.
template <typename Issue>
void mtr_cubes::shade_once(Issue issue) const {
    if (depth_program == 0) {
        issue();
        return;
    }
    const gl::Api& g = gl::api();
    gl::GLint shading = 0;
    gl::GLint func = 0;
    gl::GLboolean writes = 0;
    gl::GLboolean colors[4] = {};
    g.glGetIntegerv(gl::CURRENT_PROGRAM, &shading);
    g.glGetIntegerv(gl::DEPTH_FUNC, &func);
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &writes);
    g.glGetBooleanv(gl::COLOR_WRITEMASK, colors);
    g.glUseProgram(depth_program);
    g.glColorMask(0, 0, 0, 0);
    issue();
    g.glUseProgram(static_cast<gl::GLuint>(shading));
    g.glColorMask(colors[0], colors[1], colors[2], colors[3]);
    g.glDepthMask(0);
    g.glDepthFunc(gl::LEQUAL);
    issue();
    g.glDepthFunc(static_cast<gl::GLenum>(func));
    g.glDepthMask(writes);
}

// One round of the GPU culler over `regions`. Returns the commands it wrote.
template <typename Draws>
int32_t mtr_cubes::cull_and_draw(const Origin& from, Draws draws) {
    region_commands.clear();
    int32_t commands = 0;
    for (Region* r : regions) {
        std::vector<mcl_mesh>& records = r->records();
        const std::vector<const mtr_mesh*>& meshes = r->record_meshes();
        for (size_t i = 0; i < records.size(); i++) {
            records[i].flags = draws(*static_cast<const Cube*>(meshes[i]->owner)) ? 1U : 0U;
        }
        float corner[3];
        r->corner_in(from, corner);
        const int32_t n = mcl_cull(culler, r->cull_state(), records.data(), static_cast<int32_t>(records.size()),
                                   r->version(), corner);
        region_commands.push_back(n);
        commands += std::max(n, 0);
    }
    mcl_end_cull(culler);
    mcl_begin_draw(culler);  // what shade_once changes between the draws it puts back before they end
    // A region that got no commands this round still holds the last round's.
    shade_once([&] {
        for (size_t i = 0; i < regions.size(); i++) {
            if (region_commands[i] <= 0) continue;
            regions[i]->bind(from);
            mcl_draw(culler, regions[i]->cull_state(), gl::UNSIGNED_SHORT);
        }
    });
    mcl_end_draw(culler);
    return commands;
}

// The depth the early round left, for the late one to test against. A multisampled target cannot be read: then
// nothing counts as hidden.
bool mtr_cubes::read_depth() {
    const gl::Api& g = gl::api();
    gl::GLint samples = 0;
    g.glGetIntegerv(gl::SAMPLE_BUFFERS, &samples);
    occlusion_skipped = samples != 0;
    if (occlusion_skipped) return false;
    gl::GLint framebuffer = 0;
    gl::GLint viewport[4];
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &framebuffer);
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    mcl_build_hiz(culler, static_cast<uint32_t>(framebuffer), viewport[0], viewport[1], viewport[2], viewport[3],
                  view_projection);
    return true;
}

void mtr_cubes::draw_refs(const std::vector<CubeRef>& refs, int32_t layer, const Origin& from) {
    list.clear();
    auto pick = [this](mtr_mesh* m) {
        if (m != nullptr) list.add(m);
    };
    for (const CubeRef& ref : refs) {
        if (!ref.live()) continue;
        const Cube& c = *ref.cube;
        if (layer == MTR_LAYER_SOLID) {
            pick(c.opaque);
            pick(c.cutout);
            pick(c.stamp);
        } else {
            pick(layer == MTR_LAYER_WATER ? c.water : c.translucent);
        }
    }
    list.draw(from, frame.draws, frame.commands);
}

// ---- the C ABI ----------------------------------------------------------------------------------------------

extern "C" {

mtr_cubes* mtr_cubes_create(mtr_context* context, const mtr_cubes_desc* desc) {
    if (context == nullptr || desc == nullptr || desc->max_cube_y <= desc->min_cube_y
        || desc->max_cube_y - desc->min_cube_y > 1 << 20 || desc->max_proxies < 0 || desc->max_proxies > 1 << 16) {
        set_error("null context or description, no cubes between the bounds, or too many stand-ins");
        return nullptr;
    }
    mtr_cubes* cubes = nullptr;
    contained([&] {
        cubes = new mtr_cubes(context->state, *desc);
        return MTR_OK;
    });
    return cubes;
}

void mtr_cubes_destroy(mtr_cubes* cubes) { delete cubes; }

int32_t mtr_cubes_accept(mtr_cubes* cubes, const cv_gpu_mesh* mesh, int32_t ready) {
    if (cubes == nullptr || mesh == nullptr) return fail(MTR_ERR_ARG, "null cubes or mesh");
    StateGuard guard("terrain upload", mason::kResetsBuffers);
    return contained([&] {
        cubes->drop(mesh->cx, mesh->cy, mesh->cz);
        if ((mesh->flags & 1) != 0) return 0;
        return cubes->accept(*mesh, ready != 0) ? 1 : static_cast<int32_t>(MTR_ERR_GL);
    });
}

int32_t mtr_cubes_drop(mtr_cubes* cubes, int64_t cx, int64_t cy, int64_t cz) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    return contained([&] { return cubes->drop(cx, cy, cz) ? 1 : 0; });
}

int32_t mtr_cubes_clear(mtr_cubes* cubes) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    return contained([&] {
        cubes->list.clear();
        cubes->visible.clear();
        cubes->back_to_front.clear();
        cubes->shadow_cubes.clear();
        cubes->regions.clear();
        cubes->missing = 0;
        cubes->by_position.clear();
        cubes->ready_columns.clear();
        cubes->live.clear();
        cubes->free_slots.clear();
        for (Cube& c : cubes->slots) {
            c = Cube{};
            cubes->free_slots.push_back(&c);
        }
        std::fill(cubes->resident.begin(), cubes->resident.end(), 0);
        for (RegionSet& layer : cubes->layers) layer.clear();
        return MTR_OK;
    });
}

int32_t mtr_cubes_set_ready(mtr_cubes* cubes, int64_t cx, int64_t cz, int32_t ready) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    return contained([&] {
        if (ready != 0) {
            cubes->ready_columns.put(cx, 0, cz, true);
        } else {
            cubes->ready_columns.erase(cx, 0, cz);
        }
        for (int64_t cy = cubes->desc.min_cube_y; cy < cubes->desc.max_cube_y; cy++) {
            if (Cube** c = cubes->by_position.find(cx, cy, cz)) (*c)->ready = ready != 0;
        }
        return MTR_OK;
    });
}

int32_t mtr_cubes_ready(const mtr_cubes* cubes, int64_t cx, int64_t cz) {
    return cubes != nullptr && cubes->ready_columns.find(cx, 0, cz) != nullptr ? 1 : 0;
}

int32_t mtr_cubes_set_handover(mtr_cubes* cubes, int32_t on) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    cubes->handover = on != 0;
    return MTR_OK;
}

int32_t mtr_cubes_begin_frame(mtr_cubes* cubes) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    StateGuard guard("terrain trim", mason::kResetsBuffers);
    return contained([&] {
        cubes->last = cubes->frame;
        cubes->frame = Counters{};
        if (cubes->culler != nullptr) mcl_stats_of(cubes->culler, &cubes->gpu_stats);
        for (RegionSet& layer : cubes->layers) layer.trim();
        return MTR_OK;
    });
}

int32_t mtr_cubes_view(mtr_cubes* cubes, cv_world* world, const mtr_view* view, mtr_visible* out) {
    if (cubes == nullptr || view == nullptr || out == nullptr) return fail(MTR_ERR_ARG, "null cubes, view or output");
    return contained([&] {
        cubes->view(world, *view, *out);
        return MTR_OK;
    });
}

int32_t mtr_cubes_draw_camera(mtr_cubes* cubes, uint32_t depth_program) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    if (const int32_t e = require_gl(cubes->context); e != MTR_OK) return e;
    StateGuard guard("terrain camera", mason::kResetsVertexArray | mason::kResetsActiveTexture | mason::kResetsBuffers
                                           | mason::kResetsTextures | mason::kResetsIndexed);
    return contained([&] {
        cubes->frame.hidden = static_cast<int32_t>(
            std::count_if(cubes->live.begin(), cubes->live.end(), [&](const Cube* c) { return !cubes->may_draw(*c); }));
        cubes->depth_program = depth_program;
        cubes->draw_solid(cubes->view_projection, cubes->origin, true, [&](const Cube& c) {
            return cubes->may_draw(c) && (!cubes->walked || c.seen == cubes->view_number);
        });
        cubes->depth_program = 0;
        return MTR_OK;
    });
}

int32_t mtr_cubes_draw_layer(mtr_cubes* cubes, int32_t layer) {
    if (cubes == nullptr || (layer != MTR_LAYER_WATER && layer != MTR_LAYER_TRANSLUCENT)) {
        return fail(MTR_ERR_ARG, "null cubes, or a layer that is not drawn back to front");
    }
    if (const int32_t e = require_gl(cubes->context); e != MTR_OK) return e;
    StateGuard guard("terrain layer", mason::kResetsVertexArray | mason::kResetsActiveTexture | mason::kResetsBuffers
                                          | mason::kResetsTextures);
    return contained([&] {
        cubes->draw_refs(cubes->back_to_front, layer, cubes->origin);
        return MTR_OK;
    });
}

int32_t mtr_cubes_draw_light(mtr_cubes* cubes, const float view_projection[16], const int64_t origin[3]) {
    if (cubes == nullptr || view_projection == nullptr || origin == nullptr) {
        return fail(MTR_ERR_ARG, "null cubes, matrix or origin");
    }
    if (const int32_t e = require_gl(cubes->context); e != MTR_OK) return e;
    StateGuard guard("terrain light", mason::kResetsVertexArray | mason::kResetsActiveTexture | mason::kResetsBuffers
                                          | mason::kResetsTextures | mason::kResetsIndexed);
    return contained([&] {
        cubes->draw_solid(view_projection, origin_of(origin), false, [&](const Cube& c) { return cubes->may_draw(c); });
        return MTR_OK;
    });
}

int32_t mtr_cubes_plan_shadows(mtr_cubes* cubes, mlt_pshadow* shadows, const int64_t origin[3],
                               const float* positions, int32_t count, const mlt_pshadow_caster* casters,
                               int32_t caster_count) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    return contained([&] {
        cubes->shadow_cubes.clear();
        cubes->shadow_boxes.clear();
        for (Cube* c : cubes->live) {
            if (!c->solid() || !cubes->may_draw(*c)) continue;
            cubes->shadow_cubes.push_back({c, c->identity});
            cubes->shadow_boxes.push_back({c->identity, {c->x * kCubeBlocks, c->y * kCubeBlocks, c->z * kCubeBlocks}});
        }
        if (mlt_pshadow_plan(shadows, origin, positions, count, cubes->shadow_boxes.data(),
                             static_cast<int32_t>(cubes->shadow_boxes.size()), casters, caster_count)
            != 0) {
            return fail(MTR_ERR_ARG, mlt_last_error());
        }
        cubes->shadow_origin = origin_of(origin);
        return static_cast<int32_t>(MTR_OK);
    });
}

int32_t mtr_cubes_draw_shadow(mtr_cubes* cubes, const mlt_pshadow* shadows, int32_t light, int32_t face) {
    if (cubes == nullptr) return fail(MTR_ERR_ARG, "null cubes");
    mlt_pshadow_view view;
    if (mlt_pshadow_view_of(shadows, light, face, &view) != 0) return fail(MTR_ERR_ARG, mlt_last_error());
    if (const int32_t e = require_gl(cubes->context); e != MTR_OK) return e;
    StateGuard guard("terrain point shadow", mason::kResetsVertexArray | mason::kResetsActiveTexture
                                                 | mason::kResetsBuffers | mason::kResetsTextures);
    return contained([&] {
        cubes->shadow_face.clear();
        for (int32_t i = 0; i < view.cube_count; i++) {
            cubes->shadow_face.push_back(cubes->shadow_cubes[static_cast<size_t>(view.cubes[i])]);
        }
        cubes->draw_refs(cubes->shadow_face, MTR_LAYER_SOLID, cubes->shadow_origin);
        return MTR_OK;
    });
}

int32_t mtr_cubes_draw_proxies(mtr_cubes* cubes, const float color[3]) {
    if (cubes == nullptr || color == nullptr) return fail(MTR_ERR_ARG, "null cubes or colour");
    if (const int32_t e = require_gl(cubes->context); e != MTR_OK) return e;
    StateGuard guard("terrain stand-ins", mason::kResetsObjects, mason::kLeavesRaster);
    return contained([&] {
        std::vector<float>& corners = cubes->proxies.corners();
        corners.clear();
        const int64_t* eye = cubes->camera_cube;
        for (int32_t i = 0; i < cubes->missing; i++) {
            const int64_t* at = cubes->missing_xyz.data() + static_cast<size_t>(i) * 3;
            if (std::equal(at, at + 3, eye)) continue;  // never box the camera in
            // A walk stretched down to far terrain also reaches past the render distance.
            if (std::abs(at[0] - eye[0]) > cubes->radius_cubes || std::abs(at[2] - eye[2]) > cubes->radius_cubes) continue;
            // Far terrain draws this column.
            if (cubes->handover && cubes->ready_columns.find(at[0], 0, at[2]) == nullptr) continue;
            ProxyBoxes::add(corners, relative(at[0] * kCubeBlocks, cubes->origin.x),
                            relative(at[1] * kCubeBlocks, cubes->origin.y), relative(at[2] * kCubeBlocks, cubes->origin.z));
        }
        if (corners.empty()) return 0;
        if (!cubes->proxies.draw(cubes->view_projection, color)) return static_cast<int32_t>(MTR_ERR_GL);
        return static_cast<int32_t>(corners.size() / 24);
    });
}

int32_t mtr_cubes_stats_of(mtr_cubes* cubes, mtr_cubes_stats* out) {
    if (cubes == nullptr || out == nullptr) return fail(MTR_ERR_ARG, "null cubes or output");
    *out = mtr_cubes_stats{};
    out->uploads = cubes->uploads;
    out->drops = cubes->drops;
    out->failures = cubes->failures;
    for (int l = 0; l < MTR_LAYERS; l++) {
        out->layer_regions[l] = static_cast<int32_t>(cubes->layers[l].regions().size());
        for (const Region* r : cubes->layers[l].regions()) {
            out->layer_bytes[l] += r->bytes();
            out->layer_meshes[l] += r->command_count();
        }
    }
    out->cubes = static_cast<int32_t>(cubes->live.size());
    out->gpu_cull = cubes->culler_refused ? -1 : cubes->culler != nullptr ? 1 : 0;
    out->draws = cubes->last.draws;
    out->commands = cubes->last.commands;
    out->gpu_draws = cubes->last.gpu_draws;
    out->gpu_commands = cubes->last.gpu_commands;
    out->regions_skipped = cubes->last.regions_skipped;
    out->hidden = cubes->last.hidden;
    out->occlusion = cubes->culler != nullptr ? mcl_hiz(cubes->culler) : 0;
    out->occlusion_skipped = cubes->occlusion_skipped ? 1 : 0;
    out->early_commands = cubes->last.early;
    out->late_commands = cubes->last.late;
    out->gpu_frame = cubes->gpu_stats.frame;
    out->early_drawn = cubes->gpu_stats.early_drawn;
    out->tested = cubes->gpu_stats.tested;
    out->occluded = cubes->gpu_stats.occluded;
    out->late_drawn = cubes->gpu_stats.late_drawn;
    return MTR_OK;
}

}  // extern "C"
