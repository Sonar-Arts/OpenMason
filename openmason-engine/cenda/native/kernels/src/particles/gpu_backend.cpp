#include "gpu_backend.hpp"

#include "gpu_source.hpp"

#include "../render/gl_api.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mason::particles {

namespace gl = cenda::gl;

namespace {

constexpr gl::GLbitfield kBarrier = gl::SHADER_STORAGE_BARRIER_BIT | gl::COMMAND_BARRIER_BIT;
constexpr int64_t kWord = 4;
constexpr int32_t kParticleWords = 16;  // before the graph's own attributes
constexpr int32_t kEventWords = 8, kChildWords = 8;
constexpr int32_t kFirstEvents = 1024, kMostEvents = 1 << 16;

// A spawn request as the kernels read it.
struct SpawnRecord {
    int32_t first, count, owner;
    uint32_t tint, seed;
    float at[3], direction[3], pre_age, inherited[3], size_scale, speed_scale, pad[3];
};
static_assert(sizeof(SpawnRecord) == 20 * 4);

void barrier(gl::GLbitfield bits = kBarrier) { gl::api43()->glMemoryBarrier(bits); }

void set1(const compute::Kernel& k, const char* name, float v) { gl::api().glUniform1f(k.location(name), v); }
void set3(const compute::Kernel& k, const char* name, float x, float y, float z) {
    gl::api().glUniform3f(k.location(name), x, y, z);
}
void set4(const compute::Kernel& k, const char* name, float x, float y, float z, float w) {
    const float v[4] = {x, y, z, w};
    k.set4(name, v, 1);
}

void dispatch_groups(int32_t groups) { gl::api43()->glDispatchCompute(static_cast<gl::GLuint>(groups), 1, 1); }

void dispatch_indirect(const GpuBuffer& args, int64_t word) {
    gl::api().glBindBuffer(gl::DISPATCH_INDIRECT_BUFFER, args.id());
    gl::api43()->glDispatchComputeIndirect(static_cast<gl::GLsizeiptr>(word * kWord));
    gl::api().glBindBuffer(gl::DISPATCH_INDIRECT_BUFFER, 0);
}

void create(compute::Kernel& kernel, const std::string& name, const std::string& source) {
    std::string error;
    if (!kernel.create(name.c_str(), source.c_str(), error)) throw std::runtime_error(error);
}

void set_split(const compute::Kernel& k, const mfx_frame& f) {
    k.set4("split", f.splits != 0 ? f.split : std::array<float, 4>{}.data(), 1);
    k.set("split_mode", f.splits == 0 ? 0U : camera_above(f) ? 1U : 2U);
}

void copy(const GpuBuffer& from, int64_t from_offset, gl::GLuint to, int64_t to_offset, int64_t bytes) {
    const gl::Api& g = gl::api();
    g.glBindBuffer(gl::COPY_READ_BUFFER, from.id());
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, to);
    g.glCopyBufferSubData(gl::COPY_READ_BUFFER, gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(from_offset),
                          static_cast<gl::GLsizeiptr>(to_offset), static_cast<gl::GLsizeiptr>(bytes));
    g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

int32_t int_at(const std::byte* data, int64_t word) {
    int32_t v = 0;
    std::memcpy(&v, data + word * kWord, sizeof v);
    return v;
}

}  // namespace

// ---- buffers -------------------------------------------------------------------------------------

GpuBuffer::GpuBuffer(int64_t bytes, int64_t& total) : bytes_(std::max<int64_t>(16, bytes)), total_(&total) {
    const gl::Api& g = gl::api();
    g.glGenBuffers(1, &id_);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, id_);
    g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(bytes_), nullptr, gl::DYNAMIC_COPY);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    total += bytes_;
}

GpuBuffer& GpuBuffer::operator=(GpuBuffer&& o) noexcept {
    if (this != &o) {
        release();
        id_ = std::exchange(o.id_, 0);
        bytes_ = std::exchange(o.bytes_, 0);
        total_ = std::exchange(o.total_, nullptr);
    }
    return *this;
}

void GpuBuffer::release() {
    if (id_ == 0) return;
    gl::api().glDeleteBuffers(1, &id_);
    *total_ -= bytes_;
    id_ = 0;
}

void GpuBuffer::upload(const void* data, int64_t bytes) const {
    const gl::Api& g = gl::api();
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, id_);
    g.glBufferSubData(gl::COPY_WRITE_BUFFER, 0, static_cast<gl::GLsizeiptr>(bytes), data);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

