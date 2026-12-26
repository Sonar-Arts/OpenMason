// Mason GPU culling (mason/cull.h): the frustum pass and the two-round camera pass with occlusion.

#include "mason/cull.h"

#include "../compute/kernel.hpp"
#include "../render/gl_guard.hpp"
#include "command_ring.hpp"
#include "cull_kernels.hpp"
#include "cull_math.hpp"
#include "pyramid.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace gl = cenda::gl;
using mason::compute::Kernel;

namespace {

thread_local std::string t_error;

int32_t fail(int32_t code, const char* text) {
    t_error = text;
    return code;
}

constexpr int32_t kCommandBytes = 20;  // DrawElementsIndirectCommand
constexpr int32_t kStatsSlots = 4;
constexpr int32_t kStatsWords = 4;
constexpr gl::GLsizeiptr kSlotBytes = kStatsWords * 4;
// What the kernels' buffers leave (mason/cull.h).
constexpr uint32_t kCullResets = mason::kResetsBuffers | mason::kResetsIndexed;
// Between draws the host binds what it draws with, buffer textures included.
constexpr uint32_t kDrawResets = mason::kResetsVertexArray | mason::kResetsBuffers;
constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

enum class Round { kFrustum, kEarly, kLate };

static_assert(sizeof(mcl_mesh) == 48);

}  // namespace

struct mcl_region {
    // This round's commands.
    gl::GLuint commands = 0;
    int64_t offset = 0;
    int32_t count = 0;
    // One uint per command: visible in the last camera pass, over the list `history_version` names.
    gl::GLuint visible = 0;
    int32_t visible_capacity = 0;
    int32_t history_version = -1;
    int64_t early_epoch = -1;
    int32_t early_version = 0;
    int32_t early_rule = 0;

    ~mcl_region() {
        if (visible != 0 && gl::loaded()) gl::api().glDeleteBuffers(1, &visible);
    }

    // False when the history buffer is new, and so holds nothing.
    bool hold(int32_t meshes) {
        if (visible != 0 && visible_capacity >= meshes) return true;
        const gl::Api& g = gl::api();
        if (visible != 0) g.glDeleteBuffers(1, &visible);
        visible_capacity = std::max(64, static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(meshes))));
        g.glGenBuffers(1, &visible);
        g.glBindBuffer(gl::SHADER_STORAGE_BUFFER, visible);
        g.glBufferData(gl::SHADER_STORAGE_BUFFER, visible_capacity * gl::GLsizeiptr{4}, nullptr, gl::DYNAMIC_COPY);
        g.glBindBuffer(gl::SHADER_STORAGE_BUFFER, 0);
        history_version = -1;
        return false;
    }
};

namespace {

// The camera pass's counters. Each frame has a slot; the GPU copies it to memory the CPU can see when the
// pass ends. Reading the counters' own buffer would wait for everything queued on it, this frame included.
class Counters {
public:
    ~Counters() { destroy(); }

    void create() {
        const gl::Api& g = gl::api();
        constexpr gl::GLsizeiptr bytes = kStatsSlots * kSlotBytes;
        g.glGenBuffers(1, &buffer_);
        g.glBindBuffer(gl::SHADER_STORAGE_BUFFER, buffer_);
        // GPU-only: a READ hint would keep it in CPU memory, and clearing a slot would wait for the GPU.
        g.glBufferData(gl::SHADER_STORAGE_BUFFER, bytes, nullptr, gl::DYNAMIC_COPY);
        g.glBindBuffer(gl::SHADER_STORAGE_BUFFER, 0);
        if (g.glBufferStorage == nullptr) return;  // no counters then: they are only worth having for free
        const gl::GLbitfield access = gl::MAP_READ_BIT | gl::MAP_PERSISTENT_BIT | gl::MAP_COHERENT_BIT;
        g.glGenBuffers(1, &readback_);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, readback_);
        g.glBufferStorage(gl::COPY_WRITE_BUFFER, bytes, nullptr, access | gl::CLIENT_STORAGE_BIT);
        mapped_ = static_cast<const int32_t*>(g.glMapBufferRange(gl::COPY_WRITE_BUFFER, 0, bytes, access));
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    }

    void destroy() {
        if (gl::api43() == nullptr) return;
        for (gl::GLsync& fence : fences_) {
            if (fence != nullptr) gl::api().glDeleteSync(fence);
            fence = nullptr;
        }
        if (buffer_ != 0) gl::api().glDeleteBuffers(1, &buffer_);
        if (readback_ != 0) gl::api().glDeleteBuffers(1, &readback_);  // unmaps it
        buffer_ = readback_ = 0;
        mapped_ = nullptr;
    }

