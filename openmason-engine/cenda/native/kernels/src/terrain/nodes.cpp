// The octree LOD's meshes on the GPU (mtr_nodes, mason/terrain.h). All nodes share a few buffers of quads; each
// node's corner reaches the shader as vertex attribute 5, read per draw command (GL 4.3) or set per draw.

#include "../render/gl_guard.hpp"
#include "abi.hpp"
#include "region.hpp"

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace mason::terrain;
using mason::StateGuard;

namespace {

constexpr int32_t kQuadBytes = 16;
constexpr gl::GLuint kOrigin = 5;
// Past this many quads (64 MiB) meshes go to another buffer. A sparse one has all of that reserved from the start: moving
// tens of MiB to a larger buffer takes 15 ms of one frame.
constexpr int64_t kPageQuads = int64_t{4} << 20;
constexpr uint32_t kDrawResets =
    mason::kResetsVertexArray | mason::kResetsActiveTexture | mason::kResetsBuffers | mason::kResetsTextures;

struct NodeKey {
    int32_t level;
    cenda::Int3 at;
    bool operator==(const NodeKey&) const = default;
};
struct NodeKeyHash {
    size_t operator()(const NodeKey& k) const {
        return static_cast<size_t>(cenda::mix64(cenda::hash3(k.at.x, k.at.y, k.at.z) + static_cast<uint64_t>(k.level)));
    }
};

// One buffer of quads and the texture the shader reads it through.
struct Page {
    BufferArena quads;
    gl::GLuint texture = 0;
    int32_t pointed = -1;

    Page(Context& context, const mvr_arena& policy) : quads(context, kQuadBytes, policy.vertex_bytes, policy, 1, kPageQuads * kQuadBytes) {}
    ~Page() {
        if (texture != 0) gl::api().glDeleteTextures(1, &texture);
    }
    // On the active unit.
    void bind() {
        const gl::Api& g = gl::api();
        if (texture == 0) g.glGenTextures(1, &texture);
        g.glBindTexture(gl::TEXTURE_BUFFER, texture);
        if (pointed != quads.generation()) {
            g.glTexBuffer(gl::TEXTURE_BUFFER, gl::RGBA32UI, quads.buffer());
            pointed = quads.generation();
        }
    }
};

struct Quads {
    Page* page = nullptr;
    Segment* segment = nullptr;
};

struct Node {
    int32_t level = 0;
    Origin corner;
    Quads parts[2];  // MTR_NODES_*
    Box box{};       // blocks, from the corner
    float fade = 0;
    bool hiding = false;
    float hold = 0;
};

struct Command {  // DrawElementsIndirectCommand
    uint32_t count;
    uint32_t instances;
    uint32_t first_index;
    int32_t base_vertex;
    uint32_t base_instance;
};

// The solid nodes of one layer: a run of commands per page.
struct Solid {
    struct Run {
        Page* page;
        int32_t first;
        int32_t count;
    };
    std::vector<Run> runs;
};

}  // namespace

struct mtr_nodes {
    mtr_nodes(Context& c, float fade, float hold) : context(c), fade_per_second(fade), hold_seconds(hold) {
        mvr_pool_arena(MVR_LOD_TERRAIN, &policy);
    }
    ~mtr_nodes() {
        nodes.clear();
        if (context.dry || !gl::loaded()) return;
        const gl::Api& g = gl::api();
        for (gl::GLuint& id : vertex_arrays) {
            if (id != 0) g.glDeleteVertexArrays(1, &id);
        }
        if (stream[0] != 0) g.glDeleteBuffers(2, stream);
    }
    mtr_nodes(const mtr_nodes&) = delete;
    mtr_nodes& operator=(const mtr_nodes&) = delete;

    Context& context;
    float fade_per_second;
    float hold_seconds;
    mvr_arena policy{};
    std::vector<std::unique_ptr<Page>> pages;
    std::unordered_map<NodeKey, Node, NodeKeyHash> nodes;
    int64_t uploads = 0;

    // The view.
    Origin origin;
    std::vector<Node*> seen;
    std::vector<std::pair<float, Node*>> order;
    std::vector<Command> commands;
    std::vector<float> corners;  // vec4 a command
    Solid solid[2];
    bool streamed = false;
    int32_t drawn = 0;
    int32_t culled = 0;
    int32_t draws = 0;

    // [0] attribute 5 per draw command, [1] attribute 5 set by hand.
    gl::GLuint vertex_arrays[2] = {0, 0};
    gl::GLuint stream[2] = {0, 0};  // commands, corners

