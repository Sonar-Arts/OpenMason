#include "view/pick.hpp"

#include "core/embedded.hpp"
#include "view/gl.hpp"
#include "view/program.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr int kMaxReach = 32, kSide = 2 * kMaxReach + 1;
constexpr int kTrianglesUnit = 40, kVerticesUnit = 41;  // above the model shaders' own
constexpr std::size_t kPixelBytes = 3 * 8 + 4;          // three (number, scene) and a depth

void bind(int unit, unsigned texture) {
    glActiveTexture(GL_TEXTURE0 + static_cast<unsigned>(unit));
    glBindTexture(GL_TEXTURE_BUFFER, texture);
}

Mat4 times(const Mat4& a, const Mat4& b) {
    Mat4 out{};
    for (std::size_t c = 0; c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t k = 0; k < 4; ++k) out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
        }
    }
    return out;
}

}  // namespace

GpuPickTable::GpuPickTable(const PickTable& t) {
    static_assert(sizeof(PickTable::Triangle) == 16);
    glGenBuffers(2, buffers_);
    glGenTextures(2, textures_);
    const auto fill = [&](std::size_t i, GLenum format, const void* data, std::size_t bytes) {
        glBindBuffer(GL_TEXTURE_BUFFER, buffers_[i]);
        glBufferData(GL_TEXTURE_BUFFER, static_cast<GLsizeiptr>(std::max<std::size_t>(bytes, 16)), nullptr, GL_STATIC_DRAW);
        if (bytes) glBufferSubData(GL_TEXTURE_BUFFER, 0, static_cast<GLsizeiptr>(bytes), data);
        glBindTexture(GL_TEXTURE_BUFFER, textures_[i]);
        glTexBuffer(GL_TEXTURE_BUFFER, format, buffers_[i]);
    };
    glActiveTexture(GL_TEXTURE0);
    fill(0, GL_RGBA32I, t.triangles.data(), t.triangles.size() * sizeof(PickTable::Triangle));
    fill(1, GL_R32I, t.vertices.data(), t.vertices.size() * 4);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
}

GpuPickTable::~GpuPickTable() {
    glDeleteTextures(2, textures_);
    glDeleteBuffers(2, buffers_);
}

PickPass::PickPass() {
    const std::string vertex = shader_source("/shaders/editor/pick.vert");
    faces_ = build_program("picking", vertex, "", shader_source("/shaders/editor/pick_face.frag"));
    edges_ = build_program("picking", vertex, shader_source("/shaders/editor/pick_edge.geom"), shader_source("/shaders/editor/pick_edge.frag"));
    vertices_ = build_program("picking", vertex, "", shader_source("/shaders/editor/pick_vertex.frag"));
    for (const unsigned p : {faces_, edges_, vertices_}) {
        glUseProgram(p);
        const auto unit = [p](const char* name, int u) { glUniform1i(glGetUniformLocation(p, name), u); };
        unit("u_jointPalette", MMD_UNIT_JOINTS);
        unit("u_skinInfluences", MMD_UNIT_INFLUENCES);
        unit("u_morphDeltas", MMD_UNIT_MORPH_RECORDS);
        unit("u_morphNormalDeltas", MMD_UNIT_MORPH_NORMALS);
        unit("u_morphWeights", MMD_UNIT_MORPH_WEIGHTS);
        unit("u_triangles", kTrianglesUnit);
        unit("u_vertices", kVerticesUnit);
    }
    glUseProgram(0);

    glGenFramebuffers(3, frames_);
    glGenTextures(3, numbers_);
    glGenRenderbuffers(3, depths_);
    glActiveTexture(GL_TEXTURE0);
    bool complete = true;
    for (std::size_t i = 0; i < 3; ++i) {
        glBindTexture(GL_TEXTURE_2D, numbers_[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32UI, kSide, kSide, 0, GL_RG_INTEGER, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindRenderbuffer(GL_RENDERBUFFER, depths_[i]);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, kSide, kSide);
        glBindFramebuffer(GL_FRAMEBUFFER, frames_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, numbers_[i], 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depths_[i]);
        complete &= glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) throw std::runtime_error("the picking framebuffer is incomplete");

    glGenBuffers(1, &joints_buffer_);
    glGenTextures(1, &joints_);
    glBindBuffer(GL_TEXTURE_BUFFER, joints_buffer_);
    glBindTexture(GL_TEXTURE_BUFFER, joints_);
    glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, joints_buffer_);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
    glGenBuffers(1, &transfer_);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, transfer_);
    glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(kSide * kSide * kPixelBytes), nullptr, GL_STREAM_READ);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

