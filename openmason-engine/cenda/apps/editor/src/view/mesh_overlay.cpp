#include "view/mesh_overlay.hpp"

#include "core/embedded.hpp"
#include "view/gl.hpp"
#include "view/program.hpp"

#include "cenda/model_mesh.h"
#include "mason/model_edit.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mason::editor {

namespace {

constexpr std::array<float, 4> kEdge{0.03f, 0.03f, 0.03f, 1.0f};
constexpr std::array<float, 4> kEdgeSelect{1.0f, 0.627f, 0.0f, 1.0f};
constexpr std::array<float, 4> kEdgeHover{1.0f, 0.78f, 0.3f, 1.0f};
constexpr std::array<float, 4> kVertex{0.0f, 0.0f, 0.0f, 1.0f};
constexpr std::array<float, 4> kVertexSelect{1.0f, 0.522f, 0.0f, 1.0f};
constexpr std::array<float, 4> kVertexHover{1.0f, 0.75f, 0.35f, 1.0f};
constexpr std::array<float, 4> kActive{1.0f, 1.0f, 1.0f, 1.0f};
constexpr std::array<float, 4> kFaceSelectFill{1.0f, 0.522f, 0.0f, 0.28f};
constexpr std::array<float, 4> kFaceActiveFill{1.0f, 1.0f, 1.0f, 0.18f};
constexpr std::array<float, 4> kFaceHoverFill{1.0f, 0.78f, 0.3f, 0.14f};
constexpr std::array<float, 4> kFaceSelectOutline{1.0f, 0.627f, 0.0f, 1.0f};
constexpr std::array<float, 4> kFaceHoverOutline{1.0f, 0.78f, 0.3f, 1.0f};
constexpr std::array<float, 4> kFaceDot{0.0f, 0.0f, 0.0f, 1.0f};
constexpr std::array<float, 4> kFaceDotSelect{1.0f, 0.522f, 0.0f, 1.0f};
constexpr std::array<float, 4> kSocketFill{0.35f, 0.80f, 0.95f, 0.18f};
constexpr std::array<float, 4> kSocketDot{0.35f, 0.80f, 0.95f, 1.0f};
constexpr std::array<float, 4> kTool{1.0f, 0.6f, 0.0f, 1.0f};
constexpr std::size_t kMostDots = 5000;  // of more faces the dots would hide the model

enum class BufferId {
    positions,
    edges,
    triangles,
    middles,
    used_vertices,
    face_ids,
    face_edges,
    selection,
    selection_edges,
    selection_triangles,
    tool_lines,
    tool_points,
    count
};

struct GpuBuffer {
    unsigned buffer = 0, texture = 0;
    std::size_t capacity = 0;
};

struct Program {
    unsigned id = 0;
    int mvp = -1, viewport = -1, width = -1, point_size = -1;
    int tool = -1, face = -1, single = -1, direct = -1;
    int first = -1, number = -1, number_count = -1;
    int vertex_count = -1, edge_count = -1, face_bound = -1;
    int selected_triangles = -1, first_triangle = -1, triangle_number_count = -1, triangle_count = -1;
    int color = -1;
};

struct LineParams {
    int count = 0, first = 0, number = -1, number_count = 0;
    bool tool = false, single = false, direct = false;
    float width = 1.5f;
    std::array<float, 4> color{};
};

struct PointParams {
    int count = 0, first = 0, number = -1, number_count = 0;
    bool tool = false, face = false, single = false, direct = false;
    float size = 5.0f;
    std::array<float, 4> color{};
};

struct FaceParams {
    int count = 0, first = 0, number_count = 0;
    bool selected_triangles = false;
    std::array<float, 4> color{};
};

std::int32_t count32(std::size_t n) { return static_cast<std::int32_t>(n); }

void bind_texture(int unit, unsigned texture) {
    glActiveTexture(GL_TEXTURE0 + static_cast<unsigned>(unit));
    glBindTexture(GL_TEXTURE_BUFFER, texture);
}

void make_buffer(GpuBuffer& b, GLenum format) {
    glGenBuffers(1, &b.buffer);
    glGenTextures(1, &b.texture);
    glBindBuffer(GL_TEXTURE_BUFFER, b.buffer);
    glBufferData(GL_TEXTURE_BUFFER, 16, nullptr, GL_DYNAMIC_DRAW);
    b.capacity = 16;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_BUFFER, b.texture);
    glTexBuffer(GL_TEXTURE_BUFFER, format, b.buffer);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
}

void replace(GpuBuffer& b, const void* data, std::size_t bytes) {
    glBindBuffer(GL_TEXTURE_BUFFER, b.buffer);
    if (bytes > b.capacity) {
        const std::size_t allocation = std::max<std::size_t>(bytes, std::size_t{16});
        glBufferData(GL_TEXTURE_BUFFER, static_cast<GLsizeiptr>(allocation), bytes ? data : nullptr, GL_DYNAMIC_DRAW);
        b.capacity = allocation;
    } else if (bytes) {
        glBufferSubData(GL_TEXTURE_BUFFER, 0, static_cast<GLsizeiptr>(bytes), data);
    }
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
}

template <typename T>
void replace_vector(GpuBuffer& b, const std::vector<T>& values) {
    const void* data = values.empty() ? nullptr : static_cast<const void*>(values.data());
    replace(b, data, values.size() * sizeof(T));
}

