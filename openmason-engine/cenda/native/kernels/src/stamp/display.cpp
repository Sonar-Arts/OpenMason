// The meshes that show one block outside the world.

#include "stamp.hpp"

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include <algorithm>
#include <limits>
#include <new>

struct mbs_display {
    cenda::gl::GLuint vertex_array = 0, vertices = 0, elements = 0;
    cenda::gl::GLsizei count = 0;
};

namespace mason::stamp {

namespace {

namespace gl = cenda::gl;

constexpr size_t kFloats = 6;  // a vertex: x y z u v layer

// The unit cube, a quad a side: bottom left, bottom right, top right, top left seen from outside.
constexpr float kCube[kSides][4][3] = {
    {{-0.5F, 0.5F, 0.5F}, {0.5F, 0.5F, 0.5F}, {0.5F, 0.5F, -0.5F}, {-0.5F, 0.5F, -0.5F}},
    {{-0.5F, -0.5F, -0.5F}, {0.5F, -0.5F, -0.5F}, {0.5F, -0.5F, 0.5F}, {-0.5F, -0.5F, 0.5F}},
    {{0.5F, -0.5F, -0.5F}, {-0.5F, -0.5F, -0.5F}, {-0.5F, 0.5F, -0.5F}, {0.5F, 0.5F, -0.5F}},
    {{-0.5F, -0.5F, 0.5F}, {0.5F, -0.5F, 0.5F}, {0.5F, 0.5F, 0.5F}, {-0.5F, 0.5F, 0.5F}},
    {{0.5F, -0.5F, 0.5F}, {0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}},
    {{-0.5F, -0.5F, -0.5F}, {-0.5F, -0.5F, 0.5F}, {-0.5F, 0.5F, 0.5F}, {-0.5F, 0.5F, -0.5F}}};
constexpr float kCorner[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};  // a layer's first row is its top

// Centred, and scaled alike on every axis to fit: a model may be drawn in any size.
struct Fit {
    std::array<float, 3> centre{};
    float scale = 1.0F;

    explicit Fit(const mbs_mesh& mesh) {
        std::array<float, 3> low{}, high{};
        low.fill(std::numeric_limits<float>::infinity());
        high.fill(-std::numeric_limits<float>::infinity());
        for (int32_t i = 0; i < mesh.vertex_count * 3; i++) {
            const auto k = static_cast<size_t>(i % 3);
            low[k] = std::min(low[k], mesh.positions[i]);
            high[k] = std::max(high[k], mesh.positions[i]);
        }
        float most = std::max(high[0] - low[0], std::max(high[1] - low[1], high[2] - low[2]));
        if (most <= 0.0001F) most = 1.0F;
        scale = 1.0F / most;
        for (size_t k = 0; k < 3; k++) centre[k] = (low[k] + high[k]) * 0.5F;
    }

    void add(std::vector<float>& out, const float* position, const float* uv, float layer) const {
        for (size_t k = 0; k < 3; k++) out.push_back((position[k] - centre[k]) * scale);
        out.push_back(uv == nullptr ? 0.0F : uv[0]);
        out.push_back(uv == nullptr ? 0.0F : uv[1]);
        out.push_back(layer);
    }
};

std::vector<float> model_vertices(const mbs_mesh& mesh, const mbs_layers& layers, uint32_t flags) {
    const Fit fit(mesh);
    std::vector<float> out;
    if ((flags & MBS_ONE_LAYER) != 0) {
        const auto layer = static_cast<float>(side_layer(layers, kTop));
        out.reserve(static_cast<size_t>(mesh.vertex_count) * kFloats);
        for (int32_t i = 0; i < mesh.vertex_count; i++) {
            fit.add(out, mesh.positions + i * 3, mesh.uvs == nullptr ? nullptr : mesh.uvs + i * 2, layer);
        }
        return out;
    }
    // Each triangle has the layer it has in the world.
    const Faces faces = classify(mesh, 0.0F);
    out.reserve(faces.vertices.size() * kFloats);
    for (size_t t = 0; t < faces.triangles(); t++) {
        const bool own = !faces.flush[t] && mesh.triangle_faces != nullptr;
        const auto layer = static_cast<float>(own ? authored_layer(layers, mesh.triangle_faces[t], faces.side[t])
                                                  : side_layer(layers, faces.side[t]));
        for (size_t c = 0; c < 3; c++) fit.add(out, faces.vertices[t * 3 + c].position, faces.vertices[t * 3 + c].uv, layer);
    }
    return out;
}

mbs_display* upload(const std::vector<float>& vertices, const std::vector<int32_t>& indices) {
    if (!cenda::render::require_gl()) {
        fail(MBS_ERR_GL, cenda::render::last_error());
        return nullptr;
    }
    const gl::Api& g = gl::api();
    const StateGuard guard("block display mesh");
    gl::GLint array = 0, buffer = 0;
    g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &array);
    g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &buffer);
    auto made = std::make_unique<mbs_display>();
    g.glGenVertexArrays(1, &made->vertex_array);
    g.glGenBuffers(1, &made->vertices);
    g.glGenBuffers(1, &made->elements);
    g.glBindVertexArray(made->vertex_array);
    g.glBindBuffer(gl::ARRAY_BUFFER, made->vertices);
    g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(),
                   gl::STATIC_DRAW);
    g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER, made->elements);
    g.glBufferData(gl::ELEMENT_ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(indices.size() * sizeof(int32_t)), indices.data(),
                   gl::STATIC_DRAW);
    struct Attribute {
        gl::GLuint index;
        gl::GLint size;
        size_t first;
    };
    for (const Attribute& a : {Attribute{0, 3, 0}, Attribute{1, 2, 3}, Attribute{4, 1, 5}}) {
        g.glVertexAttribPointer(a.index, a.size, gl::FLOAT, gl::FALSE_, static_cast<gl::GLsizei>(kFloats * sizeof(float)),
                                reinterpret_cast<const void*>(a.first * sizeof(float)));
        g.glEnableVertexAttribArray(a.index);
    }
    g.glBindVertexArray(static_cast<gl::GLuint>(array));
    g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(buffer));
    made->count = static_cast<gl::GLsizei>(indices.size());
    return made.release();
}