PickPass::~PickPass() {
    if (fence_) glDeleteSync(static_cast<GLsync>(fence_));
    for (const unsigned p : {faces_, edges_, vertices_}) glDeleteProgram(p);
    glDeleteFramebuffers(3, frames_);
    glDeleteTextures(3, numbers_);
    glDeleteRenderbuffers(3, depths_);
    glDeleteTextures(1, &joints_);
    glDeleteBuffers(1, &joints_buffer_);
    glDeleteBuffers(1, &transfer_);
}

PickPass::Asked PickPass::asked(const Picture& p, const PickQuery& q) {
    float reach = 0;
    if (q.kinds & kPickEdges) reach = std::max(reach, q.reach);
    if (q.kinds & kPickVertices) reach = std::max(reach, q.vertex_size / 2);
    return {q, p.version, p.view, p.projection, p.width, p.height, std::clamp(static_cast<int>(std::ceil(reach)), 0, kMaxReach)};
}

void PickPass::draw(const Picture& picture, const Asked& a) {
    // The pixels around the cursor fill the target; everything else is as in the picture.
    const int side = 2 * a.reach + 1;
    const float left = std::floor(a.query.x) - static_cast<float>(a.reach);
    const float bottom = std::floor(static_cast<float>(a.height) - a.query.y) - static_cast<float>(a.reach);
    const float sx = static_cast<float>(a.width) / static_cast<float>(side), sy = static_cast<float>(a.height) / static_cast<float>(side);
    Mat4 window = identity();
    window[0] = sx;
    window[5] = sy;
    window[12] = sx - 2 * left / static_cast<float>(side) - 1;
    window[13] = sy - 2 * bottom / static_cast<float>(side) - 1;
    const Mat4 projection = times(window, a.projection);

    glViewport(0, 0, side, side);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    constexpr unsigned nothing[4] = {};
    constexpr float farthest = 1;
    for (const unsigned f : frames_) {
        glBindFramebuffer(GL_FRAMEBUFFER, f);
        glClearBufferuiv(GL_COLOR, 0, nothing);
        glClearBufferfv(GL_DEPTH, 0, &farthest);
    }
    // Pushed back a little, so that edges and vertices win on their own face.
    glBindFramebuffer(GL_FRAMEBUFFER, frames_[0]);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1, 1);
    replay(faces_, GL_TRIANGLES, picture, projection, 1, false);
    glDisable(GL_POLYGON_OFFSET_FILL);
    const bool cage = std::ranges::any_of(picture.models, &Pickable::cage);
    const auto over_faces = [&](std::size_t i) {
        if (cage) {  // what hides them is that mesh, too
            glBindFramebuffer(GL_FRAMEBUFFER, frames_[i]);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glEnable(GL_POLYGON_OFFSET_FILL);
            replay(faces_, GL_TRIANGLES, picture, projection, 1, true);
            glDisable(GL_POLYGON_OFFSET_FILL);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, frames_[0]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, frames_[i]);
        glBlitFramebuffer(0, 0, side, side, 0, 0, side, side, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, frames_[i]);
    };
    if (a.query.kinds & kPickEdges) {
        over_faces(1);
        replay(edges_, GL_TRIANGLES, picture, projection, 1, true);
    }
    if (a.query.kinds & kPickVertices) {
        over_faces(2);
        glEnable(GL_PROGRAM_POINT_SIZE);
        replay(vertices_, GL_POINTS, picture, projection, a.query.vertex_size, true);
        glDisable(GL_PROGRAM_POINT_SIZE);
    }
    glDepthFunc(GL_LESS);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void PickPass::replay(unsigned program, unsigned mode, const Picture& picture, const Mat4& projection, float point_size, bool cage) {
    glUseProgram(program);
    const auto at = [program](const char* name) { return glGetUniformLocation(program, name); };
    glUniformMatrix4fv(at("view"), 1, GL_FALSE, picture.view.data());
    glUniformMatrix4fv(at("projection"), 1, GL_FALSE, projection.data());
    glUniform1f(at("u_pointSize"), point_size);
    std::vector<mmd_batch> batches;
    for (std::size_t s = 0; s < picture.models.size(); ++s) {
        const Pickable& m = picture.models[s];
        mmd_mesh_info info{};
        if (mmd_mesh_info_of(m.mesh, &info) != MMD_OK || !m.table) continue;
        const bool skinned = info.has & MMD_MESH_SKIN;
        glBindBuffer(GL_TEXTURE_BUFFER, joints_buffer_);
        glBufferData(GL_TEXTURE_BUFFER, static_cast<GLsizeiptr>(m.joints.size() * 4), m.joints.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_TEXTURE_BUFFER, 0);
        bind(MMD_UNIT_JOINTS, joints_);
        for (int unit = MMD_UNIT_INFLUENCES; unit <= MMD_UNIT_MORPH_WEIGHTS; ++unit) {
            bind(unit, info.buffer_textures[static_cast<std::size_t>(unit - MMD_UNIT_INFLUENCES)]);
        }
        bind(kTrianglesUnit, m.table->textures_[0]);
        bind(kVerticesUnit, m.table->textures_[1]);
        glUniformMatrix4fv(at("model"), 1, GL_FALSE, m.placed.data());
        glUniform1i(at("u_skinned"), 1);
        glUniform1i(at("u_morphed"), (info.has & MMD_MESH_MORPHS) != 0 && !(cage && m.cage));
        glUniform1i(at("u_scene"), static_cast<int>(s));
        glBindVertexArray(info.vertex_array);
        for (int part = 0; part < mmd_plan_parts(m.plan); ++part) {
            const auto word = static_cast<std::size_t>(part / 64);
            if (word >= m.parts.size() || !(m.parts[word] >> (part % 64) & 1)) continue;
            const std::int32_t mask = cage && m.cage ? 0 : m.mask;
            batches.resize(static_cast<std::size_t>(std::max(0, mmd_plan_batches(m.plan, mask, part, 1, nullptr, 0))));
            mmd_plan_batches(m.plan, mask, part, 1, batches.data(), static_cast<int>(batches.size()));
            glUniform1i(at("u_rigidJoint"), skinned ? 0 : part + 1);
            for (const mmd_batch& b : batches) {
                glUniform1i(at("u_firstTriangle"), b.first / 3);
                glDrawElements(mode, b.count, GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(b.first) * 4));
            }
        }
    }
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
}