    void begin(int64_t frame) {
        harvest();
        slot_ = static_cast<int32_t>(frame % kStatsSlots);
        frames_[slot_] = frame;
        if (fences_[slot_] != nullptr) gl::api().glDeleteSync(fences_[slot_]);
        fences_[slot_] = nullptr;
        gl::api().glBindBuffer(gl::SHADER_STORAGE_BUFFER, buffer_);
        gl::api43()->glClearBufferSubData(gl::SHADER_STORAGE_BUFFER, gl::R32UI, slot_ * kSlotBytes, kSlotBytes,
                                          gl::RED_INTEGER, gl::UNSIGNED_INT, nullptr);
        gl::api().glBindBuffer(gl::SHADER_STORAGE_BUFFER, 0);
    }

    void end() {
        if (mapped_ == nullptr) return;
        const gl::Api& g = gl::api();
        gl::api43()->glMemoryBarrier(gl::BUFFER_UPDATE_BARRIER_BIT);
        g.glBindBuffer(gl::COPY_READ_BUFFER, buffer_);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, readback_);
        g.glCopyBufferSubData(gl::COPY_READ_BUFFER, gl::COPY_WRITE_BUFFER, slot_ * kSlotBytes, slot_ * kSlotBytes,
                              kSlotBytes);
        g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
        fences_[slot_] = g.glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
    }

    // Takes every finished slot, without waiting; the newest stays.
    const mcl_stats& harvest() {
        for (int32_t s = 0; mapped_ != nullptr && s < kStatsSlots; s++) {
            if (fences_[s] == nullptr) continue;
            const gl::GLenum status = gl::api().glClientWaitSync(fences_[s], 0, 0);
            if (status != gl::ALREADY_SIGNALED && status != gl::CONDITION_SATISFIED) continue;
            gl::api().glDeleteSync(fences_[s]);
            fences_[s] = nullptr;
            if (frames_[s] <= last_.frame) continue;
            const int32_t* w = mapped_ + s * kStatsWords;
            last_ = mcl_stats{frames_[s], w[0], w[1], w[2], w[3]};
        }
        return last_;
    }

    [[nodiscard]] gl::GLuint buffer() const { return buffer_; }
    [[nodiscard]] uint32_t base() const { return static_cast<uint32_t>(slot_ * kStatsWords); }

private:
    gl::GLuint buffer_ = 0;
    gl::GLuint readback_ = 0;
    const int32_t* mapped_ = nullptr;
    gl::GLsync fences_[kStatsSlots] = {};
    int64_t frames_[kStatsSlots] = {};
    int32_t slot_ = 0;
    mcl_stats last_{-1, 0, 0, 0, 0};
};

}  // namespace

struct mcl_culler {
    Kernel frustum;
    mason::cull::CommandRing ring;

    // Occlusion, built when first used.
    bool hiz_on = true;
    bool hiz_refused = false;
    Kernel early;
    Kernel late;
    std::unique_ptr<mcl_pyramid> pyramid;
    Counters counters;

    Round round = Round::kFrustum;
    bool occluding = false;  // this camera pass runs the occlusion kernels
    int64_t epoch = 0;
    float planes[24] = {};
    int32_t commands[2] = {0, 0};

    // One per half of a round: begin .. end_cull, and the first draw .. end_draw.
    mason::SplitGuard culls;
    mason::SplitGuard draws;

    [[nodiscard]] bool hiz() const { return hiz_on && !hiz_refused; }

    bool ensure_hiz() {
        if (pyramid != nullptr) return true;
        std::string error;
        auto p = std::make_unique<mcl_pyramid>();
        if (!early.create("cull early", mason::cull::kEarly, error) || !late.create("cull late", mason::cull::kLate, error)
            || !p->create(error)) {
            t_error = error;
            hiz_refused = true;  // frustum culling only from now on
            early.destroy();
            late.destroy();
            return false;
        }
        counters.create();
        pyramid = std::move(p);
        return true;
    }

    void begin(Kernel& k) {
        k.begin();
        k.set4("planes", planes, 6);
    }
};