void GpuBuffer::clear() const {
    gl::api().glBindBuffer(gl::COPY_WRITE_BUFFER, id_);
    gl::api43()->glClearBufferSubData(gl::COPY_WRITE_BUFFER, gl::R32UI, 0, static_cast<gl::GLsizeiptr>(bytes_), gl::RED_INTEGER,
                                      gl::UNSIGNED_INT, nullptr);
    gl::api().glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

void Readback::release() {
    for (size_t s = 0; s < kSlots; s++) {
        if (fences_[s] != nullptr) gl::api().glDeleteSync(fences_[s]);
        if (buffers_[s] != 0) gl::api().glDeleteBuffers(1, &buffers_[s]);  // unmaps it
        fences_[s] = nullptr;
        buffers_[s] = 0;
        mapped_[s] = nullptr;
    }
    if (total_ != nullptr) *total_ -= bytes_ * kSlots;
    total_ = nullptr;
}

void Readback::resize(int64_t bytes, int64_t& total) {
    release();
    bytes_ = bytes;
    total_ = &total;
    total += bytes * kSlots;
    const gl::Api& g = gl::api();
    const auto size = static_cast<gl::GLsizeiptr>(bytes);
    for (size_t s = 0; s < kSlots; s++) {
        g.glGenBuffers(1, &buffers_[s]);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, buffers_[s]);
        if (g.glBufferStorage != nullptr) {
            const gl::GLbitfield access = gl::MAP_READ_BIT | gl::MAP_PERSISTENT_BIT | gl::MAP_COHERENT_BIT;
            g.glBufferStorage(gl::COPY_WRITE_BUFFER, size, nullptr, access | gl::CLIENT_STORAGE_BIT);
            mapped_[s] = static_cast<const std::byte*>(g.glMapBufferRange(gl::COPY_WRITE_BUFFER, 0, size, access));
        } else {
            g.glBufferData(gl::COPY_WRITE_BUFFER, size, nullptr, gl::DYNAMIC_COPY);
        }
    }
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

int Readback::queue(std::initializer_list<const GpuBuffer*> sources, std::initializer_list<int64_t> sizes) {
    const int slot = next_;
    const auto s = static_cast<size_t>(slot);
    if (fences_[s] != nullptr) return -1;
    int64_t at = 0;
    const int64_t* size = sizes.begin();
    for (const GpuBuffer* source : sources) {
        copy(*source, 0, buffers_[s], at, *size);
        at += *size++;
    }
    fences_[s] = gl::api().glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
    next_ = (slot + 1) % kSlots;
    return slot;
}

void Readback::harvest(const std::function<void(int, const std::byte*)>& take) {
    const gl::Api& g = gl::api();
    for (int n = 0; n < kSlots; n++) {  // the oldest first
        const int slot = (next_ + n) % kSlots;
        const auto s = static_cast<size_t>(slot);
        if (fences_[s] == nullptr) continue;
        const gl::GLenum status = g.glClientWaitSync(fences_[s], gl::SYNC_FLUSH_COMMANDS_BIT, 0);
        if (status != gl::ALREADY_SIGNALED && status != gl::CONDITION_SATISFIED) continue;
        g.glDeleteSync(fences_[s]);
        fences_[s] = nullptr;
        if (mapped_[s] != nullptr) {
            take(slot, mapped_[s]);
            continue;
        }
        g.glBindBuffer(gl::COPY_READ_BUFFER, buffers_[s]);
        const void* data = g.glMapBufferRange(gl::COPY_READ_BUFFER, 0, static_cast<gl::GLsizeiptr>(bytes_), gl::MAP_READ_BIT);
        if (data != nullptr) take(slot, static_cast<const std::byte*>(data));
        g.glUnmapBuffer(gl::COPY_READ_BUFFER);
        g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
    }
}

// ---- pools ---------------------------------------------------------------------------------------

struct GpuBackend::Pool {
    enum { kReset, kPrepSim, kSimulate, kSpawn, kPrepSub, kSubSpawn, kPrepPack, kPack, kPrepDraw, kKernels };

    int32_t effect;
    uint32_t serial;
    bool sorted;  // drawn back to front
    int32_t capacity;
    int32_t words;
    std::array<compute::Kernel, kKernels> kernels;
    // The particles; a pool that takes over from another has these from it.
    GpuBuffer parts, dead, counters, inbox, inbox_counters;
    std::array<GpuBuffer, 2> living;
    size_t current = 0;
    // Its own.
    GpuBuffer args, records, events, requests;
    int32_t event_capacity = kFirstEvents, wanted_events = 0;
    Readback readback;
    std::array<Point, Readback::kSlots> anchors;
    std::vector<float> frames;
    int32_t alive = 0, behind = 0, front = 0, dropped = 0;  // as last read back

    void reset() {
        const compute::Kernel& k = kernels[kReset];
        kernels[kReset].begin();
        k.bind("dead", dead.id());
        k.bind("ctl", counters.id());
        k.bind("inbox_ctl", inbox_counters.id());
        k.dispatch(capacity);
        k.end();
        barrier();
        current = 0;
    }

    void size_events(int32_t count, int64_t& total) {
        event_capacity = count;
        events = GpuBuffer(int64_t{count} * kEventWords * kWord, total);
        readback.resize(MPG_C_SIZE * kWord + events.bytes(), total);
    }
};

GpuBackend::GpuBackend(System& system) : system_(system) {
    static constexpr const char* kNames[kMergedKernels] = {"merged_begin", "cpu_keys", "sort_pad",   "sort_local",
                                                           "sort_global",  "gather",   "merged_draw"};
    for (size_t k = 0; k < kMergedKernels; k++) create(kernels_[k], std::string("fx ") + kNames[k], merged_source(kNames[k]));
    dummy_ = GpuBuffer(16, bytes_);
    volume_ = GpuBuffer(16, bytes_);
    ground_ = GpuBuffer(16, bytes_);
    owner_live_ = GpuBuffer(owner_slots_ * kWord, bytes_);
    owner_live_.clear();
    merged_counters_ = GpuBuffer(MPG_M_SIZE * kWord, bytes_);
    merged_args_ = GpuBuffer(MPG_MA_SIZE * kWord, bytes_);
    grow_merged(MPG_SORT_BLOCK);
    readback_.resize((MPG_M_SIZE + int64_t{owner_slots_}) * kWord, bytes_);
}

GpuBackend::~GpuBackend() = default;

GpuBackend::Pool* GpuBackend::pool(int32_t effect) const {
    const auto p = std::find_if(pools_.begin(), pools_.end(), [&](const auto& x) { return x->effect == effect; });
    return p != pools_.end() ? p->get() : nullptr;
}

int32_t GpuBackend::event_capacity(int32_t effect) const {
    const Pool* p = pool(effect);
    return p != nullptr ? p->event_capacity : 0;
}

void GpuBackend::create_pool(const Compiled& e, Pool* adopt) {
    static constexpr const char* kNames[Pool::kKernels] = {"reset",    "prep_sim",  "simulate", "spawn",    "prep_sub",
                                                           "subspawn", "prep_pack", "pack",     "prep_draw"};
    auto made = std::make_unique<Pool>();
    Pool& p = *made;
    p.effect = e.id;
    p.serial = e.serial;
    p.sorted = e.source.additive < 1.F;
    p.capacity = e.gpu_capacity;
    p.words = kParticleWords + static_cast<int32_t>(e.custom.size());
    for (size_t k = 0; k < Pool::kKernels; k++) {
        create(p.kernels[k], "fx " + e.source.name + "/" + kNames[k], kernel_source(e, kNames[k]));
    }
    const int64_t capacity = p.capacity;
    if (adopt != nullptr) {
        p.parts = std::move(adopt->parts);
        p.dead = std::move(adopt->dead);
        p.living = std::move(adopt->living);
        p.counters = std::move(adopt->counters);
        p.inbox = std::move(adopt->inbox);
        p.inbox_counters = std::move(adopt->inbox_counters);
        p.current = adopt->current;
    } else {
        p.parts = GpuBuffer(capacity * p.words * kWord, bytes_);
        p.dead = GpuBuffer(capacity * kWord, bytes_);
        for (GpuBuffer& b : p.living) b = GpuBuffer(capacity * kWord, bytes_);
        p.counters = GpuBuffer(MPG_C_SIZE * kWord, bytes_);
        p.inbox = GpuBuffer(capacity * kChildWords * kWord, bytes_);
        p.inbox_counters = GpuBuffer(16, bytes_);
    }
    p.args = GpuBuffer(MPG_A_SIZE * kWord, bytes_);
    p.records = GpuBuffer(capacity * MFX_RECORD_SIZE, bytes_);
    p.requests = GpuBuffer(64 * static_cast<int64_t>(sizeof(SpawnRecord)), bytes_);
    p.size_events(kFirstEvents, bytes_);
    p.frames.assign((std::max<size_t>(e.frames.size(), 1) + 3) / 4 * 4, 0.F);
    if (adopt == nullptr) p.reset();
    pools_.push_back(std::move(made));
    order_stale_ = true;
    for (const int32_t t : e.targets) {
        if (system_.effect(t).gpu && pool(t) == nullptr) create_pool(system_.effect(t), nullptr);
    }
}

// A replaced effect needs new kernels: its values are written into them. Its particles go on under them when they have
// the same form, else they are gone.
void GpuBackend::swap_replaced() {
    for (size_t k = pools_.size(); k-- > 0;) {
        const Compiled& now = system_.effect(pools_[k]->effect);
        if (now.serial == pools_[k]->serial) continue;
        const std::unique_ptr<Pool> old = std::move(pools_[k]);
        pools_.erase(pools_.begin() + static_cast<std::ptrdiff_t>(k));
        const bool fits = now.gpu_capacity == old->capacity && kParticleWords + static_cast<int32_t>(now.custom.size()) == old->words;
        if (now.gpu) create_pool(now, fits ? old.get() : nullptr);
    }
}

// Depth first from the pools nothing spawns into.
void GpuBackend::reorder() {
    std::vector<std::unique_ptr<Pool>> left = std::move(pools_);
    pools_.clear();
    const auto targeted = [&](const Pool& p) {
        return std::any_of(left.begin(), left.end(), [&](const auto& other) {
            if (other->effect == p.effect) return false;
            const std::vector<int32_t>& t = system_.effect(other->effect).targets;
            return std::find(t.begin(), t.end(), p.effect) != t.end();
        });
    };
    std::vector<int32_t> starts;
    for (const auto& p : left) {
        if (!targeted(*p)) starts.push_back(p->effect);
    }
    for (const auto& p : left) starts.push_back(p->effect);
    const std::function<void(int32_t)> visit = [&](int32_t effect) {
        const auto p = std::find_if(left.begin(), left.end(), [&](const auto& x) { return x != nullptr && x->effect == effect; });
        if (p == left.end()) return;
        pools_.push_back(std::move(*p));
        left.erase(p);
        for (const int32_t t : system_.effect(effect).targets) visit(t);
    };
    for (const int32_t effect : starts) visit(effect);
    order_stale_ = false;
}

// ---- what particles collide with -----------------------------------------------------------------

void GpuBackend::set_volume(const int32_t origin[3], const int32_t size[3], const uint8_t* heights) {
    has_volume_ = heights != nullptr;
    if (!has_volume_) return;
    const int64_t cells = int64_t{size[0]} * size[1] * size[2];
    std::copy_n(origin, 3, volume_origin_);
    std::copy_n(size, 3, volume_size_);
    if (const int64_t bytes = (cells + 3) / 4 * 4; bytes > volume_.bytes()) volume_ = GpuBuffer(bytes, bytes_);
    volume_.upload(heights, cells);
}

void GpuBackend::set_ground(double x, double z, float cell, int32_t width, int32_t depth, const float* heights) {
    has_ground_ = heights != nullptr;
    if (!has_ground_) return;
    const int64_t bytes = int64_t{width} * depth * kWord;
    if (bytes > ground_.bytes()) ground_ = GpuBuffer(bytes, bytes_);
    ground_.upload(heights, bytes);
    ground_x_ = x;
    ground_z_ = z;
    ground_cell_ = cell;
    ground_size_[0] = width;
    ground_size_[1] = depth;
}

// ---- the frame -----------------------------------------------------------------------------------

void GpuBackend::step(const mfx_frame& frame, gl::GLuint records, int64_t offset, int32_t count, bool sorted) {
    GpuQueue& queue = *system_.gpu();
    frame_++;
    const Point anchor = system_.anchor();

    readback_.harvest([&](int slot, const std::byte* data) {
        const Taken& t = taken_[static_cast<size_t>(slot)];
        if (t.merged) {
            last_merged_ = int_at(data, MPG_M_COUNT);
            last_behind_ = std::min(last_merged_, int_at(data, MPG_M_BEHIND));
            last_cpu_ = t.cpu;
        }
        queue.observe({reinterpret_cast<const int32_t*>(data) + MPG_M_SIZE, static_cast<size_t>(owner_slots_)}, t.frame);
    });
    for (const auto& p : pools_) {
        p->readback.harvest([&](int slot, const std::byte* data) {
            p->alive = int_at(data, MPG_C_OUT);
            p->behind = int_at(data, MPG_C_BEHIND);
            p->front = int_at(data, MPG_C_FRONT);
            p->dropped = int_at(data, MPG_C_DROPPED);
            const int32_t written = int_at(data, MPG_C_EVENTS), kept = std::min(written, p->event_capacity);
            if (written > kept) {
                queue.events_dropped += written - kept;
                p->wanted_events = std::min(kMostEvents, static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(written))));
            }
            const Point then = p->anchors[static_cast<size_t>(slot)];
            const float shift[3] = {static_cast<float>(then.x - anchor.x), static_cast<float>(then.y - anchor.y),
                                    static_cast<float>(then.z - anchor.z)};
            for (int32_t e = 0; e < kept; e++) {
                float v[kEventWords];
                std::memcpy(v, data + (MPG_C_SIZE + int64_t{e} * kEventWords) * kWord, sizeof v);
                const auto owner = std::bit_cast<int32_t>(v[0]);
                if (owner == 0) continue;
                const float at[3] = {v[2] + shift[0], v[3] + shift[1], v[4] + shift[2]};
                queue.post(owner, std::bit_cast<int32_t>(v[1]), at, v + 5);
            }
        });
    }

    float shift[3] = {};
    if (anchored_) {
        shift[0] = static_cast<float>(anchor_.x - anchor.x);
        shift[1] = static_cast<float>(anchor_.y - anchor.y);
        shift[2] = static_cast<float>(anchor_.z - anchor.z);
    }
    anchor_ = anchor;
    anchored_ = true;
    const float dt = std::exchange(queue.pending_dt, 0.F);
    queue.idle_steps = 0;

    swap_replaced();
    requests_by_effect_.assign(static_cast<size_t>(system_.effect_count()), 0);
    int32_t owner = queue.max_owner_slot();
    for (const GpuRequest& r : queue.requests) {
        requests_by_effect_[static_cast<size_t>(r.effect)]++;
        owner = std::max(owner, static_cast<int32_t>(static_cast<uint32_t>(r.owner) >> 8U));
    }
    for (int32_t id = 0; id < system_.effect_count(); id++) {
        if (requests_by_effect_[static_cast<size_t>(id)] > 0 && pool(id) == nullptr && system_.effect(id).gpu) {
            create_pool(system_.effect(id), nullptr);
        }
    }
    grow_owners(owner + 1);
    if (order_stale_) reorder();
    if (std::exchange(queue.clear_requested, false)) {
        owner_live_.clear();
        for (const auto& p : pools_) p->reset();
    }
    planes_ = frustum_planes(view_projection(frame));

    merged_ = !pools_.empty()
              && ((sorted && count > 0) || std::any_of(pools_.begin(), pools_.end(), [](const auto& p) { return p->sorted; }));
    if (merged_) begin_merged(frame, records, offset, count);
    for (const auto& p : pools_) run(*p, frame, dt, shift, requests_by_effect_[static_cast<size_t>(p->effect)]);
    if (merged_) finish_merged();
    const int slot = readback_.queue({&merged_counters_, &owner_live_}, {MPG_M_SIZE * kWord, owner_slots_ * kWord});
    if (slot >= 0) taken_[static_cast<size_t>(slot)] = {frame_, merged_ ? count : 0, merged_};
    queue.requests.clear();
    barrier_due_ = true;
}