std::size_t PickPass::bytes_of(const Asked& a) {
    const auto side = static_cast<std::size_t>(2 * a.reach + 1);
    return side * side * kPixelBytes;
}

void PickPass::read(const Asked& a, std::uintptr_t into) {
    const int side = 2 * a.reach + 1;
    const std::size_t pixels = static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    const auto to = [&](std::size_t offset) { return reinterpret_cast<void*>(into + offset); };
    for (std::size_t i = 0; i < 3; ++i) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, frames_[i]);
        glReadPixels(0, 0, side, side, GL_RG_INTEGER, GL_UNSIGNED_INT, to(i * pixels * 8));
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, frames_[0]);
    glReadPixels(0, 0, side, side, GL_DEPTH_COMPONENT, GL_FLOAT, to(3 * pixels * 8));
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

Picked PickPass::answer(const Asked& a, const std::byte* data) {
    const int side = 2 * a.reach + 1;
    const auto pixels = static_cast<std::size_t>(side) * static_cast<std::size_t>(side), middle = pixels / 2;
    const auto hit = [&](std::size_t target, std::size_t pixel) {
        std::uint32_t v[2];
        std::memcpy(v, data + (target * pixels + pixel) * 8, 8);
        return v[0] ? Picked::Hit{static_cast<int>(v[1]), static_cast<int>(v[0] - 1)} : Picked::Hit{};
    };
    Picked out;
    out.face = hit(0, middle);
    out.vertex = hit(2, middle);
    if (a.query.kinds & kPickEdges) {
        // The nearest; of two as near the lower number, so that the answer does not depend on where one looks first.
        const float down = static_cast<float>(a.height) - a.query.y;
        const float px = a.query.x - std::floor(a.query.x) + static_cast<float>(a.reach), py = down - std::floor(down) + static_cast<float>(a.reach);
        float nearest = a.query.reach;
        for (std::size_t i = 0; i < pixels; ++i) {
            const Picked::Hit h = hit(1, i);
            if (!h) continue;
            const auto w = static_cast<std::size_t>(side);
            const float away = std::hypot(static_cast<float>(i % w) + 0.5f - px, static_cast<float>(i / w) + 0.5f - py);
            if (away < nearest || (away == nearest && (!out.edge || h.id < out.edge.id))) nearest = away, out.edge = h;
        }
    }
    float depth = 1;
    std::memcpy(&depth, data + 3 * pixels * 8 + middle * 4, 4);
    if (out.face && depth < 1) {
        // Back through the projection, which has no skew, and the camera, which only turns and moves.
        const float z = a.projection[14] / (-(2 * depth - 1) - a.projection[10]);
        const float x = -z * (2 * a.query.x / static_cast<float>(a.width) - 1) / a.projection[0];
        const float y = -z * (1 - 2 * a.query.y / static_cast<float>(a.height)) / a.projection[5];
        const Vec3 v{x - a.view[12], y - a.view[13], z - a.view[14]};
        Vec3 world{};
        for (std::size_t c = 0; c < 3; ++c) world[c] = a.view[c * 4] * v[0] + a.view[c * 4 + 1] * v[1] + a.view[c * 4 + 2] * v[2];
        out.point = world;
    }
    return out;
}

