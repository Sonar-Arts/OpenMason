// Terrain regions (region.hpp).

#include "region.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mason::terrain {

namespace {

constexpr gl::GLuint kPosition = 0;
constexpr gl::GLuint kTexCoord = 1;
constexpr gl::GLuint kNormal = 2;
constexpr gl::GLuint kFlags = 3;
constexpr gl::GLuint kLayer = 4;
constexpr gl::GLuint kOrigin = 5;

constexpr FormatInfo kFormats[] = {
    {40, false, 1.0F, 0},           // MTR_LEGACY40
    {20, false, 1.0F / 32.0F, 512}, // MTR_COMPACT20
    {4, true, -1.0F, 0},            // MTR_QUAD16
    {4, true, -2.0F, 0},            // MTR_LODQUAD16
    {4, true, -3.0F, 0},            // MTR_WATERQUAD16
};

const void* at(int64_t bytes) {
    // NOLINTNEXTLINE(performance-no-int-to-ptr): GL takes offsets as pointers
    return reinterpret_cast<const void*>(static_cast<intptr_t>(bytes));
}

void attribute(gl::GLuint location, gl::GLint size, gl::GLenum type, gl::GLenum normalized, int32_t stride,
               int64_t offset) {
    const gl::Api& g = gl::api();
    g.glEnableVertexAttribArray(location);
    g.glVertexAttribPointer(location, size, type, static_cast<gl::GLboolean>(normalized), stride, at(offset));
}

mvr_arena policy_of(int32_t pool) {
    mvr_arena policy;
    if (mvr_pool_arena(pool, &policy) != 0) mvr_plain_arena(&policy);
    return policy;
}

uint64_t next_stamp() {
    static uint64_t stamp = 0;
    return ++stamp;
}

}  // namespace

const FormatInfo& format_info(int32_t format) { return kFormats[format]; }

Frustum::Frustum(const float m[16]) {
    // Left, right, bottom, top, near, far: row 3 plus or minus row 0, 1, 2.
    for (int p = 0; p < 6; p++) {
        const int row = p / 2;
        const float sign = p % 2 == 0 ? 1.0F : -1.0F;
        float* out = planes + p * 4;
        for (int c = 0; c < 4; c++) out[c] = m[c * 4 + 3] + sign * m[c * 4 + row];
        const float scale = 1.0F / std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
        for (int c = 0; c < 4; c++) out[c] *= scale;
    }
}

// ---- draw batches ---------------------------------------------------------------------------------

void DrawBatch::clear() {
    counts.clear();
    offsets.clear();
    bases.clear();
}

void DrawBatch::add(const mcl_mesh& r, int32_t index_bytes) {
    counts.push_back(static_cast<gl::GLsizei>(r.index_count));
    offsets.push_back(at(static_cast<int64_t>(r.first_index) * index_bytes));
    bases.push_back(r.base_vertex);
}

void DrawBatch::draw(gl::GLenum index_type) const {
    if (counts.empty()) return;
    gl::api().glMultiDrawElementsBaseVertex(gl::TRIANGLES, counts.data(), index_type, offsets.data(), size(),
                                            bases.data());
}

// ---- a region -------------------------------------------------------------------------------------

mtr_mesh* MeshPool::take() {
    if (free_.empty()) {
        blocks_.push_back(std::make_unique<mtr_mesh[]>(kBlock));
        for (size_t i = kBlock; i > 0; i--) free_.push_back(&blocks_.back()[i - 1]);
    }
    mtr_mesh* mesh = free_.back();
    free_.pop_back();
    *mesh = mtr_mesh{};
    return mesh;
}

Region::Region(Context& context, MeshPool& pool, int32_t format, int32_t index_bytes, const mvr_arena& policy,
               const cenda::Int3& key, const Origin& corner)
    : context_(context),
      pool_(pool),
      format_(format_info(format)),
      format_id_(format),
      index_bytes_(index_bytes != 0 ? index_bytes : 2),
      key_(key),
      corner_(corner),
      // A pulled quad is one texel of 4 elements: its arena stays aligned to whole ones.
      vertices_(context, format_.stride, policy.vertex_bytes, policy,
                format_.pulled ? std::max(4, policy.align) : policy.align) {
    if (index_bytes != 0) {
        indices_ = std::make_unique<BufferArena>(context, index_bytes, policy.index_bytes, policy, policy.align);
    }
}