    bool place(Quads& part, const void* data, int32_t count) {
        if (count <= 0) return true;
        for (auto& page : pages) {
            if (Segment* s = page->quads.add(data, count, kPageQuads)) {
                part = {page.get(), s};
                return true;
            }
        }
        auto page = std::make_unique<Page>(context, policy);
        Segment* s = page->quads.add(data, count);
        if (s == nullptr) return false;
        part = {page.get(), s};
        pages.push_back(std::move(page));
        return true;
    }

    static void release(Node& n) {
        for (Quads& part : n.parts) {
            if (part.segment != nullptr) part.page->quads.remove(part.segment);
            part = {};
        }
    }

    void forget_view() {
        seen.clear();
        commands.clear();
        corners.clear();
        solid[0].runs.clear();
        solid[1].runs.clear();
        streamed = false;
    }

    [[nodiscard]] static float tag(const Node& n) { return -(4.0F + static_cast<float>(n.level)); }

    void collect(int32_t layer);
    void stream_view();
    void bind_vertex_array(int which);
};

// Runs of commands for the solid nodes of a layer, in the view's order within a page.
void mtr_nodes::collect(int32_t layer) {
    for (const auto& page : pages) {
        const auto first = static_cast<int32_t>(commands.size());
        for (const Node* n : seen) {
            const Quads& part = n->parts[layer];
            if (part.page != page.get() || n->fade < 1.0F) continue;
            for (int32_t at = 0; at < part.segment->length; at += kQuadsPerDraw) {
                commands.push_back({static_cast<uint32_t>(std::min(kQuadsPerDraw, part.segment->length - at) * 6), 1, 0,
                                    (part.segment->offset + at) * 4, static_cast<uint32_t>(commands.size())});
                corners.insert(corners.end(), {relative(n->corner.x, origin.x), relative(n->corner.y, origin.y),
                                               relative(n->corner.z, origin.z), tag(*n)});
            }
        }
        const auto count = static_cast<int32_t>(commands.size()) - first;
        if (count > 0) solid[layer].runs.push_back({page.get(), first, count});
    }
}

void mtr_nodes::stream_view() {
    if (streamed) return;
    streamed = true;
    const gl::Api& g = gl::api();
    if (stream[0] == 0) g.glGenBuffers(2, stream);
    // New storage every frame: the last frame's draws may still be reading the old.
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, stream[0]);
    g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(commands.size() * sizeof(Command)), commands.data(),
                   gl::STREAM_DRAW);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, stream[1]);
    g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(corners.size() * sizeof(float)), corners.data(),
                   gl::STREAM_DRAW);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

void mtr_nodes::bind_vertex_array(int which) {
    const gl::Api& g = gl::api();
    if (vertex_arrays[which] != 0) {
        g.glBindVertexArray(vertex_arrays[which]);
        return;
    }
    g.glGenVertexArrays(1, &vertex_arrays[which]);
    g.glBindVertexArray(vertex_arrays[which]);
    g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER, context.quad_indices(false));
    if (which != 0) return;
    g.glBindBuffer(gl::ARRAY_BUFFER, stream[1]);
    for (gl::GLuint location : {gl::GLuint{0}, kOrigin}) {  // 0: see Region::point_vertex_array
        g.glEnableVertexAttribArray(location);
        g.glVertexAttribPointer(location, 4, gl::FLOAT, gl::FALSE_, 16, nullptr);
        g.glVertexAttribDivisor(location, 1);
    }
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
}