// The values are rgba32f records. Consecutive numbers share one upload.
void write_ranges(GpuBuffer& b, const std::vector<float>& values, const std::vector<std::int32_t>& numbers) {
    if (numbers.empty()) return;
    glBindBuffer(GL_TEXTURE_BUFFER, b.buffer);
    std::size_t first = 0;
    while (first < numbers.size()) {
        std::size_t last = first + 1;
        while (last < numbers.size() && static_cast<std::int64_t>(numbers[last - 1]) + 1 == numbers[last]) ++last;
        const std::size_t vertex = static_cast<std::size_t>(numbers[first]);
        const std::size_t offset = vertex * 4 * sizeof(float);
        const std::size_t bytes = (last - first) * 4 * sizeof(float);
        glBufferSubData(GL_TEXTURE_BUFFER, static_cast<GLsizeiptr>(offset), static_cast<GLsizeiptr>(bytes), values.data() + vertex * 4);
        first = last;
    }
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
}

void matrix(int location, const Mat4& m) { glUniformMatrix4fv(location, 1, GL_FALSE, m.data()); }
void color(int location, const std::array<float, 4>& c) { glUniform4f(location, c[0], c[1], c[2], c[3]); }

Program overlay_program(const char* what, const std::string& vertex, const std::string& fragment, bool round) {
    Program p;
    p.id = build_program(what, vertex, "", fragment);
    glUseProgram(p.id);
    const auto unit = [&p](const char* name, int value) { glUniform1i(glGetUniformLocation(p.id, name), value); };
    unit("u_round", round ? 1 : 0);
    unit("u_positions", 0);
    unit("u_edges", 1);
    unit("u_triangles", 2);
    unit("u_middles", 3);
    unit("u_numbers", 4);
    unit("u_triangleNumbers", 4);
    unit("u_toolLines", 5);
    unit("u_toolPoints", 6);
    p.mvp = glGetUniformLocation(p.id, "u_viewProjection");
    p.viewport = glGetUniformLocation(p.id, "u_viewport");
    p.width = glGetUniformLocation(p.id, "u_width");
    p.point_size = glGetUniformLocation(p.id, "u_pointSize");
    p.tool = glGetUniformLocation(p.id, "u_tool");
    p.face = glGetUniformLocation(p.id, "u_face");
    p.single = glGetUniformLocation(p.id, "u_single");
    p.direct = glGetUniformLocation(p.id, "u_direct");
    p.first = glGetUniformLocation(p.id, "u_first");
    p.number = glGetUniformLocation(p.id, "u_number");
    p.number_count = glGetUniformLocation(p.id, "u_numberCount");
    p.vertex_count = glGetUniformLocation(p.id, "u_vertexCount");
    p.edge_count = glGetUniformLocation(p.id, "u_edgeCount");
    p.face_bound = glGetUniformLocation(p.id, "u_faceBound");
    p.selected_triangles = glGetUniformLocation(p.id, "u_selectedTriangles");
    p.first_triangle = glGetUniformLocation(p.id, "u_firstTriangle");
    p.triangle_number_count = glGetUniformLocation(p.id, "u_triangleNumberCount");
    p.triangle_count = glGetUniformLocation(p.id, "u_triangleCount");
    p.color = glGetUniformLocation(p.id, "u_color");
    glUseProgram(0);
    return p;
}

LineParams line_params(int count, int number_count, float width, const std::array<float, 4>& c) {
    LineParams p;
    p.count = count;
    p.number_count = number_count;
    p.width = width;
    p.color = c;
    return p;
}

PointParams point_params(int count, int number_count, float size, const std::array<float, 4>& c) {
    PointParams p;
    p.count = count;
    p.number_count = number_count;
    p.size = size;
    p.color = c;
    return p;
}

FaceParams face_params(int count, int number_count, const std::array<float, 4>& c) {
    FaceParams p;
    p.count = count;
    p.number_count = number_count;
    p.color = c;
    return p;
}

}  // namespace

struct MeshOverlay::Gl {
    Program line_program, point_program, face_program;
    unsigned vao = 0;
    std::array<GpuBuffer, static_cast<std::size_t>(BufferId::count)> buffers{};

    const MeshDocument* owner_ = nullptr;
    const co_mesh* mesh_ = nullptr;
    bool initialized_ = false;
    std::int32_t vertex_count_ = 0, edge_count_ = 0, triangle_count_ = 0, face_bound_ = 0, face_total_ = 0;

    std::vector<float> positions_, middles_;
    std::vector<std::int32_t> edges_, triangles_, used_vertices_, face_ids_, face_edges_;
    std::vector<std::int32_t> loop_offsets_, loop_vertices_, face_slots_, face_ids_by_slot_;
    std::vector<std::int32_t> face_first_, face_triangle_count_, face_edge_first_, face_edge_count_;
    std::vector<std::uint8_t> vertex_used_, face_present_;

    bool selection_valid_ = false;
    std::uint64_t selection_version_ = 0;
    MeshMode selection_mode_ = MeshMode::none;
    const MeshDocument* selection_owner_ = nullptr;
    const co_mesh* selection_mesh_ = nullptr;
    std::vector<std::int32_t> selected_numbers_, selected_face_edges_, selected_triangles_;

    std::vector<std::array<Vec3, 2>> tool_lines_marks_;
    std::vector<Vec3> tool_points_marks_;
    std::int32_t tool_line_count_ = 0, tool_point_count_ = 0;