Region::~Region() {
    for (mtr_mesh* m : meshes_) pool_.give(m);
    if (cull_state_ != nullptr) mcl_region_destroy(cull_state_);
    if (context_.dry || vertex_array_ == 0) return;
    const gl::Api& g = gl::api();
    g.glDeleteVertexArrays(1, &vertex_array_);
    g.glDeleteBuffers(1, &origin_buffer_);
    if (quad_texture_ != 0) g.glDeleteTextures(1, &quad_texture_);
}

mtr_mesh* Region::add(const void* vertices, int32_t vertex_count, const void* indices, int32_t index_count,
                      const Box& box, const void* owner) {
    Segment* v = vertices_.add(vertices, vertex_count);
    if (v == nullptr) {
        follow_moves();  // it may have made room for nothing
        return nullptr;
    }
    Segment* i = nullptr;
    if (indices_ != nullptr) {
        i = indices_->add(indices, index_count);
        if (i == nullptr) {
            vertices_.remove(v);
            follow_moves();
            return nullptr;
        }
    }
    mtr_mesh* mesh = pool_.take();
    mesh->region = this;
    mesh->vertices = v;
    mesh->indices = i;
    mesh->first_vertex = v->offset;
    mesh->first_index = i != nullptr ? i->offset : 0;
    mesh->index_count = i != nullptr ? index_count : vertex_count / 4 * 6;
    if (i == nullptr) mesh->commands = (vertex_count / 4 + kQuadsPerDraw - 1) / kQuadsPerDraw;
    mesh->box = box;
    mesh->owner = owner;
    mesh->live_index = mesh_count();
    meshes_.push_back(mesh);
    commands_ += mesh->commands;
    indices_live_ += mesh->index_count;
    version_++;
    follow_moves();  // making room may have moved the others
    return mesh;
}

void Region::remove(mtr_mesh* mesh) {
    vertices_.remove(mesh->vertices);
    if (mesh->indices != nullptr) indices_->remove(mesh->indices);
    commands_ -= mesh->commands;
    indices_live_ -= mesh->index_count;
    version_++;
    meshes_.back()->live_index = mesh->live_index;
    meshes_[static_cast<size_t>(mesh->live_index)] = meshes_.back();
    meshes_.pop_back();
    pool_.give(mesh);
}

void Region::follow_moves() {
    if (generation() == followed_) return;
    followed_ = generation();
    for (mtr_mesh* m : meshes_) {
        m->first_vertex = m->vertices->offset;
        if (m->indices != nullptr) m->first_index = m->indices->offset;
    }
}

bool Region::trim() {
    // Copying is one arena a call; giving pages back copies nothing.
    bool acted = vertices_.trim();
    if (indices_ != nullptr && (vertices_.sparse() || !acted)) acted = indices_->trim() || acted;
    follow_moves();
    return acted;
}

int64_t Region::bytes() const { return vertices_.bytes() + (indices_ != nullptr ? indices_->bytes() : 0); }

int64_t Region::used_bytes() const {
    return vertices_.layout().used() * format_.stride
           + (indices_ != nullptr ? indices_->layout().used() * index_bytes_ : 0);
}

int64_t Region::copied_bytes() const { return vertices_.copied() + (indices_ != nullptr ? indices_->copied() : 0); }

void Region::corner_in(const Origin& origin, float out[3]) const {
    out[0] = relative(corner_.x, origin.x);
    out[1] = relative(corner_.y, origin.y);
    out[2] = relative(corner_.z, origin.z);
}

void Region::write_origin(const Origin& origin) {
    const gl::Api& g = gl::api();
    const float value[4] = {relative(corner_.x, origin.x), relative(corner_.y + format_.y_shift, origin.y),
                            relative(corner_.z, origin.z), format_.scale};
    g.glBindBuffer(gl::ARRAY_BUFFER, origin_buffer_);
    g.glBufferSubData(gl::ARRAY_BUFFER, 0, sizeof value, value);
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
    written_ = origin;
}