extern "C" {

mtr_nodes* mtr_nodes_create(mtr_context* context, float fade_per_second, float hold_seconds) {
    if (context == nullptr || !(fade_per_second > 0) || !(hold_seconds >= 0)) {
        set_error("null context, or a fade or hold out of range");
        return nullptr;
    }
    mtr_nodes* nodes = nullptr;
    contained([&] {
        nodes = new mtr_nodes(context->state, fade_per_second, hold_seconds);
        return MTR_OK;
    });
    return nodes;
}

void mtr_nodes_destroy(mtr_nodes* nodes) { delete nodes; }

int32_t mtr_nodes_clear(mtr_nodes* nodes) {
    if (nodes == nullptr) return fail(MTR_ERR_ARG, "null nodes");
    nodes->forget_view();
    nodes->nodes.clear();
    nodes->pages.clear();
    return MTR_OK;
}

int32_t mtr_nodes_show(mtr_nodes* nodes, const cv_lod_mesh* mesh, int32_t snap) {
    if (nodes == nullptr || mesh == nullptr) return fail(MTR_ERR_ARG, "null nodes or mesh");
    if (!nodes->context.dry && !gl::loaded()) {
        return fail(MTR_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
    }
    StateGuard guard("node upload", mason::kResetsBuffers);
    return contained([&] {
        nodes->forget_view();  // it may name the mesh being replaced
        Node& n = nodes->nodes[NodeKey{mesh->level, {mesh->nx, mesh->ny, mesh->nz}}];
        mtr_nodes::release(n);
        n.level = mesh->level;
        n.corner = origin_of(mesh->origin);
        n.hiding = false;
        n.hold = 0;
        if (snap != 0) n.fade = 1;
        const auto cell = static_cast<float>(mesh->cell_size);
        for (int a = 0; a < 3; a++) {
            n.box.min[a] = mesh->aabb_min[a] * cell;
            n.box.max[a] = mesh->aabb_max[a] * cell;
        }
        nodes->uploads++;
        const bool ok = nodes->place(n.parts[MTR_NODES_TERRAIN], mesh->quads, mesh->quad_count)
                        && nodes->place(n.parts[MTR_NODES_WATER], mesh->water, mesh->water_count);
        return ok ? static_cast<int32_t>(MTR_OK) : static_cast<int32_t>(MTR_ERR_GL);
    });
}

int32_t mtr_nodes_hide(mtr_nodes* nodes, int32_t level, int64_t nx, int64_t ny, int64_t nz) {
    if (nodes == nullptr) return fail(MTR_ERR_ARG, "null nodes");
    auto at = nodes->nodes.find(NodeKey{level, {nx, ny, nz}});
    if (at == nodes->nodes.end() || at->second.hiding) return MTR_OK;
    at->second.hiding = true;
    at->second.hold = at->second.fade > 0 ? nodes->hold_seconds : 0;
    return MTR_OK;
}

int32_t mtr_nodes_view(mtr_nodes* nodes, const float view_projection[16], const int64_t origin[3], float seconds,
                       int32_t sorted) {
    if (nodes == nullptr || view_projection == nullptr || origin == nullptr) {
        return fail(MTR_ERR_ARG, "null nodes, matrix or origin");
    }
    StateGuard guard("node trim", mason::kResetsBuffers);
    return contained([&] {
        nodes->forget_view();
        nodes->origin = origin_of(origin);
        nodes->drawn = nodes->culled = nodes->draws = 0;
        nodes->order.clear();
        const Frustum frustum(view_projection);
        for (auto at = nodes->nodes.begin(); at != nodes->nodes.end();) {
            Node& n = at->second;
            if (n.hiding && n.hold <= 0) {
                mtr_nodes::release(n);
                at = nodes->nodes.erase(at);
                continue;
            }
            ++at;
            if (n.hiding) {
                n.hold -= seconds;
            } else {
                n.fade = std::min(1.0F, n.fade + seconds * nodes->fade_per_second);
            }
            const bool terrain = n.parts[MTR_NODES_TERRAIN].segment != nullptr;
            if (n.fade <= 0 || (!terrain && n.parts[MTR_NODES_WATER].segment == nullptr)) continue;
            const float corner[3] = {relative(n.corner.x, nodes->origin.x), relative(n.corner.y, nodes->origin.y),
                                     relative(n.corner.z, nodes->origin.z)};
            if (!frustum.sees(corner, n.box.min, n.box.max)) {
                nodes->culled++;
                continue;
            }
            nodes->drawn += terrain ? 1 : 0;
            float distance = 0;  // from the render origin, next to the camera
            for (int a = 0; a < 3; a++) {
                const float d = corner[a] + (n.box.min[a] + n.box.max[a]) * 0.5F;
                distance += d * d;
            }
            nodes->order.emplace_back(distance, &n);
        }
        if (sorted != 0) {
            std::sort(nodes->order.begin(), nodes->order.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
        }
        for (const auto& [distance, n] : nodes->order) nodes->seen.push_back(n);
        // Buffers nothing lies in go, one other gives memory back.
        std::erase_if(nodes->pages, [](const std::unique_ptr<Page>& p) { return p->quads.layout().used() == 0; });
        for (const auto& page : nodes->pages) {
            if (page->quads.trim()) break;
        }
        nodes->collect(MTR_NODES_TERRAIN);
        nodes->collect(MTR_NODES_WATER);
        return static_cast<int32_t>(nodes->seen.size());
    });
}

int32_t mtr_nodes_draw_solid(mtr_nodes* nodes, int32_t layer) {
    if (nodes == nullptr || (layer != MTR_NODES_TERRAIN && layer != MTR_NODES_WATER)) {
        return fail(MTR_ERR_ARG, "null nodes or an unknown layer");
    }
    const Solid& solid = nodes->solid[layer];
    if (solid.runs.empty()) return MTR_OK;
    if (const int32_t e = require_gl(nodes->context); e != MTR_OK) return e;
    StateGuard guard("nodes", kDrawResets);
    return contained([&] {
        const gl::Api& g = gl::api();
        const gl::Api43* indirect = gl::api43();
        if (indirect != nullptr) {
            nodes->stream_view();
            nodes->bind_vertex_array(0);
            g.glBindBuffer(gl::DRAW_INDIRECT_BUFFER, nodes->stream[0]);
        } else {
            nodes->bind_vertex_array(1);
        }
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(nodes->context.quad_unit));
        for (const Solid::Run& run : solid.runs) {
            run.page->bind();
            if (indirect != nullptr) {
                const auto offset = static_cast<intptr_t>(run.first) * static_cast<intptr_t>(sizeof(Command));
                // NOLINTNEXTLINE(performance-no-int-to-ptr): GL takes the offset as a pointer
                indirect->glMultiDrawElementsIndirect(gl::TRIANGLES, gl::UNSIGNED_SHORT,
                                                      reinterpret_cast<const void*>(offset), run.count, 0);
                nodes->draws++;
                continue;
            }
            for (int32_t i = run.first; i < run.first + run.count; i++) {
                const Command& c = nodes->commands[static_cast<size_t>(i)];
                const float* corner = nodes->corners.data() + static_cast<size_t>(i) * 4;
                g.glVertexAttrib4f(kOrigin, corner[0], corner[1], corner[2], corner[3]);
                g.glDrawElementsBaseVertex(gl::TRIANGLES, static_cast<gl::GLsizei>(c.count), gl::UNSIGNED_SHORT, nullptr,
                                           c.base_vertex);
                nodes->draws++;
            }
        }
        if (indirect != nullptr) {
            g.glBindBuffer(gl::DRAW_INDIRECT_BUFFER, 0);
        } else {
            g.glVertexAttrib4f(kOrigin, 0, 0, 0, 1);  // what vertex arrays without the attribute rely on
        }
        end_draws(nodes->context);
        return MTR_OK;
    });
}

int32_t mtr_nodes_draw_fading(mtr_nodes* nodes, int32_t layer, int32_t fade_uniform) {
    if (nodes == nullptr || (layer != MTR_NODES_TERRAIN && layer != MTR_NODES_WATER)) {
        return fail(MTR_ERR_ARG, "null nodes or an unknown layer");
    }
    auto fading = [layer](const Node* n) { return n->fade < 1.0F && n->parts[layer].segment != nullptr; };
    if (std::none_of(nodes->seen.begin(), nodes->seen.end(), fading)) return MTR_OK;
    if (const int32_t e = require_gl(nodes->context); e != MTR_OK) return e;
    StateGuard guard("fading nodes", kDrawResets);
    return contained([&] {
        const gl::Api& g = gl::api();
        nodes->bind_vertex_array(1);
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(nodes->context.quad_unit));
        for (const Node* n : nodes->seen) {
            if (!fading(n)) continue;
            const Quads& part = n->parts[layer];
            part.page->bind();
            g.glUniform1f(fade_uniform, n->fade);
            g.glVertexAttrib4f(kOrigin, relative(n->corner.x, nodes->origin.x), relative(n->corner.y, nodes->origin.y),
                               relative(n->corner.z, nodes->origin.z), mtr_nodes::tag(*n));
            for (int32_t at = 0; at < part.segment->length; at += kQuadsPerDraw) {
                g.glDrawElementsBaseVertex(gl::TRIANGLES, std::min(kQuadsPerDraw, part.segment->length - at) * 6,
                                           gl::UNSIGNED_SHORT, nullptr, (part.segment->offset + at) * 4);
                nodes->draws++;
            }
        }
        g.glUniform1f(fade_uniform, 1.0F);
        g.glVertexAttrib4f(kOrigin, 0, 0, 0, 1);
        end_draws(nodes->context);
        return MTR_OK;
    });
}

int32_t mtr_nodes_stats_of(const mtr_nodes* nodes, mtr_nodes_stats* out) {
    if (nodes == nullptr || out == nullptr) return fail(MTR_ERR_ARG, "null nodes or output");
    *out = mtr_nodes_stats{};
    for (const auto& page : nodes->pages) {
        out->bytes += page->quads.bytes();
        out->used_bytes += page->quads.layout().used() * kQuadBytes;
    }
    out->uploads = nodes->uploads;
    out->nodes = static_cast<int32_t>(nodes->nodes.size());
    out->drawn = nodes->drawn;
    out->culled = nodes->culled;
    out->draws = nodes->draws;
    for (const auto& [key, n] : nodes->nodes) out->per_level[std::clamp(key.level, 0, CV_LOD_MAX_LEVEL)]++;
    return MTR_OK;
}

}  // extern "C"