    Gl() {
        glGenVertexArrays(1, &vao);
        for (std::size_t i = 0; i < buffers.size(); ++i) {
            const bool floats = i == static_cast<std::size_t>(BufferId::positions) || i == static_cast<std::size_t>(BufferId::middles) ||
                                i == static_cast<std::size_t>(BufferId::tool_lines) || i == static_cast<std::size_t>(BufferId::tool_points);
            make_buffer(buffers[i], floats ? GL_RGBA32F : GL_R32I);
        }
    }

    ~Gl() {
        for (const unsigned p : {line_program.id, point_program.id, face_program.id}) {
            if (p) glDeleteProgram(p);
        }
        if (vao) glDeleteVertexArrays(1, &vao);
        for (auto& b : buffers) {
            if (b.texture) glDeleteTextures(1, &b.texture);
            if (b.buffer) glDeleteBuffers(1, &b.buffer);
        }
    }

    GpuBuffer& buffer(BufferId id) { return buffers[static_cast<std::size_t>(id)]; }
    const GpuBuffer& buffer(BufferId id) const { return buffers[static_cast<std::size_t>(id)]; }

    bool valid_vertex(std::int32_t id) const {
        return id >= 0 && id < vertex_count_ && static_cast<std::size_t>(id) < vertex_used_.size() && vertex_used_[static_cast<std::size_t>(id)] != 0;
    }

    bool valid_edge(std::int32_t id) const {
        if (id < 0 || id >= edge_count_ || edges_.size() < static_cast<std::size_t>(edge_count_) * 2) return false;
        const std::size_t at = static_cast<std::size_t>(id) * 2;
        return valid_vertex(edges_[at]) && valid_vertex(edges_[at + 1]);
    }

    bool valid_face(std::int32_t id) const {
        if (id < 0 || id >= face_bound_ || static_cast<std::size_t>(id) >= face_present_.size() || !face_present_[static_cast<std::size_t>(id)]) return false;
        const std::size_t at = static_cast<std::size_t>(id);
        if (at >= face_slots_.size()) return false;
        const std::int32_t slot = face_slots_[at];
        return slot >= 0 && static_cast<std::size_t>(slot) < face_ids_by_slot_.size() && face_ids_by_slot_[static_cast<std::size_t>(slot)] == id;
    }

    bool valid_middle(std::int32_t id) const {
        return valid_face(id) && static_cast<std::size_t>(id) * 4 + 3 < middles_.size() && middles_[static_cast<std::size_t>(id) * 4 + 3] >= 0.5f;
    }

    bool face_triangles(std::int32_t id, int& first, int& count) const {
        if (!valid_face(id)) return false;
        const std::size_t at = static_cast<std::size_t>(id);
        first = face_first_[at];
        count = face_triangle_count_[at];
        return first >= 0 && count > 0 && first < triangle_count_ && static_cast<std::int64_t>(first) + count <= triangle_count_;
    }

    bool face_outline(std::int32_t id, int& first, int& count) const {
        if (!valid_face(id)) return false;
        const std::size_t at = static_cast<std::size_t>(id);
        first = face_edge_first_[at];
        count = face_edge_count_[at];
        return first >= 0 && count > 0 && static_cast<std::int64_t>(first) + count <= static_cast<std::int64_t>(face_edges_.size());
    }

    void set_positions(const std::span<const float> xyz) {
        for (std::size_t v = 0; v < static_cast<std::size_t>(vertex_count_); ++v) {
            for (std::size_t k = 0; k < 3; ++k) positions_[v * 4 + k] = xyz[v * 3 + k];
            positions_[v * 4 + 3] = 1.0f;
        }
        replace_vector(buffer(BufferId::positions), positions_);
    }

    void refresh_middle(std::int32_t id) {
        if (!valid_face(id)) return;
        const std::size_t at = static_cast<std::size_t>(id);
        const std::size_t slot = static_cast<std::size_t>(face_slots_[at]);
        if (slot + 1 >= loop_offsets_.size()) return;
        const std::int32_t first = loop_offsets_[slot], last = loop_offsets_[slot + 1];
        if (first < 0 || last < first || static_cast<std::size_t>(last) > loop_vertices_.size()) return;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        std::size_t used = 0;
        for (std::size_t corner = static_cast<std::size_t>(first); corner < static_cast<std::size_t>(last); ++corner) {
            const std::int32_t v = loop_vertices_[corner];
            if (v < 0 || static_cast<std::size_t>(v) >= static_cast<std::size_t>(vertex_count_)) continue;
            x += positions_[static_cast<std::size_t>(v) * 4];
            y += positions_[static_cast<std::size_t>(v) * 4 + 1];
            z += positions_[static_cast<std::size_t>(v) * 4 + 2];
            ++used;
        }
        if (!used) {
            middles_[at * 4 + 3] = 0.0f;
            return;
        }
        const float divisor = static_cast<float>(used);
        middles_[at * 4] = x / divisor;
        middles_[at * 4 + 1] = y / divisor;
        middles_[at * 4 + 2] = z / divisor;
        middles_[at * 4 + 3] = 1.0f;
    }

    void refresh_all_middles() {
        for (const std::int32_t id : face_ids_) refresh_middle(id);
        replace_vector(buffer(BufferId::middles), middles_);
    }