extern "C" {

int32_t mcl_abi_version(void) { return MCL_ABI_VERSION; }

const char* mcl_last_error(void) { return t_error.c_str(); }

mcl_culler* mcl_create(void) {
    t_error.clear();
    auto c = std::unique_ptr<mcl_culler>(new (std::nothrow) mcl_culler());
    if (c == nullptr) {
        t_error = "out of memory";
        return nullptr;
    }
    return c->frustum.create("cull frustum", mason::cull::kFrustum, t_error) ? c.release() : nullptr;
}

void mcl_destroy(mcl_culler* culler) { delete culler; }

mcl_region* mcl_region_create(void) { return new (std::nothrow) mcl_region(); }

void mcl_region_destroy(mcl_region* region) { delete region; }

int32_t mcl_region_info(const mcl_region* region, int64_t out[3]) {
    if (region == nullptr || out == nullptr) return fail(MCL_ERR_ARG, "null region or output");
    out[0] = region->count > 0 ? region->commands : 0;
    out[1] = region->offset;
    out[2] = region->visible;
    return MCL_OK;
}

int32_t mcl_set_hiz(mcl_culler* culler, int32_t on) {
    if (culler == nullptr) return fail(MCL_ERR_ARG, "null culler");
    culler->hiz_on = on != 0;
    return MCL_OK;
}

int32_t mcl_hiz(const mcl_culler* culler) { return culler != nullptr && culler->hiz() ? 1 : 0; }

int32_t mcl_begin_pass(mcl_culler* culler, const float planes[24]) {
    if (culler == nullptr || planes == nullptr) return fail(MCL_ERR_ARG, "null culler or planes");
    std::memcpy(culler->planes, planes, sizeof culler->planes);
    culler->culls.begin("frustum cull", kCullResets);
    culler->round = Round::kFrustum;
    culler->begin(culler->frustum);
    return MCL_OK;
}

int32_t mcl_begin_early(mcl_culler* culler, const float planes[24]) {
    if (culler == nullptr || planes == nullptr) return fail(MCL_ERR_ARG, "null culler or planes");
    std::memcpy(culler->planes, planes, sizeof culler->planes);
    culler->culls.begin("early cull", kCullResets);
    culler->epoch++;
    culler->occluding = culler->hiz() && culler->ensure_hiz();
    if (culler->pyramid != nullptr) culler->pyramid->valid = false;
    culler->commands[0] = culler->commands[1] = 0;
    if (!culler->occluding) {
        culler->round = Round::kFrustum;
        culler->begin(culler->frustum);
        return MCL_OK;
    }
    culler->round = Round::kEarly;
    culler->counters.begin(culler->epoch);
    culler->begin(culler->early);
    culler->early.set("stats_base", culler->counters.base());
    culler->early.bind("stats", culler->counters.buffer());
    return MCL_OK;
}

int32_t mcl_build_hiz(mcl_culler* culler, uint32_t framebuffer, int32_t x, int32_t y, int32_t w, int32_t h,
                      const float view_projection[16]) {
    if (culler == nullptr || view_projection == nullptr) return fail(MCL_ERR_ARG, "null culler or matrix");
    const mason::StateGuard guard("depth pyramid", kCullResets);
    if (culler->occluding) culler->pyramid->from_framebuffer(framebuffer, x, y, w, h, view_projection);
    return MCL_OK;
}

int32_t mcl_build_hiz_texture(mcl_culler* culler, uint32_t depth, int32_t w, int32_t h,
                              const float view_projection[16]) {
    if (culler == nullptr || view_projection == nullptr) return fail(MCL_ERR_ARG, "null culler or matrix");
    const mason::StateGuard guard("depth pyramid", kCullResets);
    if (culler->occluding) culler->pyramid->from_texture(depth, w, h, view_projection);
    return MCL_OK;
}

int32_t mcl_begin_late(mcl_culler* culler) {
    if (culler == nullptr) return fail(MCL_ERR_ARG, "null culler");
    culler->round = Round::kLate;
    if (!culler->occluding) return MCL_OK;
    culler->culls.begin("late cull", kCullResets);
    const mcl_pyramid& p = *culler->pyramid;
    const Kernel& k = culler->late;
    culler->begin(culler->late);
    k.set("stats_base", culler->counters.base());
    k.bind("stats", culler->counters.buffer());
    k.set("use_pyramid", p.valid ? 1U : 0U);
    k.set4("view_proj", p.valid ? p.view_projection : kIdentity, 4);
    k.set("screen_w", p.valid ? static_cast<uint32_t>(p.width) : 1U);
    k.set("screen_h", p.valid ? static_cast<uint32_t>(p.height) : 1U);
    k.set("levels", p.valid ? static_cast<uint32_t>(p.levels) : 1U);
    k.bind("pyramid", p.valid ? p.buffer : culler->counters.buffer());  // any buffer: not read without use_pyramid
    return MCL_OK;
}

int32_t mcl_cull(mcl_culler* culler, mcl_region* region, const mcl_mesh* meshes, int32_t count, int32_t list_version,
                 const float origin[3]) {
    if (culler == nullptr || region == nullptr || origin == nullptr || count < 0 || (count > 0 && meshes == nullptr)) {
        return fail(MCL_ERR_ARG, "null culler, region, meshes or origin, or a negative count");
    }
    region->count = 0;
    if (count == 0 || (culler->round == Round::kLate && !culler->occluding)) return 0;  // the early round drew it all

    const gl::Api& g = gl::api();
    const int64_t mesh_bytes = count * static_cast<int64_t>(sizeof(mcl_mesh));
    const int64_t command_bytes = static_cast<int64_t>(count) * kCommandBytes;
    const int64_t mesh_offset = culler->ring.allocate(mesh_bytes);
    const gl::GLuint mesh_buffer = culler->ring.buffer();
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, mesh_buffer);
    g.glBufferSubData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(mesh_offset),
                      static_cast<gl::GLsizeiptr>(mesh_bytes), meshes);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    region->offset = culler->ring.allocate(command_bytes);
    region->commands = culler->ring.buffer();
    region->count = count;

    const Kernel& k = culler->round == Round::kFrustum ? culler->frustum
                      : culler->round == Round::kEarly ? culler->early
                                                       : culler->late;
    k.bind_range("meshes", mesh_buffer, mesh_offset, mesh_bytes);
    k.bind_range("cmds", region->commands, region->offset, command_bytes);
    const float o[4] = {origin[0], origin[1], origin[2], 0.0F};
    k.set4("origin", o, 1);
    k.set("mesh_count", static_cast<uint32_t>(count));
    if (culler->round == Round::kEarly) {
        const bool kept = region->hold(count);
        region->early_rule = kept ? mason::cull::early_rule(region->history_version, list_version)
                                  : mason::cull::kDrewFrustum;
        region->early_epoch = culler->epoch;
        region->early_version = list_version;
        k.bind("vis", region->visible);
        k.set("history", region->early_rule == mason::cull::kDrewHistory ? 1U : 0U);
        culler->commands[0] += count;
    } else if (culler->round == Round::kLate) {
        int32_t rule = mason::cull::late_rule(region->early_epoch, culler->epoch, region->early_version, list_version,
                                              region->early_rule);
        if (!region->hold(count) && rule == mason::cull::kDrewHistory) rule = mason::cull::kDrewNothing;
        k.bind("vis", region->visible);
        k.set("early_rule", static_cast<uint32_t>(rule));
        region->history_version = list_version;
        culler->commands[1] += count;
    }
    k.dispatch(count);
    return count;
}