template <typename F>
mbs_display* made(F&& f) {
    try {
        return f();
    } catch (const std::exception& e) {
        fail(MBS_ERR_MEMORY, e.what());
        return nullptr;
    }
}

}  // namespace

}  // namespace mason::stamp

using namespace mason::stamp;

extern "C" {

int32_t mbs_display_vertices(const mbs_mesh* mesh, const mbs_layers* layers, uint32_t flags, float* out, int32_t cap) {
    if (const char* why = problem(mesh); why != nullptr) return fail(MBS_ERR_ARG, why);
    if (const char* why = problem(layers); why != nullptr) return fail(MBS_ERR_ARG, why);
    return guarded([&] {
        const std::vector<float> v = model_vertices(*mesh, *layers, flags);
        const size_t room = out == nullptr || cap <= 0 ? 0 : static_cast<size_t>(cap) * kFloats;
        std::copy_n(v.begin(), std::min(v.size(), room), out);
        return static_cast<int32_t>(v.size() / kFloats);
    });
}

mbs_display* mbs_display_model(const mbs_mesh* mesh, const mbs_layers* layers, uint32_t flags) {
    const char* why = problem(mesh);
    if (why == nullptr) why = problem(layers);
    if (why != nullptr) {
        fail(MBS_ERR_ARG, why);
        return nullptr;
    }
    return made([&] {
        std::vector<int32_t> indices(mesh->indices, mesh->indices + mesh->index_count);
        if ((flags & MBS_ONE_LAYER) == 0) {
            for (size_t i = 0; i < indices.size(); i++) indices[i] = static_cast<int32_t>(i);
        }
        return upload(model_vertices(*mesh, *layers, flags), indices);
    });
}

mbs_display* mbs_display_cube(const int32_t layers[6]) {
    if (layers == nullptr) {
        fail(MBS_ERR_ARG, "no layers");
        return nullptr;
    }
    return made([&] {
        std::vector<float> vertices;
        std::vector<int32_t> indices;
        // Leaves are blended without being sorted, so the order of the sides shows in their icons.
        for (const int32_t side : {kNorth, kSouth, kWest, kEast, kTop, kBottom}) {
            const auto first = static_cast<int32_t>(vertices.size() / kFloats);
            for (size_t c = 0; c < 4; c++) {
                vertices.insert(vertices.end(), kCube[side][c], kCube[side][c] + 3);
                vertices.insert(vertices.end(), kCorner[c], kCorner[c] + 2);
                vertices.push_back(static_cast<float>(layers[side]));
            }
            for (const int32_t c : {0, 1, 2, 2, 3, 0}) indices.push_back(first + c);
        }
        return upload(vertices, indices);
    });
}

int32_t mbs_display_draw(const mbs_display* display) {
    if (display == nullptr) return fail(MBS_ERR_ARG, "null mesh");
    const mason::StateGuard guard("block display draw", mason::kResetsVertexArray);
    namespace gl = cenda::gl;
    const gl::Api& g = gl::api();
    g.glBindVertexArray(display->vertex_array);
    g.glDrawElements(gl::TRIANGLES, display->count, gl::UNSIGNED_INT, nullptr);
    g.glBindVertexArray(0);
    return MBS_OK;
}

void mbs_display_destroy(mbs_display* display) {
    if (display == nullptr) return;
    if (cenda::gl::loaded()) {
        const cenda::gl::Api& g = cenda::gl::api();
        g.glDeleteVertexArrays(1, &display->vertex_array);
        g.glDeleteBuffers(1, &display->vertices);
        g.glDeleteBuffers(1, &display->elements);
    }
    delete display;
}

}  // extern "C"