    void rebuild(const MeshDocument& document);
    void move(const MeshDocument& document, const MeshDocument::Changes& changes);
    void rebuild_selection(const MeshMarks& marks);
    void update_tool(const MeshMarks& marks);
    void follow(const MeshDocument& document, const MeshDocument::Changes& changes);
    void draw(const Mat4& view, const Mat4& projection, const Mat4& placed, int width, int height, const MeshMarks& marks);

    void draw_line(const LineParams& p, const Mat4& mvp, int width, int height, BufferId numbers) {
        if (p.count <= 0) return;
        glUseProgram(line_program.id);
        matrix(line_program.mvp, mvp);
        glUniform2f(line_program.viewport, static_cast<float>(width), static_cast<float>(height));
        glUniform1f(line_program.width, p.width);
        glUniform1i(line_program.tool, p.tool ? 1 : 0);
        glUniform1i(line_program.single, p.single ? 1 : 0);
        glUniform1i(line_program.direct, p.direct ? 1 : 0);
        glUniform1i(line_program.first, p.first);
        glUniform1i(line_program.number, p.number);
        glUniform1i(line_program.number_count, p.number_count);
        glUniform1i(line_program.vertex_count, vertex_count_);
        glUniform1i(line_program.edge_count, edge_count_);
        color(line_program.color, p.color);
        bind_texture(4, buffer(numbers).texture);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(p.count));
    }

    void draw_point(const PointParams& p, const Mat4& mvp, BufferId numbers) {
        if (p.count <= 0) return;
        glEnable(GL_PROGRAM_POINT_SIZE);
        glUseProgram(point_program.id);
        matrix(point_program.mvp, mvp);
        glUniform1f(point_program.point_size, p.size);
        glUniform1i(point_program.tool, p.tool ? 1 : 0);
        glUniform1i(point_program.face, p.face ? 1 : 0);
        glUniform1i(point_program.single, p.single ? 1 : 0);
        glUniform1i(point_program.direct, p.direct ? 1 : 0);
        glUniform1i(point_program.first, p.first);
        glUniform1i(point_program.number, p.number);
        glUniform1i(point_program.number_count, p.number_count);
        glUniform1i(point_program.vertex_count, vertex_count_);
        glUniform1i(point_program.face_bound, face_bound_);
        color(point_program.color, p.color);
        bind_texture(4, buffer(numbers).texture);
        glDrawArraysInstanced(GL_POINTS, 0, 1, static_cast<GLsizei>(p.count));
    }

    void draw_face(const FaceParams& p, const Mat4& mvp, BufferId numbers) {
        if (p.count <= 0) return;
        glUseProgram(face_program.id);
        matrix(face_program.mvp, mvp);
        glUniform1i(face_program.selected_triangles, p.selected_triangles ? 1 : 0);
        glUniform1i(face_program.first_triangle, p.first);
        glUniform1i(face_program.triangle_number_count, p.number_count);
        glUniform1i(face_program.triangle_count, triangle_count_);
        glUniform1i(face_program.vertex_count, vertex_count_);
        color(face_program.color, p.color);
        bind_texture(4, buffer(numbers).texture);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 3, static_cast<GLsizei>(p.count));
    }
};