int32_t mcl_end_cull(mcl_culler* culler) {
    if (culler == nullptr) return fail(MCL_ERR_ARG, "null culler");
    const gl::Api43& g = *gl::api43();
    if (culler->round == Round::kFrustum) {
        culler->frustum.end();
        g.glMemoryBarrier(gl::COMMAND_BARRIER_BIT);
    } else if (culler->round == Round::kEarly) {
        culler->early.end();
        g.glMemoryBarrier(gl::COMMAND_BARRIER_BIT);
    } else if (culler->occluding) {
        culler->late.end();
        // The draws read the commands, the next frame's early round the history, the counters are copied.
        g.glMemoryBarrier(gl::COMMAND_BARRIER_BIT | gl::SHADER_STORAGE_BARRIER_BIT | gl::BUFFER_UPDATE_BARRIER_BIT);
    }
    culler->culls.end();
    return MCL_OK;
}

int32_t mcl_begin_draw(mcl_culler* culler) {
    if (culler == nullptr) return fail(MCL_ERR_ARG, "null culler");
    // The host binds its regions in here, their textures with them.
    if (!culler->draws.open()) culler->draws.begin("culled draws", kDrawResets | mason::kResetsActiveTexture, mason::kLeavesTextures);
    return MCL_OK;
}

int32_t mcl_draw(mcl_culler* culler, const mcl_region* region, uint32_t index_type) {
    if (culler == nullptr || region == nullptr) return fail(MCL_ERR_ARG, "null culler or region");
    if (region->count == 0) return MCL_OK;
    if (!culler->draws.open()) culler->draws.begin("culled draws", kDrawResets, mason::kLeavesTextures);
    gl::api().glBindBuffer(gl::DRAW_INDIRECT_BUFFER, region->commands);
    // NOLINTNEXTLINE(performance-no-int-to-ptr): GL takes the offset as a pointer
    gl::api43()->glMultiDrawElementsIndirect(gl::TRIANGLES, index_type, reinterpret_cast<const void*>(region->offset),
                                             region->count, 0);
    return MCL_OK;
}

