#include "mesh.hpp"

#include "../render/gl_guard.hpp"

#include <algorithm>
#include <cstring>

using namespace mason::model_draw;
using mason::StateGuard;

namespace {

thread_local std::string g_error;

constexpr int64_t kPositionBytes = 12;
constexpr int64_t kUvBytes = 8;
constexpr int64_t kNormalBytes = 4;
constexpr int64_t kRangeBytes = 8;

// Building a mesh binds its vertex array and buffers; the host's vertex array goes back.
class VertexArrayScope {
public:
    explicit VertexArrayScope(unsigned array) {
        gl::api().glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &before_);
        gl::api().glBindVertexArray(array);
    }
    ~VertexArrayScope() { gl::api().glBindVertexArray(static_cast<gl::GLuint>(before_)); }
    VertexArrayScope(const VertexArrayScope&) = delete;
    VertexArrayScope& operator=(const VertexArrayScope&) = delete;

private:
    gl::GLint before_ = 0;
};

}  // namespace

namespace mason::model_draw {

void set_error(const std::string& text) { g_error = text; }

void BufferTexture::fill(const void* data, int64_t size, gl::GLenum format, gl::GLenum usage) {
    const gl::Api& g = gl::api();
    if (buffer == 0) {
        g.glGenBuffers(1, &buffer);
        g.glGenTextures(1, &texture);
    }
    // An empty list still needs a store to be read from.
    static constexpr uint32_t kNothing[4] = {0, 0, 0, 0};
    g.glBindBuffer(gl::TEXTURE_BUFFER, buffer);
    g.glBufferData(gl::TEXTURE_BUFFER, static_cast<gl::GLsizeiptr>(size > 0 ? size : 16), size > 0 ? data : kNothing, usage);
    gl::GLint bound = 0;
    g.glGetIntegerv(gl::TEXTURE_BINDING_BUFFER, &bound);
    g.glBindTexture(gl::TEXTURE_BUFFER, texture);
    g.glTexBuffer(gl::TEXTURE_BUFFER, format, buffer);
    g.glBindTexture(gl::TEXTURE_BUFFER, static_cast<gl::GLuint>(bound));
    g.glBindBuffer(gl::TEXTURE_BUFFER, 0);
    bytes = size;
}

void BufferTexture::destroy() {
    if (buffer == 0) return;
    gl::api().glDeleteTextures(1, &texture);
    gl::api().glDeleteBuffers(1, &buffer);
    *this = BufferTexture{};
}

}  // namespace mason::model_draw

mmd_mesh::~mmd_mesh() {
    if (vertex_array == 0) return;
    const gl::Api& g = gl::api();
    g.glDeleteVertexArrays(1, &vertex_array);
    for (unsigned* b : {&positions, &uvs, &normals, &elements, &skin, &morph_ranges}) {
        if (*b != 0) g.glDeleteBuffers(1, b);
    }
    for (BufferTexture& t : textures) t.destroy();
}

void mmd_mesh::ensure() {
    if (vertex_array != 0) return;
    const gl::Api& g = gl::api();
    g.glGenVertexArrays(1, &vertex_array);
    g.glGenBuffers(1, &positions);
    g.glGenBuffers(1, &uvs);
    g.glGenBuffers(1, &elements);
    const VertexArrayScope scope(vertex_array);
    g.glBindBuffer(gl::ARRAY_BUFFER, positions);
    g.glVertexAttribPointer(0, 3, gl::FLOAT, gl::FALSE_, 12, nullptr);
    g.glEnableVertexAttribArray(0);
    g.glBindBuffer(gl::ARRAY_BUFFER, uvs);
    g.glVertexAttribPointer(1, 2, gl::FLOAT, gl::FALSE_, 8, nullptr);
    g.glEnableVertexAttribArray(1);
    g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER, elements);
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
}