void GpuBackend::draws(bool behind, std::vector<Draw>& out) {
    if (std::exchange(barrier_due_, false)) barrier(gl::VERTEX_ATTRIB_ARRAY_BARRIER_BIT | gl::COMMAND_BARRIER_BIT);
    if (merged_) {
        out.push_back({sorted_records_.id(), 0, behind ? last_behind_ : last_merged_ - last_behind_, merged_args_.id(),
                       (behind ? MPG_MA_DRAW_BEHIND : MPG_MA_DRAW_FRONT) * kWord});
        return;
    }
    for (const auto& p : pools_) {
        out.push_back({p->records.id(), 0, behind ? p->behind : p->front, p->args.id(),
                       (behind ? MPG_A_DRAW_BEHIND : MPG_A_DRAW_FRONT) * kWord});
    }
}

int32_t GpuBackend::upload_requests(Pool& p) {
    staging_.clear();
    int32_t total = 0;
    for (const GpuRequest& r : system_.gpu()->requests) {
        if (r.effect != p.effect) continue;
        const Vec3 at = system_.relative({r.x, r.y, r.z});
        const SpawnRecord record{total, r.count, r.owner, r.tint, r.seed, {at.x, at.y, at.z}, {r.dx, r.dy, r.dz}, r.pre_age,
                                 {r.ivx, r.ivy, r.ivz}, r.size_scale, r.speed_scale, {}};
        const auto* bytes = reinterpret_cast<const unsigned char*>(&record);
        staging_.insert(staging_.end(), bytes, bytes + sizeof record);
        total += r.count;
        system_.gpu()->mark_uploaded(r.owner, frame_);
    }
    const auto size = static_cast<int64_t>(staging_.size());
    if (size > p.requests.bytes()) p.requests = GpuBuffer(std::max(size, p.requests.bytes() * 2), bytes_);
    p.requests.upload(staging_.data(), size);
    return total;
}