int32_t mcl_end_draw(mcl_culler* culler) {
    if (culler == nullptr) return fail(MCL_ERR_ARG, "null culler");
    if (!culler->draws.open()) culler->draws.begin("culled draws", kDrawResets, mason::kLeavesTextures);
    gl::api().glBindBuffer(gl::DRAW_INDIRECT_BUFFER, 0);
    gl::api().glBindVertexArray(0);
    culler->ring.end_round();
    if (culler->round == Round::kLate) {
        if (culler->occluding) culler->counters.end();
        culler->occluding = false;
    }
    culler->round = Round::kFrustum;
    culler->draws.end();
    return MCL_OK;
}

int32_t mcl_stats_of(mcl_culler* culler, mcl_stats* out) {
    if (culler == nullptr || out == nullptr) return fail(MCL_ERR_ARG, "null culler or output");
    *out = culler->counters.harvest();
    return MCL_OK;
}

int32_t mcl_commands(const mcl_culler* culler, int32_t out[2]) {
    if (culler == nullptr || out == nullptr) return fail(MCL_ERR_ARG, "null culler or output");
    out[0] = culler->commands[0];
    out[1] = culler->commands[1];
    return MCL_OK;
}

int64_t mcl_gpu_bytes(const mcl_culler* culler) { return culler == nullptr ? 0 : culler->ring.capacity(); }

mcl_pyramid* mcl_culler_pyramid(mcl_culler* culler) { return culler == nullptr ? nullptr : culler->pyramid.get(); }

mcl_pyramid* mcl_pyramid_create(void) {
    t_error.clear();
    auto p = std::unique_ptr<mcl_pyramid>(new (std::nothrow) mcl_pyramid());
    if (p == nullptr) {
        t_error = "out of memory";
        return nullptr;
    }
    return p->create(t_error) ? p.release() : nullptr;
}

void mcl_pyramid_destroy(mcl_pyramid* pyramid) { delete pyramid; }

int32_t mcl_pyramid_framebuffer(mcl_pyramid* pyramid, uint32_t framebuffer, int32_t x, int32_t y, int32_t w, int32_t h,
                                const float view_projection[16]) {
    if (pyramid == nullptr || view_projection == nullptr) return fail(MCL_ERR_ARG, "null pyramid or matrix");
    const mason::StateGuard guard("depth pyramid", kCullResets);
    pyramid->from_framebuffer(framebuffer, x, y, w, h, view_projection);
    return MCL_OK;
}

int32_t mcl_pyramid_texture(mcl_pyramid* pyramid, uint32_t depth, int32_t w, int32_t h,
                            const float view_projection[16]) {
    if (pyramid == nullptr || view_projection == nullptr) return fail(MCL_ERR_ARG, "null pyramid or matrix");
    const mason::StateGuard guard("depth pyramid", kCullResets);
    pyramid->from_texture(depth, w, h, view_projection);
    return MCL_OK;
}

int32_t mcl_pyramid_invalidate(mcl_pyramid* pyramid) {
    if (pyramid == nullptr) return fail(MCL_ERR_ARG, "null pyramid");
    pyramid->valid = false;
    return MCL_OK;
}

int32_t mcl_pyramid_info(const mcl_pyramid* pyramid, int32_t out[5]) {
    if (pyramid == nullptr || out == nullptr) return fail(MCL_ERR_ARG, "null pyramid or output");
    out[0] = pyramid->valid ? 1 : 0;
    out[1] = pyramid->width;
    out[2] = pyramid->height;
    out[3] = pyramid->levels;
    out[4] = static_cast<int32_t>(pyramid->buffer);
    return MCL_OK;
}

const char* mcl_kernel_source(const char* name) {
    if (name == nullptr) return nullptr;
    const struct {
        const char* name;
        const char* source;
    } all[] = {{"frustum", mason::cull::kFrustum}, {"early", mason::cull::kEarly}, {"late", mason::cull::kLate},
               {"reduce", mason::cull::kReduce},   {"seed", mason::cull::kSeed}};
    for (const auto& k : all) {
        if (std::strcmp(k.name, name) == 0) return k.source;
    }
    return nullptr;
}

}  // extern "C"