int32_t mmd_mesh::write(unsigned& buffer, int32_t& held, const void* data, int32_t first, int32_t count, int32_t total,
                        int32_t stride) {
    if (first < 0 || count < 0 || total < 0 || first > total - count || (count > 0 && data == nullptr)) {
        return fail(MMD_ERR_ARG, "a vertex range outside the mesh, or no data for it");
    }
    if (total != held && (first != 0 || count != total)) {
        return fail(MMD_ERR_ARG, "the mesh holds another number of vertices: send all of them");
    }
    const gl::Api& g = gl::api();
    ensure();
    if (buffer == 0) g.glGenBuffers(1, &buffer);
    const auto size = static_cast<gl::GLsizeiptr>(int64_t{count} * stride);
    g.glBindBuffer(gl::ARRAY_BUFFER, buffer);
    if (total != held) {
        g.glBufferData(gl::ARRAY_BUFFER, size, data, dynamic ? gl::DYNAMIC_DRAW : gl::STATIC_DRAW);
    } else if (count > 0) {
        g.glBufferSubData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(int64_t{first} * stride), size, data);
    }
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
    held = total;
    uploaded += size;
    return MMD_OK;
}

int64_t mmd_mesh::bytes() const {
    int64_t sum = position_count * kPositionBytes + uv_count * kUvBytes + normal_count * kNormalBytes
                + int64_t{index_count} * 4 + skin_count * kRangeBytes + (morphs != nullptr ? position_count * kRangeBytes : 0);
    for (const BufferTexture& t : textures) sum += t.bytes;
    return sum;
}

void mmd_mesh::rebuild_rings(const uint32_t* ranges, const uint16_t* influences, int32_t influence_count) {
    for (int t : {kRingRanges, kRingData, kRestPositions, kSkinRanges}) textures[t].destroy();
    const auto n = static_cast<int32_t>(rest.size() / 3);
    if (dynamic || ranges == nullptr || n == 0 || n != skin_count) return;
    const auto corners = static_cast<int32_t>(triangles.size());
    const int32_t size = cr_skin_normal_rings_size(rest.data(), n, triangles.data(), corners, ranges, influences,
                                                   influence_count);
    if (size <= 0) return;  // every patch moves with one matrix: the plain normal is exact
    std::vector<uint32_t> ring_ranges(static_cast<size_t>(n) * 2);
    std::vector<uint32_t> ring_data(static_cast<size_t>(size));
    if (cr_skin_normal_rings(rest.data(), n, triangles.data(), corners, ranges, influences, influence_count, size,
                             ring_ranges.data(), ring_data.data())
        != CR_OK) {
        return;
    }
    std::vector<float> points(static_cast<size_t>(n) * 4);
    for (size_t v = 0; v < static_cast<size_t>(n); v++) {
        std::copy_n(rest.data() + v * 3, 3, points.data() + v * 4);
        points[v * 4 + 3] = 1.0F;
    }
    textures[kRingRanges].fill(ring_ranges.data(), n * int64_t{8}, gl::RG32UI, gl::STATIC_DRAW);
    textures[kRingData].fill(ring_data.data(), size * int64_t{4}, gl::R32UI, gl::STATIC_DRAW);
    textures[kRestPositions].fill(points.data(), n * int64_t{16}, gl::RGBA32F, gl::STATIC_DRAW);
    textures[kSkinRanges].fill(ranges, n * int64_t{8}, gl::RG32UI, gl::STATIC_DRAW);
    uploaded += n * int64_t{32} + size * int64_t{4};
}

void mmd_mesh::drop_morphs() {
    for (int t : {kRecords, kRecordNormals, kWeights}) textures[t].destroy();
    morphs = nullptr;
    weights.clear();
}

void mmd_mesh::upload_weights(const float* given, int32_t count) {
    if (morphs == nullptr) return;
    if (given == nullptr) {
        given = defaults.data();
        count = static_cast<int32_t>(defaults.size());
    }
    cr_morphs_clamp_weights(morphs, given, count, weights.data());
    const gl::Api& g = gl::api();
    const auto size = static_cast<gl::GLsizeiptr>(weights.size() * sizeof(float));
    g.glBindBuffer(gl::TEXTURE_BUFFER, textures[kWeights].buffer);
    // A new store: a draw still reading the last weights is not waited for.
    g.glBufferData(gl::TEXTURE_BUFFER, size, weights.data(), gl::STREAM_DRAW);
    g.glBindBuffer(gl::TEXTURE_BUFFER, 0);
    uploaded += size;
}