void MeshOverlay::Gl::rebuild(const MeshDocument& document) {
    owner_ = &document;
    mesh_ = document.derived();
    initialized_ = true;
    selection_valid_ = false;
    selected_numbers_.clear();
    selected_face_edges_.clear();
    selected_triangles_.clear();
    vertex_count_ = edge_count_ = triangle_count_ = face_bound_ = face_total_ = 0;
    positions_.clear();
    middles_.clear();
    edges_.clear();
    triangles_.clear();
    used_vertices_.clear();
    face_ids_.clear();
    face_edges_.clear();
    loop_offsets_.clear();
    loop_vertices_.clear();
    face_slots_.clear();
    face_ids_by_slot_.clear();
    face_first_.clear();
    face_triangle_count_.clear();
    face_edge_first_.clear();
    face_edge_count_.clear();
    vertex_used_.clear();
    face_present_.clear();

    const auto xyz = document.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    const auto edge = document.derived<std::int32_t>(CO_MESH_A_EDGE_VERTICES);
    const auto tri = document.derived<std::int32_t>(CO_MESH_A_TRI_INDICES);
    const auto tri_face = document.derived<std::int32_t>(CO_MESH_A_TRI_FACE_IDS);
    const auto loop_vertices = document.derived<std::int32_t>(CO_MESH_A_LOOP_VERTICES);
    const auto loop_offsets = document.derived<std::int32_t>(CO_MESH_A_LOOP_OFFSETS);
    const auto face_ids = document.derived<std::int32_t>(CO_MESH_A_FACE_IDS);
    const auto face_slots = document.derived<std::int32_t>(CO_MESH_A_FACE_SLOTS);
    const auto corner_edges = document.derived<std::int32_t>(CO_MESH_A_CORNER_EDGES);
    const auto corner_offsets = document.derived<std::int32_t>(CO_MESH_A_VERTEX_CORNER_OFFSETS);

    const std::size_t vertex_total = xyz.size() / 3, edge_total = edge.size() / 2, triangle_total = tri.size() / 3;
    vertex_count_ = count32(vertex_total);
    edge_count_ = count32(edge_total);
    triangle_count_ = count32(triangle_total);
    face_total_ = count32(face_ids.size());
    face_bound_ = count32(face_slots.size());
    if (mesh_) {
        co_mesh_info info{};
        if (co_mesh_info_get(mesh_, &info) == CO_OK && info.face_id_upper_bound > face_bound_) face_bound_ = info.face_id_upper_bound;
    }
    for (const std::int32_t id : face_ids) {
        if (id >= 0 && id < (1 << 26) && id >= face_bound_) face_bound_ = id + 1;
    }

    positions_.resize(vertex_total * 4);
    for (std::size_t v = 0; v < vertex_total; ++v) {
        for (std::size_t k = 0; k < 3; ++k) positions_[v * 4 + k] = xyz[v * 3 + k];
        positions_[v * 4 + 3] = 1.0f;
    }
    edges_.assign(edge.begin(), edge.end());
    loop_offsets_.assign(loop_offsets.begin(), loop_offsets.end());
    loop_vertices_.assign(loop_vertices.begin(), loop_vertices.end());
    face_slots_.assign(face_slots.begin(), face_slots.end());
    face_ids_by_slot_.assign(face_ids.begin(), face_ids.end());

    triangles_.assign(triangle_total * 3, -1);
    for (std::size_t i = 0; i < triangles_.size() && i < tri.size(); ++i) {
        const std::int32_t corner = tri[i];
        if (corner < 0 || static_cast<std::size_t>(corner) >= loop_vertices_.size()) continue;
        const std::int32_t v = loop_vertices_[static_cast<std::size_t>(corner)];
        if (v >= 0 && static_cast<std::size_t>(v) < vertex_total) triangles_[i] = v;
    }

    face_first_.assign(static_cast<std::size_t>(face_bound_), -1);
    face_triangle_count_.assign(static_cast<std::size_t>(face_bound_), 0);
    face_edge_first_.assign(static_cast<std::size_t>(face_bound_), -1);
    face_edge_count_.assign(static_cast<std::size_t>(face_bound_), 0);
    face_present_.assign(static_cast<std::size_t>(face_bound_), 0);
    middles_.assign(static_cast<std::size_t>(face_bound_) * 4, 0.0f);

    for (std::size_t slot = 0; slot < face_ids_by_slot_.size(); ++slot) {
        const std::int32_t id = face_ids_by_slot_[slot];
        if (id < 0 || id >= face_bound_ || slot + 1 >= loop_offsets_.size() || static_cast<std::size_t>(id) >= face_slots_.size() ||
            face_slots_[static_cast<std::size_t>(id)] != static_cast<std::int32_t>(slot))
            continue;
        const std::int32_t first = loop_offsets_[slot], last = loop_offsets_[slot + 1];
        if (first < 0 || last < first || static_cast<std::size_t>(last) > loop_vertices_.size()) continue;
        const std::size_t at = static_cast<std::size_t>(id);
        face_present_[at] = 1;
        face_ids_.push_back(id);

        float x = 0.0f, y = 0.0f, z = 0.0f;
        std::size_t used = 0;
        for (std::size_t corner = static_cast<std::size_t>(first); corner < static_cast<std::size_t>(last); ++corner) {
            const std::int32_t v = loop_vertices_[corner];
            if (v < 0 || static_cast<std::size_t>(v) >= vertex_total) continue;
            x += xyz[static_cast<std::size_t>(v) * 3];
            y += xyz[static_cast<std::size_t>(v) * 3 + 1];
            z += xyz[static_cast<std::size_t>(v) * 3 + 2];
            ++used;
        }
        if (used) {
            const float divisor = static_cast<float>(used);
            middles_[at * 4] = x / divisor;
            middles_[at * 4 + 1] = y / divisor;
            middles_[at * 4 + 2] = z / divisor;
            middles_[at * 4 + 3] = 1.0f;
        }

        face_edge_first_[at] = count32(face_edges_.size());
        for (std::size_t corner = static_cast<std::size_t>(first); corner < static_cast<std::size_t>(last); ++corner) {
            if (corner >= corner_edges.size()) break;
            const std::int32_t edge_id = corner_edges[corner];
            if (edge_id < 0 || static_cast<std::size_t>(edge_id) >= edge_total) continue;
            face_edges_.push_back(edge_id);
            ++face_edge_count_[at];
        }
    }

    if (tri_face.size() >= triangle_total) {
        for (std::size_t t = 0; t < triangle_total; ++t) {
            const std::int32_t id = tri_face[t];
            if (id < 0 || id >= face_bound_ || !face_present_[static_cast<std::size_t>(id)]) continue;
            const std::size_t at = static_cast<std::size_t>(id);
            if (face_first_[at] < 0) face_first_[at] = count32(t);
            ++face_triangle_count_[at];
        }
    }

    vertex_used_.assign(vertex_total, 0);
    if (corner_offsets.size() >= vertex_total + 1) {
        for (std::size_t v = 0; v < vertex_total; ++v) {
            const std::int32_t first = corner_offsets[v], last = corner_offsets[v + 1];
            if (first >= 0 && last > first && static_cast<std::size_t>(last) <= loop_vertices_.size()) vertex_used_[v] = 1;
        }
    } else {
        for (const std::int32_t v : loop_vertices_) {
            if (v >= 0 && static_cast<std::size_t>(v) < vertex_total) vertex_used_[static_cast<std::size_t>(v)] = 1;
        }
    }
    for (std::size_t v = 0; v < vertex_total; ++v) {
        if (vertex_used_[v]) used_vertices_.push_back(count32(v));
    }

    replace_vector(buffer(BufferId::positions), positions_);
    replace_vector(buffer(BufferId::edges), edges_);
    replace_vector(buffer(BufferId::triangles), triangles_);
    replace_vector(buffer(BufferId::middles), middles_);
    replace_vector(buffer(BufferId::used_vertices), used_vertices_);
    replace_vector(buffer(BufferId::face_ids), face_ids_);
    replace_vector(buffer(BufferId::face_edges), face_edges_);
}