// The inboxes of what this pool's sub-emitters spawn, for a kernel that fills them.
void GpuBackend::bind_inboxes(const compute::Kernel& k, const Pool& p) const {
    const std::vector<int32_t>& targets = system_.effect(p.effect).targets;
    for (size_t i = 0; i < targets.size(); i++) {
        const std::string name = "sub" + std::to_string(i);
        if (k.binding(name.c_str()) < 0) continue;
        const Pool* t = pool(targets[i]);
        k.bind(name.c_str(), t != nullptr ? t->inbox.id() : dummy_.id());
        k.bind((name + "_ctl").c_str(), t != nullptr ? t->inbox_counters.id() : dummy_.id());
        k.set((name + "_cap").c_str(), t != nullptr ? static_cast<uint32_t>(t->capacity) : 0U);
    }
}

void GpuBackend::run(Pool& p, const mfx_frame& f, float dt, const float shift[3], int32_t requests) {
    if (p.wanted_events > p.event_capacity) p.size_events(p.wanted_events, bytes_);
    const GpuBuffer &in = p.living[p.current], &out = p.living[1 - p.current];
    const float* wind = system_.gpu()->wind;
    const auto capacity = static_cast<uint32_t>(p.capacity);
    const auto pass = [&](int kernel, auto&& body) {
        compute::Kernel& k = p.kernels[static_cast<size_t>(kernel)];
        k.begin();
        body(k);
        k.end();
        barrier();
    };

    pass(Pool::kPrepSim, [&](const compute::Kernel& k) {
        k.bind("ctl", p.counters.id());
        k.bind("args", p.args.id());
        dispatch_groups(1);
    });
    pass(Pool::kSimulate, [&](const compute::Kernel& k) {
        k.bind("parts", p.parts.id());
        k.bind("alive_in", in.id());
        k.bind("alive_out", out.id());
        k.bind("dead", p.dead.id());
        k.bind("ctl", p.counters.id());
        k.bind("events", p.events.id());
        k.bind("owner_live", owner_live_.id());
        k.bind("heights", ground_.id());
        k.bind("volume", volume_.id());
        bind_inboxes(k, p);
        set1(k, "dt", dt);
        set3(k, "wind", wind[0], wind[1], wind[2]);
        set3(k, "shift", shift[0], shift[1], shift[2]);
        k.set("want_events", system_.world() != nullptr ? 1U : 0U);
        k.set("event_cap", static_cast<uint32_t>(p.event_capacity));
        set4(k, "field", static_cast<float>(ground_x_ - anchor_.x), static_cast<float>(ground_z_ - anchor_.z), ground_cell_,
             has_ground_ ? 1.F : 0.F);
        set4(k, "field_size", static_cast<float>(ground_size_[0]), static_cast<float>(ground_size_[1]), static_cast<float>(anchor_.y), 0.F);
        set4(k, "vol_origin", static_cast<float>(volume_origin_[0] - anchor_.x), static_cast<float>(volume_origin_[1] - anchor_.y),
             static_cast<float>(volume_origin_[2] - anchor_.z), has_volume_ ? 1.F : 0.F);
        set4(k, "vol_size", static_cast<float>(volume_size_[0]), static_cast<float>(volume_size_[1]),
             static_cast<float>(volume_size_[2]), 0.F);
        dispatch_indirect(p.args, MPG_A_SIM);
    });
    const int32_t total = requests > 0 ? upload_requests(p) : 0;
    if (total > 0) {
        pass(Pool::kSpawn, [&](const compute::Kernel& k) {
            k.bind("parts", p.parts.id());
            k.bind("reqs", p.requests.id());
            k.bind("dead", p.dead.id());
            k.bind("alive_out", out.id());
            k.bind("ctl", p.counters.id());
            k.bind("owner_live", owner_live_.id());
            bind_inboxes(k, p);
            k.set("req_count", static_cast<uint32_t>(requests));
            k.set("total", static_cast<uint32_t>(total));
            set1(k, "dt", dt);
            set3(k, "wind", wind[0], wind[1], wind[2]);
            k.dispatch(total);
        });
    }
    // What parents, which have had their turn, put into the inbox.
    pass(Pool::kPrepSub, [&](const compute::Kernel& k) {
        k.bind("inbox_ctl", p.inbox_counters.id());
        k.bind("args", p.args.id());
        k.set("inbox_cap", capacity);
        dispatch_groups(1);
    });
    pass(Pool::kSubSpawn, [&](const compute::Kernel& k) {
        k.bind("parts", p.parts.id());
        k.bind("inbox", p.inbox.id());
        k.bind("inbox_ctl", p.inbox_counters.id());
        k.bind("dead", p.dead.id());
        k.bind("alive_out", out.id());
        k.bind("ctl", p.counters.id());
        k.bind("owner_live", owner_live_.id());
        bind_inboxes(k, p);
        k.set("inbox_cap", capacity);
        set1(k, "dt", dt);
        set3(k, "wind", wind[0], wind[1], wind[2]);
        dispatch_indirect(p.args, MPG_A_SUB);
    });
    pass(Pool::kPrepPack, [&](const compute::Kernel& k) {
        k.bind("ctl", p.counters.id());
        k.bind("args", p.args.id());
        dispatch_groups(1);
    });
    const std::vector<int32_t>& codes = system_.effect(p.effect).frames;
    for (size_t i = 0; i < codes.size(); i++) p.frames[i] = static_cast<float>(codes[i]);
    pass(Pool::kPack, [&](const compute::Kernel& k) {
        k.bind("parts", p.parts.id());
        k.bind("alive_out", out.id());
        k.bind("ctl", p.counters.id());
        k.bind("verts", p.records.id());
        k.bind("blend", merged_ ? blend_.id() : dummy_.id());
        k.bind("mkeys", merged_ ? keys_.id() : dummy_.id());
        k.bind("mvals", merged_ ? values_.id() : dummy_.id());
        k.bind("mctl", merged_ ? merged_counters_.id() : dummy_.id());
        k.set4("frames", p.frames.data(), static_cast<int32_t>(p.frames.size() / 4));
        k.set4("planes", planes_.data(), 6);
        set3(k, "offset", static_cast<float>(anchor_.x - f.origin[0]), static_cast<float>(anchor_.y - f.origin[1]),
             static_cast<float>(anchor_.z - f.origin[2]));
        set3(k, "cam", f.camera[0], f.camera[1], f.camera[2]);
        set3(k, "forward", -f.view[2], -f.view[6], -f.view[10]);
        set1(k, "max_dist2", std::isinf(f.max_distance) ? std::numeric_limits<float>::max() : f.max_distance * f.max_distance);
        set_split(k, f);
        k.set("merged", merged_ ? 1U : 0U);
        dispatch_indirect(p.args, MPG_A_PACK);
    });
    pass(Pool::kPrepDraw, [&](const compute::Kernel& k) {
        k.bind("ctl", p.counters.id());
        k.bind("args", p.args.id());
        k.bind("inbox_ctl", p.inbox_counters.id());
        k.set("inbox_cap", capacity);
        dispatch_groups(1);
    });
    barrier(gl::BUFFER_UPDATE_BARRIER_BIT);
    const int slot = p.readback.queue({&p.counters, &p.events}, {MPG_C_SIZE * kWord, p.events.bytes()});
    if (slot >= 0) p.anchors[static_cast<size_t>(slot)] = anchor_;
    p.current = 1 - p.current;
}