extern "C" {

int32_t mmd_abi_version(void) { return MMD_ABI_VERSION; }

const char* mmd_last_error(void) { return g_error.c_str(); }

mmd_mesh* mmd_mesh_create(int32_t dynamic) {
    mmd_mesh* mesh = nullptr;
    contained([&] {
        mesh = new mmd_mesh(dynamic != 0);
        return MMD_OK;
    });
    return mesh;
}

void mmd_mesh_destroy(mmd_mesh* mesh) { delete mesh; }

int32_t mmd_mesh_positions(mmd_mesh* mesh, const float* xyz, int32_t first, int32_t count, int32_t total) {
    if (mesh == nullptr) return fail(MMD_ERR_ARG, "null mesh");
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    StateGuard guard("model upload", mason::kResetsBuffers);
    return contained([&] {
        const int32_t e = mesh->write(mesh->positions, mesh->position_count, xyz, first, count, total, kPositionBytes);
        if (e == MMD_OK && !mesh->dynamic) {
            mesh->rest.resize(static_cast<size_t>(total) * 3);
            if (count > 0) std::copy_n(xyz, static_cast<size_t>(count) * 3, mesh->rest.data() + static_cast<size_t>(first) * 3);
        }
        return e;
    });
}

int32_t mmd_mesh_uvs(mmd_mesh* mesh, const float* uv, int32_t first, int32_t count, int32_t total) {
    if (mesh == nullptr) return fail(MMD_ERR_ARG, "null mesh");
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    StateGuard guard("model upload", mason::kResetsBuffers);
    return contained([&] { return mesh->write(mesh->uvs, mesh->uv_count, uv, first, count, total, kUvBytes); });
}

int32_t mmd_mesh_normals(mmd_mesh* mesh, const int16_t* octahedral, int32_t first, int32_t count, int32_t total) {
    if (mesh == nullptr) return fail(MMD_ERR_ARG, "null mesh");
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    StateGuard guard("model upload", mason::kResetsBuffers);
    return contained([&] {
        const int32_t before = mesh->normal_count;
        const int32_t e = mesh->write(mesh->normals, mesh->normal_count, octahedral, first, count, total, kNormalBytes);
        if (e != MMD_OK || (before == 0) == (total == 0)) return e;
        const gl::Api& g = gl::api();
        const VertexArrayScope scope(mesh->vertex_array);
        if (total == 0) {
            g.glDisableVertexAttribArray(4);
            return e;
        }
        g.glBindBuffer(gl::ARRAY_BUFFER, mesh->normals);
        g.glVertexAttribIPointer(4, 2, gl::SHORT, 4, nullptr);
        g.glEnableVertexAttribArray(4);
        g.glBindBuffer(gl::ARRAY_BUFFER, 0);
        return e;
    });
}

int32_t mmd_mesh_indices(mmd_mesh* mesh, const int32_t* indices, int32_t count) {
    if (mesh == nullptr || count < 0 || (count > 0 && indices == nullptr)) return fail(MMD_ERR_ARG, "null mesh or indices");
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    StateGuard guard("model upload", mason::kResetsBuffers);
    return contained([&] {
        const gl::Api& g = gl::api();
        mesh->ensure();
        const VertexArrayScope scope(mesh->vertex_array);  // the element buffer is its state
        const auto size = static_cast<gl::GLsizeiptr>(int64_t{count} * 4);
        g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER, mesh->elements);
        if (count != mesh->index_count) {
            g.glBufferData(gl::ELEMENT_ARRAY_BUFFER, size, indices, mesh->dynamic ? gl::DYNAMIC_DRAW : gl::STATIC_DRAW);
        } else if (count > 0) {
            g.glBufferSubData(gl::ELEMENT_ARRAY_BUFFER, 0, size, indices);
        }
        mesh->index_count = count;
        mesh->uploaded += size;
        if (!mesh->dynamic) mesh->triangles.assign(indices, indices + count);
        return MMD_OK;
    });
}