void MeshOverlay::Gl::move(const MeshDocument& document, const MeshDocument::Changes& changes) {
    const auto xyz = document.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    if (xyz.size() / 3 != static_cast<std::size_t>(vertex_count_) || face_ids_by_slot_.size() != static_cast<std::size_t>(face_total_)) {
        rebuild(document);
        return;
    }
    if (changes.flags & MED_WHOLE) {
        set_positions(xyz);
        refresh_all_middles();
        return;
    }

    const auto moved_faces = document.derived<std::int32_t>(CO_MESH_A_MOVED_FACES);
    std::vector<std::int32_t> moved_vertices, moved_face_ids;
    for (const std::int32_t slot : moved_faces) {
        if (slot < 0 || static_cast<std::size_t>(slot) >= face_ids_by_slot_.size()) continue;
        const std::int32_t id = face_ids_by_slot_[static_cast<std::size_t>(slot)];
        if (!valid_face(id) || face_slots_[static_cast<std::size_t>(id)] != slot) continue;
        moved_face_ids.push_back(id);
        if (static_cast<std::size_t>(slot) + 1 >= loop_offsets_.size()) continue;
        const std::int32_t first = loop_offsets_[static_cast<std::size_t>(slot)], last = loop_offsets_[static_cast<std::size_t>(slot) + 1];
        if (first < 0 || last < first || static_cast<std::size_t>(last) > loop_vertices_.size()) continue;
        for (std::size_t corner = static_cast<std::size_t>(first); corner < static_cast<std::size_t>(last); ++corner) {
            const std::int32_t v = loop_vertices_[corner];
            if (valid_vertex(v)) moved_vertices.push_back(v);
        }
    }
    std::ranges::sort(moved_vertices);
    std::ranges::sort(moved_face_ids);
    moved_vertices.erase(std::ranges::unique(moved_vertices).begin(), moved_vertices.end());
    moved_face_ids.erase(std::ranges::unique(moved_face_ids).begin(), moved_face_ids.end());
    if (moved_vertices.empty() && moved_face_ids.empty()) return;

    // Scattering a large fraction of the mesh costs more than one whole upload.
    const bool many_vertices = moved_vertices.size() * 4 > static_cast<std::size_t>(vertex_count_);
    const bool many_faces = moved_face_ids.size() * 4 > static_cast<std::size_t>(face_total_);
    if (many_vertices || many_faces) {
        set_positions(xyz);
        refresh_all_middles();
        return;
    }
    for (const std::int32_t v : moved_vertices) {
        const std::size_t at = static_cast<std::size_t>(v);
        for (std::size_t k = 0; k < 3; ++k) positions_[at * 4 + k] = xyz[at * 3 + k];
        positions_[at * 4 + 3] = 1.0f;
    }
    write_ranges(buffer(BufferId::positions), positions_, moved_vertices);
    for (const std::int32_t id : moved_face_ids) refresh_middle(id);
    write_ranges(buffer(BufferId::middles), middles_, moved_face_ids);
}

void MeshOverlay::Gl::rebuild_selection(const MeshMarks& marks) {
    selected_numbers_.clear();
    selected_face_edges_.clear();
    selected_triangles_.clear();
    for (std::size_t i = 0; i < marks.chosen.size(); ++i) {
        // The last choice is active and gets its own white pass.
        if (i + 1 == marks.chosen.size()) continue;
        const std::int32_t id = marks.chosen[i];
        switch (marks.mode) {
            case MeshMode::vertices:
                if (valid_vertex(id)) selected_numbers_.push_back(id);
                break;
            case MeshMode::edges:
                if (valid_edge(id)) selected_numbers_.push_back(id);
                break;
            case MeshMode::faces: {
                if (!valid_face(id)) break;
                selected_numbers_.push_back(id);
                int first = 0, count = 0;
                if (face_triangles(id, first, count)) {
                    for (int t = first; t < first + count; ++t) selected_triangles_.push_back(t);
                }
                if (face_outline(id, first, count)) {
                    for (int e = first; e < first + count; ++e) selected_face_edges_.push_back(face_edges_[static_cast<std::size_t>(e)]);
                }
                break;
            }
            case MeshMode::none:
                break;
        }
    }
    replace_vector(buffer(BufferId::selection), selected_numbers_);
    replace_vector(buffer(BufferId::selection_edges), selected_face_edges_);
    replace_vector(buffer(BufferId::selection_triangles), selected_triangles_);
    selection_version_ = marks.version;
    selection_mode_ = marks.mode;
    selection_owner_ = owner_;
    selection_mesh_ = mesh_;
    selection_valid_ = true;
}