void Region::point_vertex_array() {
    const gl::Api& g = gl::api();
    if (vertex_array_ == 0) {
        g.glGenVertexArrays(1, &vertex_array_);
        g.glGenBuffers(1, &origin_buffer_);
        g.glBindBuffer(gl::ARRAY_BUFFER, origin_buffer_);
        g.glBufferData(gl::ARRAY_BUFFER, 16, nullptr, gl::STATIC_DRAW);
        if (format_.pulled) g.glGenTextures(1, &quad_texture_);
    }
    g.glBindVertexArray(vertex_array_);
    g.glBindBuffer(gl::ARRAY_BUFFER, vertices_.buffer());
    const int32_t stride = format_.stride;
    if (format_id_ == MTR_LEGACY40) {
        attribute(kPosition, 3, gl::FLOAT, gl::FALSE_, stride, 0);
        attribute(kTexCoord, 2, gl::FLOAT, gl::FALSE_, stride, 12);
        attribute(kNormal, 3, gl::FLOAT, gl::FALSE_, stride, 20);
        attribute(kFlags, 4, gl::UNSIGNED_BYTE, gl::TRUE_, stride, 32);
        attribute(kLayer, 1, gl::FLOAT, gl::FALSE_, stride, 36);
    } else if (format_id_ == MTR_COMPACT20) {
        attribute(kPosition, 3, gl::SHORT, gl::FALSE_, stride, 0);
        attribute(kTexCoord, 2, gl::HALF_FLOAT, gl::FALSE_, stride, 6);
        attribute(kNormal, 3, gl::BYTE, gl::TRUE_, stride, 10);
        attribute(kLayer, 1, gl::UNSIGNED_SHORT, gl::FALSE_, stride, 14);
        attribute(kFlags, 4, gl::UNSIGNED_BYTE, gl::TRUE_, stride, 16);
    }
    g.glBindBuffer(gl::ARRAY_BUFFER, origin_buffer_);
    attribute(kOrigin, 4, gl::FLOAT, gl::FALSE_, 16, 0);
    g.glVertexAttribDivisor(kOrigin, 1);
    if (format_.pulled) {
        // Compatibility contexts draw nothing while attribute 0 is off; the pulling shader does not read it.
        attribute(kPosition, 3, gl::FLOAT, gl::FALSE_, 16, 0);
        g.glVertexAttribDivisor(kPosition, 1);
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(context_.quad_unit));
        g.glBindTexture(gl::TEXTURE_BUFFER, quad_texture_);
        g.glTexBuffer(gl::TEXTURE_BUFFER, gl::RGBA32UI, vertices_.buffer());
        g.glActiveTexture(gl::TEXTURE0);
    }
    g.glBindBuffer(gl::ELEMENT_ARRAY_BUFFER,
                   indices_ != nullptr ? indices_->buffer() : context_.quad_indices(!format_.pulled));
    g.glBindVertexArray(0);
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
}

void Region::bind(const Origin& origin) {
    if (generation() != pointed_) {
        if (vertex_array_ == 0) {
            point_vertex_array();
            write_origin(origin);
        } else {
            point_vertex_array();
        }
        pointed_ = generation();
    }
    if (!(written_ == origin)) write_origin(origin);
    const gl::Api& g = gl::api();
    g.glBindVertexArray(vertex_array_);
    if (format_.pulled) {
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(context_.quad_unit));
        g.glBindTexture(gl::TEXTURE_BUFFER, quad_texture_);
        g.glActiveTexture(gl::TEXTURE0);
    }
}

void end_draws(const Context& context) {
    const gl::Api& g = gl::api();
    g.glBindVertexArray(0);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(context.quad_unit));
    g.glBindTexture(gl::TEXTURE_BUFFER, 0);
    g.glActiveTexture(gl::TEXTURE0);
}

void Region::command(const mtr_mesh& mesh, int32_t k, mcl_mesh& out) {
    out.index_count = static_cast<uint32_t>(mesh.index_count);
    out.first_index = static_cast<uint32_t>(mesh.first_index);
    out.base_vertex = mesh.first_vertex + k * kQuadsPerDraw * 4;
    if (mesh.commands > 1) {
        out.index_count = static_cast<uint32_t>(std::min(kQuadsPerDraw * 6, mesh.index_count - k * kQuadsPerDraw * 6));
    }
}

std::vector<mcl_mesh>& Region::records() {
    if (layout() == records_layout_) return records_;
    records_layout_ = layout();
    records_.clear();
    record_meshes_.clear();
    for (const mtr_mesh* m : meshes_) {
        mcl_mesh r{};
        std::copy_n(m->box.min, 3, r.min);
        std::copy_n(m->box.max, 3, r.max);
        r.flags = 1;
        for (int32_t k = 0; k < m->commands; k++) {
            command(*m, k, r);
            records_.push_back(r);
            record_meshes_.push_back(m);
        }
    }
    return records_;
}

void Region::append(const mtr_mesh& mesh, DrawBatch& batch) const {
    mcl_mesh r{};
    for (int32_t k = 0; k < mesh.commands; k++) {
        command(mesh, k, r);
        batch.add(r, index_bytes_);
    }
}