int32_t mmd_mesh_skin(mmd_mesh* mesh, const uint32_t* ranges, int32_t vertices, const uint16_t* influences,
                      int32_t influence_count) {
    if (mesh == nullptr) return fail(MMD_ERR_ARG, "null mesh");
    if (ranges != nullptr && (vertices < 0 || influence_count < 0 || (influence_count > 0 && influences == nullptr))) {
        return fail(MMD_ERR_ARG, "bad skin sizes, or no influences");
    }
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    StateGuard guard("model upload", mason::kResetsBuffers);
    return contained([&] {
        const gl::Api& g = gl::api();
        mesh->ensure();
        if (ranges == nullptr) {
            const VertexArrayScope scope(mesh->vertex_array);
            g.glDisableVertexAttribArray(2);
            mesh->skin_count = 0;
            mesh->textures[mmd_mesh::kInfluences].destroy();
            mesh->rebuild_rings(nullptr, nullptr, 0);
            return MMD_OK;
        }
        const gl::GLenum usage = mesh->dynamic ? gl::DYNAMIC_DRAW : gl::STATIC_DRAW;
        {
            const VertexArrayScope scope(mesh->vertex_array);
            if (mesh->skin == 0) g.glGenBuffers(1, &mesh->skin);
            g.glBindBuffer(gl::ARRAY_BUFFER, mesh->skin);
            g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(vertices * kRangeBytes), ranges, usage);
            g.glVertexAttribIPointer(2, 2, gl::UNSIGNED_INT, 8, nullptr);
            g.glEnableVertexAttribArray(2);
            g.glBindBuffer(gl::ARRAY_BUFFER, 0);
        }
        mesh->skin_count = vertices;
        mesh->textures[mmd_mesh::kInfluences].fill(influences, influence_count * int64_t{4}, gl::RG16UI, usage);
        mesh->uploaded += vertices * kRangeBytes + influence_count * int64_t{4};
        mesh->rebuild_rings(ranges, influences, influence_count);
        return MMD_OK;
    });
}

int32_t mmd_mesh_morphs(mmd_mesh* mesh, const cr_morphs* morphs) {
    if (mesh == nullptr) return fail(MMD_ERR_ARG, "null mesh");
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    const int32_t vertices = morphs != nullptr ? cr_morphs_vertex_count(morphs) : 0;
    const int32_t targets = morphs != nullptr ? cr_morphs_target_count(morphs) : 0;
    if (targets > 0 && mesh->position_count > 0 && vertices != mesh->position_count) {
        return fail(MMD_ERR_ARG, "morph targets cover " + std::to_string(vertices) + " vertices, the mesh has "
                                     + std::to_string(mesh->position_count));
    }
    StateGuard guard("model upload", mason::kResetsBuffers);
    return contained([&] {
        const gl::Api& g = gl::api();
        mesh->ensure();
        mesh->drop_morphs();
        const VertexArrayScope scope(mesh->vertex_array);
        if (targets == 0) {
            g.glDisableVertexAttribArray(3);
            return static_cast<int32_t>(MMD_OK);
        }
        const int32_t records = cr_morphs_pack_size(morphs);
        const bool has_normals = cr_morphs_has_normals(morphs) != 0;
        std::vector<uint32_t> ranges(static_cast<size_t>(vertices) * 2);
        std::vector<float> deltas(static_cast<size_t>(std::max(records, 0)) * 4);
        std::vector<float> turned(has_normals ? deltas.size() : 0);
        if (records < 0
            || cr_morphs_pack(morphs, records, ranges.data(), deltas.data(), has_normals ? turned.data() : nullptr) != CR_OK) {
            return fail(MMD_ERR_ARG, std::string("morph targets: ") + cr_last_error());
        }
        if (mesh->morph_ranges == 0) g.glGenBuffers(1, &mesh->morph_ranges);
        g.glBindBuffer(gl::ARRAY_BUFFER, mesh->morph_ranges);
        const gl::GLenum usage = mesh->dynamic ? gl::DYNAMIC_DRAW : gl::STATIC_DRAW;
        g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(vertices * kRangeBytes), ranges.data(), usage);
        g.glVertexAttribIPointer(3, 2, gl::UNSIGNED_INT, 8, nullptr);
        g.glEnableVertexAttribArray(3);
        g.glBindBuffer(gl::ARRAY_BUFFER, 0);
        mesh->textures[mmd_mesh::kRecords].fill(deltas.data(), records * int64_t{16}, gl::RGBA32F, usage);
        if (has_normals) mesh->textures[mmd_mesh::kRecordNormals].fill(turned.data(), records * int64_t{16}, gl::RGBA32F, usage);
        mesh->defaults.assign(static_cast<size_t>(targets), 0.0F);
        for (int32_t t = 0; t < targets; t++) {
            float params[3] = {0, 0, 1};
            cr_morphs_target_params(morphs, t, params);
            mesh->defaults[static_cast<size_t>(t)] = params[0];
        }
        mesh->weights.assign(static_cast<size_t>(targets), 0.0F);
        cr_morphs_clamp_weights(morphs, mesh->defaults.data(), targets, mesh->weights.data());
        mesh->textures[mmd_mesh::kWeights].fill(mesh->weights.data(), targets * int64_t{4}, gl::R32F, gl::STREAM_DRAW);
        mesh->morphs = morphs;
        mesh->uploaded += vertices * kRangeBytes + records * int64_t{16} * (has_normals ? 2 : 1) + targets * int64_t{4};
        return static_cast<int32_t>(MMD_OK);
    });
}