Picked PickPass::at(const Picture& picture, const PickQuery& query) {
    const Asked a = asked(picture, query);
    draw(picture, a);
    std::vector<std::byte> data(bytes_of(a));
    read(a, reinterpret_cast<std::uintptr_t>(data.data()));
    answered_ = a;
    latest_ = answer(a, data.data());
    return *latest_;
}

std::optional<Picked> PickPass::soon(const Picture& picture, const PickQuery& query) {
    if (fence_) {
        const GLenum state = glClientWaitSync(static_cast<GLsync>(fence_), GL_SYNC_FLUSH_COMMANDS_BIT, 0);
        if (state == GL_TIMEOUT_EXPIRED) return latest_;
        glDeleteSync(static_cast<GLsync>(fence_));
        fence_ = nullptr;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, transfer_);
        if (const void* data = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(bytes_of(waiting_)), GL_MAP_READ_BIT)) {
            answered_ = waiting_;
            latest_ = answer(waiting_, static_cast<const std::byte*>(data));
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    const Asked a = asked(picture, query);
    if (latest_ && a == answered_) return latest_;  // a mouse that rests costs nothing
    draw(picture, a);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, transfer_);
    read(a, 0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    fence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    waiting_ = a;
    return latest_;
}

}  // namespace mason::editor