void MeshOverlay::Gl::update_tool(const MeshMarks& marks) {
    if (marks.lines != tool_lines_marks_) {
        std::vector<std::array<float, 4>> data;
        data.reserve(marks.lines.size() * 2);
        for (const auto& line : marks.lines) {
            for (const Vec3& p : line) data.push_back({p[0], p[1], p[2], 1.0f});
        }
        tool_lines_marks_ = marks.lines;
        tool_line_count_ = count32(data.size() / 2);
        replace_vector(buffer(BufferId::tool_lines), data);
    }
    if (marks.points != tool_points_marks_) {
        std::vector<std::array<float, 4>> data;
        data.reserve(marks.points.size());
        for (const Vec3& p : marks.points) data.push_back({p[0], p[1], p[2], 1.0f});
        tool_points_marks_ = marks.points;
        tool_point_count_ = count32(data.size());
        replace_vector(buffer(BufferId::tool_points), data);
    }
}

void MeshOverlay::Gl::follow(const MeshDocument& document, const MeshDocument::Changes& changes) {
    const co_mesh* current = document.derived();
    const bool another = !initialized_ || current != mesh_ || owner_ != &document;
    owner_ = &document;
    mesh_ = current;
    if (another || (changes.flags & (MED_DERIVED | MED_STALE | MED_TRIANGLES)) != 0) {
        rebuild(document);
        return;
    }
    if (changes.flags & MED_MOVED) move(document, changes);
}