int32_t mmd_mesh_model(mmd_mesh* mesh, const mml_model* model) {
    mml_mesh m;
    if (mesh == nullptr || mml_mesh_get(model, &m) != 0) return fail(MMD_ERR_ARG, "null mesh or model");
    const int32_t n = m.vertex_count;
    int32_t e = mmd_mesh_positions(mesh, m.positions, 0, n, n);
    if (e == MMD_OK) e = mmd_mesh_uvs(mesh, m.uvs, 0, n, n);
    if (e == MMD_OK) e = mmd_mesh_indices(mesh, m.indices, m.index_count);
    if (e == MMD_OK) e = mmd_mesh_skin(mesh, m.skin_ranges, n, m.influences, m.influence_count);
    if (e == MMD_OK) e = mmd_mesh_normals(mesh, m.normals, 0, m.normals != nullptr ? n : 0, m.normals != nullptr ? n : 0);
    return e == MMD_OK ? mmd_mesh_morphs(mesh, mml_morphs(model)) : e;
}

int32_t mmd_mesh_weights(mmd_mesh* mesh, const float* weights, int32_t count) {
    if (mesh == nullptr || count < 0) return fail(MMD_ERR_ARG, "null mesh or a negative count");
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    StateGuard guard("model weights", mason::kResetsBuffers);
    mesh->upload_weights(weights, count);
    return MMD_OK;
}

int32_t mmd_mesh_weights_of(const mmd_mesh* mesh, const float* weights, int32_t count, float* out, int32_t capacity) {
    if (mesh == nullptr || count < 0 || (out == nullptr && capacity > 0)) return fail(MMD_ERR_ARG, "null mesh or no room");
    if (mesh->morphs == nullptr) return 0;
    const auto keys = static_cast<int32_t>(mesh->defaults.size());
    return contained([&] {
        std::vector<float> all(mesh->defaults.size());
        const bool given = weights != nullptr;
        cr_morphs_clamp_weights(mesh->morphs, given ? weights : mesh->defaults.data(), given ? count : keys, all.data());
        std::copy_n(all.begin(), std::min(keys, capacity), out);
        return keys;
    });
}

int32_t mmd_mesh_info_of(const mmd_mesh* mesh, mmd_mesh_info* out) {
    if (mesh == nullptr || out == nullptr) return fail(MMD_ERR_ARG, "null mesh or output");
    *out = mmd_mesh_info{};
    out->bytes = mesh->bytes();
    out->uploaded_bytes = mesh->uploaded;
    out->vertex_array = mesh->vertex_array;
    for (int t = 0; t < mmd_mesh::kTextures; t++) out->buffer_textures[t] = mesh->textures[t].texture;
    out->vertices = mesh->position_count;
    out->indices = mesh->index_count;
    const auto flag = [](bool on, uint32_t bit) { return on ? bit : 0U; };
    out->has = flag(mesh->skin_count > 0, MMD_MESH_SKIN) | flag(mesh->normal_count > 0, MMD_MESH_NORMALS)
             | flag(mesh->morphs != nullptr, MMD_MESH_MORPHS)
             | flag(mesh->textures[mmd_mesh::kRecordNormals].texture != 0, MMD_MESH_MORPH_NORMALS)
             | flag(mesh->has_rings(), MMD_MESH_RINGS);
    return MMD_OK;
}

}  // extern "C"