// ---- the sort of a merged frame ------------------------------------------------------------------

void GpuBackend::grow_owners(int32_t slots) {
    if (slots <= owner_slots_) return;
    const auto grown = static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(slots)));
    GpuBuffer next(grown * kWord, bytes_);
    next.clear();
    copy(owner_live_, 0, next.id(), 0, owner_slots_ * kWord);
    owner_live_ = std::move(next);
    owner_slots_ = grown;
    readback_.resize((MPG_M_SIZE + int64_t{grown}) * kWord, bytes_);
}

void GpuBackend::grow_merged(int64_t records) {
    if (records <= merged_capacity_) return;
    merged_capacity_ = static_cast<int32_t>(std::bit_ceil(static_cast<uint32_t>(records)));
    blend_ = GpuBuffer(int64_t{merged_capacity_} * MFX_RECORD_SIZE, bytes_);
    sorted_records_ = GpuBuffer(int64_t{merged_capacity_} * MFX_RECORD_SIZE, bytes_);
    keys_ = GpuBuffer(merged_capacity_ * kWord, bytes_);
    values_ = GpuBuffer(merged_capacity_ * kWord, bytes_);
}

void GpuBackend::begin_merged(const mfx_frame& f, gl::GLuint records, int64_t offset, int32_t count) {
    int64_t needed = count;
    for (const auto& p : pools_) needed += p->capacity;
    grow_merged(needed);
    compute::Kernel& begin = kernels_[kBegin];
    begin.begin();
    begin.bind("mctl", merged_counters_.id());
    begin.set("cpu_count", static_cast<uint32_t>(count));
    dispatch_groups(1);
    begin.end();
    if (count > 0) {
        const gl::Api& g = gl::api();
        g.glBindBuffer(gl::COPY_READ_BUFFER, records);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, blend_.id());
        g.glCopyBufferSubData(gl::COPY_READ_BUFFER, gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(offset), 0,
                              static_cast<gl::GLsizeiptr>(count) * MFX_RECORD_SIZE);
        g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    }
    barrier(kBarrier | gl::BUFFER_UPDATE_BARRIER_BIT);
    if (count > 0) {
        compute::Kernel& k = kernels_[kCpuKeys];
        k.begin();
        k.bind("blend", blend_.id());
        k.bind("mkeys", keys_.id());
        k.bind("mvals", values_.id());
        k.bind("mctl", merged_counters_.id());
        k.set("cpu_count", static_cast<uint32_t>(count));
        set3(k, "cam", f.camera[0], f.camera[1], f.camera[2]);
        set3(k, "forward", -f.view[2], -f.view[6], -f.view[10]);
        set_split(k, f);
        k.dispatch(count);
        k.end();
        barrier();
    }
    // Room for this frame's CPU records and twice the GPU's last known ones: they grow.
    const int64_t want = count + 2LL * std::max(0, last_merged_ - last_cpu_) + MPG_SORT_BLOCK;
    sort_size_ = MPG_SORT_BLOCK;
    while (sort_size_ < want && sort_size_ < merged_capacity_) sort_size_ *= 2;
}