void Region::info(const mtr_mesh& mesh, int64_t out[6]) const {
    out[0] = mesh.vertices->offset;
    out[1] = mesh.indices != nullptr ? mesh.indices->offset : 0;
    out[2] = vertices_.buffer();
    out[3] = indices_ != nullptr ? indices_->buffer() : 0;
    out[4] = vertices_.layout().capacity();
    out[5] = origin_buffer_;
}

mcl_region* Region::cull_state() {
    if (cull_state_ == nullptr) cull_state_ = mcl_region_create();
    return cull_state_;
}

// ---- a set of regions -------------------------------------------------------------------------------

RegionSet::RegionSet(Context& context, int32_t format, int32_t index_bytes, int32_t pool)
    : context_(context),
      format_(format),
      index_bytes_(format_info(format).pulled ? 0 : index_bytes),
      policy_(policy_of(pool)) {}

mtr_mesh* RegionSet::add(const cenda::Int3& key, const Origin& corner, const void* vertices, int32_t vertex_count,
                         const void* indices, int32_t index_count, const Box& box, const void* owner) {
    if (!context_.dry && !gl::loaded()) {
        set_error("GL is not loaded: call cx_gl_load with a current context first");
        return nullptr;
    }
    std::unique_ptr<Region>& region = by_key_[key];
    if (region == nullptr) {
        region = std::make_unique<Region>(context_, pool_, format_, index_bytes_, policy_, key, corner);
        list_.push_back(region.get());
    }
    return region->add(vertices, vertex_count, indices, index_count, box, owner);
}

void RegionSet::trim() {
    for (size_t i = 0; i < list_.size();) {
        if (!list_[i]->empty()) {
            i++;
            continue;
        }
        const cenda::Int3 key = list_[i]->key();
        list_[i] = list_.back();
        list_.pop_back();
        by_key_.erase(key);
    }
    for (Region* r : list_) {
        if (r->trim()) break;
    }
}

void RegionSet::clear() {
    list_.clear();
    by_key_.clear();
}

// ---- draw lists ---------------------------------------------------------------------------------------

void DrawList::clear() {
    stamp_ = next_stamp();
    used_ = 0;
}

void DrawList::add(mtr_mesh* mesh) {
    Region* region = mesh->region;
    if (region->listed != stamp_) {
        region->listed = stamp_;
        region->list_index = static_cast<int32_t>(used_);
        if (used_ == groups_.size()) groups_.emplace_back();
        Group& group = groups_[used_++];
        group.region = region;
        group.meshes.clear();
        group.commands.clear();
        group.layout = region->layout();
    }
    Group& group = groups_[static_cast<size_t>(region->list_index)];
    group.meshes.push_back(mesh);
    region->append(*mesh, group.commands);
}

void DrawList::remove(const mtr_mesh* mesh) {
    if (stamp_ == 0 || mesh->region->listed != stamp_) return;
    Group& group = groups_[static_cast<size_t>(mesh->region->list_index)];
    if (std::erase(group.meshes, mesh) == 0) return;
    // The region may go with its last mesh; an empty group does not ask it anything.
    write_commands(group);
}

void DrawList::sort_near_to_far(const double eye[3]) {
    for (size_t g = 0; g < used_; g++) {
        const Origin& c = groups_[g].region->corner();
        const double x = static_cast<double>(c.x) + 128 - eye[0];
        const double y = static_cast<double>(c.y) + 128 - eye[1];
        const double z = static_cast<double>(c.z) + 128 - eye[2];
        groups_[g].distance = x * x + y * y + z * z;
    }
    std::sort(groups_.begin(), groups_.begin() + static_cast<std::ptrdiff_t>(used_),
              [](const Group& a, const Group& b) { return a.distance < b.distance; });
    for (size_t g = 0; g < used_; g++) groups_[g].region->list_index = static_cast<int32_t>(g);
}

void DrawList::write_commands(Group& group) {
    group.commands.clear();
    for (const mtr_mesh* m : group.meshes) group.region->append(*m, group.commands);
    group.layout = group.region->layout();
}

void DrawList::draw(const Origin& origin, int32_t& draws, int32_t& commands) {
    const Context* context = nullptr;
    for (size_t g = 0; g < used_; g++) {
        Group& group = groups_[g];
        if (group.meshes.empty()) continue;
        if (group.layout != group.region->layout()) write_commands(group);
        group.region->bind(origin);
        group.commands.draw(group.region->index_type());
        draws++;
        commands += group.commands.size();
        context = &group.region->context();
    }
    if (context != nullptr) end_draws(*context);
}

}  // namespace mason::terrain