void MeshOverlay::Gl::draw(const Mat4& view, const Mat4& projection, const Mat4& placed, int width, int height, const MeshMarks& marks) {
    if (vertex_count_ <= 0 || width <= 0 || height <= 0) return;
    if (!selection_valid_ || selection_version_ != marks.version || selection_mode_ != marks.mode || selection_owner_ != owner_ || selection_mesh_ != mesh_) {
        rebuild_selection(marks);
    }
    update_tool(marks);

    const Mat4 mvp = product(projection, product(view, placed));
    const float vertex_size = std::clamp(marks.vertex_size, 1.0f, 15.0f);
    const std::int32_t active = marks.chosen.empty() ? -1 : marks.chosen.back();
    const std::int32_t hovered = marks.hovered;
    const auto is_chosen = [&marks](std::int32_t id) {
        for (const std::int32_t chosen : marks.chosen) {
            if (chosen == id) return true;
        }
        return false;
    };
    const int face_edges_size = count32(face_edges_.size());
    const int selected_size = count32(selected_numbers_.size());
    const int selected_edges_size = count32(selected_face_edges_.size());
    const int selected_triangles_size = count32(selected_triangles_.size());

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_PROGRAM_POINT_SIZE);
    glDepthRange(0.0, 0.99999);
    glBindVertexArray(vao);
    bind_texture(0, buffer(BufferId::positions).texture);
    bind_texture(1, buffer(BufferId::edges).texture);
    bind_texture(2, buffer(BufferId::triangles).texture);
    bind_texture(3, buffer(BufferId::middles).texture);
    bind_texture(5, buffer(BufferId::tool_lines).texture);
    bind_texture(6, buffer(BufferId::tool_points).texture);

    // Translucent fills never write depth.
    if (marks.mode == MeshMode::faces) {
        glDepthMask(GL_FALSE);
        for (const std::int32_t face : marks.socketed) {
            int first = 0, count = 0;
            if (is_chosen(face) || face == hovered || !face_triangles(face, first, count)) continue;
            FaceParams p = face_params(count, triangle_count_, kSocketFill);
            p.first = first;
            draw_face(p, mvp, BufferId::selection);
        }
        if (selected_triangles_size > 0) {
            FaceParams p = face_params(selected_triangles_size, selected_triangles_size, kFaceSelectFill);
            p.selected_triangles = true;
            draw_face(p, mvp, BufferId::selection_triangles);
        }
        int first = 0, count = 0;
        if (face_triangles(active, first, count)) {
            FaceParams p = face_params(count, triangle_count_, kFaceActiveFill);
            p.first = first;
            draw_face(p, mvp, BufferId::selection);
        }
        if (!is_chosen(hovered) && face_triangles(hovered, first, count)) {
            FaceParams p = face_params(count, triangle_count_, kFaceHoverFill);
            p.first = first;
            draw_face(p, mvp, BufferId::selection);
        }
        glDepthMask(GL_TRUE);
    }

    if (marks.edges && edge_count_ > 0) {
        LineParams p = line_params(edge_count_, edge_count_, 1.5f, kEdge);
        p.direct = true;
        draw_line(p, mvp, width, height, BufferId::selection);
    }

    if (marks.mode == MeshMode::edges) {
        if (selected_size > 0) {
            LineParams p = line_params(selected_size, selected_size, 1.5f, kEdgeSelect);
            draw_line(p, mvp, width, height, BufferId::selection);
        }
        if (valid_edge(active)) {
            LineParams p = line_params(1, 1, 1.5f, kActive);
            p.single = true;
            p.number = active;
            draw_line(p, mvp, width, height, BufferId::selection);
        }
    } else if (marks.mode == MeshMode::faces) {
        if (selected_edges_size > 0) {
            LineParams p = line_params(selected_edges_size, selected_edges_size, 2.0f, kFaceSelectOutline);
            draw_line(p, mvp, width, height, BufferId::selection_edges);
        }
        int first = 0, count = 0;
        if (face_outline(active, first, count)) {
            LineParams p = line_params(count, face_edges_size, 2.0f, kActive);
            p.first = first;
            draw_line(p, mvp, width, height, BufferId::face_edges);
        }
    }

    if (marks.mode == MeshMode::vertices && !used_vertices_.empty()) {
        PointParams p = point_params(count32(used_vertices_.size()), count32(used_vertices_.size()), vertex_size, kVertex);
        draw_point(p, mvp, BufferId::used_vertices);
    }
    if (marks.mode == MeshMode::faces && !face_ids_.empty() && face_ids_.size() <= kMostDots) {
        PointParams p = point_params(count32(face_ids_.size()), count32(face_ids_.size()), 5.0f, kFaceDot);
        p.face = true;
        draw_point(p, mvp, BufferId::face_ids);
    }
    for (const std::int32_t face : marks.socketed) {
        if (marks.mode != MeshMode::faces || !valid_middle(face) || face_ids_.size() > kMostDots) continue;
        PointParams p = point_params(1, 1, 5.0f, kSocketDot);
        p.face = true;
        p.single = true;
        p.number = face;
        draw_point(p, mvp, BufferId::selection);
    }
    if (marks.mode == MeshMode::vertices && selected_size > 0) {
        PointParams p = point_params(selected_size, selected_size, vertex_size + 3.0f, kVertexSelect);
        draw_point(p, mvp, BufferId::selection);
    }
    if (marks.mode == MeshMode::vertices && valid_vertex(active)) {
        PointParams p = point_params(1, 1, vertex_size + 3.0f, kActive);
        p.single = true;
        p.number = active;
        draw_point(p, mvp, BufferId::selection);
    }
    if (marks.mode == MeshMode::faces && selected_size > 0 && face_ids_.size() <= kMostDots) {
        PointParams p = point_params(selected_size, selected_size, 5.0f, kFaceDotSelect);
        p.face = true;
        draw_point(p, mvp, BufferId::selection);
    }
    if (marks.mode == MeshMode::faces && valid_middle(active)) {
        PointParams p = point_params(1, 1, 5.0f, kActive);
        p.face = true;
        p.single = true;
        p.number = active;
        draw_point(p, mvp, BufferId::selection);
    }

    // Hover is last among the mesh marks. Java keeps the hovered face dot's baked colour and only enlarges it.
    if (marks.mode == MeshMode::vertices && valid_vertex(hovered) && !is_chosen(hovered)) {
        PointParams p = point_params(1, 1, vertex_size + 2.0f, kVertexHover);
        p.single = true;
        p.number = hovered;
        draw_point(p, mvp, BufferId::selection);
    } else if (marks.mode == MeshMode::edges && valid_edge(hovered)) {
        LineParams p = line_params(1, 1, 1.5f, kEdgeHover);
        p.single = true;
        p.number = hovered;
        draw_line(p, mvp, width, height, BufferId::selection);
    } else if (marks.mode == MeshMode::faces) {
        int first = 0, count = 0;
        if (face_outline(hovered, first, count)) {
            LineParams p = line_params(count, face_edges_size, 2.0f, kFaceHoverOutline);
            p.first = first;
            draw_line(p, mvp, width, height, BufferId::face_edges);
        }
        if (valid_middle(hovered)) {
            const std::array<float, 4> dot = is_chosen(hovered) ? (hovered == active ? kActive : kFaceDotSelect)
                                             : std::ranges::contains(marks.socketed, hovered) ? kSocketDot : kFaceDot;
            PointParams p = point_params(1, 1, 6.5f, dot);
            p.face = true;
            p.single = true;
            p.number = hovered;
            draw_point(p, mvp, BufferId::selection);
        }
    }

    if (tool_line_count_ > 0 || tool_point_count_ > 0) {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        if (tool_line_count_ > 0) {
            LineParams p = line_params(tool_line_count_, tool_line_count_, 2.0f, kTool);
            p.tool = true;
            p.direct = true;
            draw_line(p, mvp, width, height, BufferId::selection);
        }
        if (tool_point_count_ > 0) {
            PointParams p = point_params(tool_point_count_, tool_point_count_, 8.0f, kTool);
            p.tool = true;
            p.direct = true;
            draw_point(p, mvp, BufferId::selection);
        }
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
    }

    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_PROGRAM_POINT_SIZE);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthRange(0.0, 1.0);
    for (int unit = 0; unit <= 6; ++unit) {
        glActiveTexture(GL_TEXTURE0 + static_cast<unsigned>(unit));
        glBindTexture(GL_TEXTURE_BUFFER, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
}

MeshOverlay::MeshOverlay() : gl_(std::make_unique<Gl>()) {
    const std::string mark = shader_source("/shaders/editor/mesh_mark.frag");
    gl_->line_program = overlay_program("mesh lines", shader_source("/shaders/editor/mesh_line.vert"), mark, false);
    gl_->point_program = overlay_program("mesh points", shader_source("/shaders/editor/mesh_point.vert"), mark, true);
    gl_->face_program = overlay_program("mesh faces", shader_source("/shaders/editor/mesh_face.vert"), mark, false);
}

MeshOverlay::~MeshOverlay() = default;

void MeshOverlay::follow(const MeshDocument& document, const MeshDocument::Changes& changes) { gl_->follow(document, changes); }

void MeshOverlay::draw(const Mat4& view, const Mat4& projection, const Mat4& placed, int width, int height, const MeshMarks& marks) {
    gl_->draw(view, projection, placed, width, height, marks);
}

}  // namespace mason::editor