void GpuBackend::sort_blocks(uint32_t stage) {
    compute::Kernel& k = kernels_[kLocal];
    k.begin();
    k.bind("mkeys", keys_.id());
    k.bind("mvals", values_.id());
    k.set("stage_k", stage);
    dispatch_groups(sort_size_ / MPG_SORT_BLOCK);
    k.end();
    barrier();
}

void GpuBackend::finish_merged() {
    const auto size = static_cast<uint32_t>(sort_size_);
    compute::Kernel& pad = kernels_[kPad];
    pad.begin();
    pad.bind("mctl", merged_counters_.id());
    pad.bind("mkeys", keys_.id());
    pad.bind("mvals", values_.id());
    pad.set("sort_size", size);
    pad.dispatch(sort_size_);
    pad.end();
    barrier();
    sort_blocks(0);
    for (uint32_t k = MPG_SORT_BLOCK * 2; k <= size; k *= 2) {
        compute::Kernel& global = kernels_[kGlobal];
        global.begin();
        global.bind("mkeys", keys_.id());
        global.bind("mvals", values_.id());
        global.set("stage_k", k);
        global.set("sort_size", size);
        for (uint32_t j = k / 2; j >= MPG_SORT_BLOCK; j /= 2) {
            global.set("stage_j", j);
            global.dispatch(sort_size_ / 2);
            barrier();
        }
        global.end();
        sort_blocks(k);
    }
    compute::Kernel& gather = kernels_[kGather];
    gather.begin();
    gather.bind("blend", blend_.id());
    gather.bind("mvals", values_.id());
    gather.bind("mctl", merged_counters_.id());
    gather.bind("draw_verts", sorted_records_.id());
    gather.set("sort_size", size);
    gather.dispatch(sort_size_);
    gather.end();
    barrier();
    compute::Kernel& draw = kernels_[kDraw];
    draw.begin();
    draw.bind("mctl", merged_counters_.id());
    draw.bind("margs", merged_args_.id());
    draw.set("sort_size", size);
    dispatch_groups(1);
    draw.end();
    barrier(kBarrier | gl::BUFFER_UPDATE_BARRIER_BIT);
}

// ---- numbers -------------------------------------------------------------------------------------

int32_t GpuBackend::alive() const {
    int32_t n = 0;
    for (const auto& p : pools_) n += p->alive;
    return n;
}

int32_t GpuBackend::visible() const {
    if (merged_) return last_merged_;
    int32_t n = 0;
    for (const auto& p : pools_) n += p->behind + p->front;
    return n;
}

int64_t GpuBackend::spawns_dropped() const {
    int64_t n = 0;
    for (const auto& p : pools_) n += p->dropped;
    return n;
}

}  // namespace mason::particles
