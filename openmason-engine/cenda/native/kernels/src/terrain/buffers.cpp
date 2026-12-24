// Terrain mesh memory (buffers.hpp).

#include "buffers.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>

namespace mason::terrain {

namespace {

thread_local std::string t_error;

int64_t aligned(int64_t value, int64_t step) { return (value + step - 1) / step * step; }

bool signalled(gl::GLenum status) { return status == gl::ALREADY_SIGNALED || status == gl::CONDITION_SATISFIED; }

}  // namespace

void set_error(const char* text) { t_error = text; }

const char* last_error() { return t_error.c_str(); }

// ---- the upload ring ----------------------------------------------------------------------------

bool StagingRing::create() {
    tried_ = true;
    const gl::Api& g = gl::api();
    if (g.glBufferStorage == nullptr) return false;
    mvr_budget budget;
    mvr_budget_for(0, &budget);
    slice_bytes_ = std::clamp<int64_t>(budget.pool_bytes[MVR_STAGING], 1 << 20, 256 << 20) / kSlices / 4096 * 4096;
    const int64_t bytes = slice_bytes_ * kSlices;
    const gl::GLbitfield access = gl::MAP_WRITE_BIT | gl::MAP_PERSISTENT_BIT | gl::MAP_COHERENT_BIT;
    g.glGenBuffers(1, &buffer_);
    g.glBindBuffer(gl::COPY_READ_BUFFER, buffer_);
    g.glBufferStorage(gl::COPY_READ_BUFFER, static_cast<gl::GLsizeiptr>(bytes), nullptr, access);
    mapped_ = static_cast<unsigned char*>(
        g.glMapBufferRange(gl::COPY_READ_BUFFER, 0, static_cast<gl::GLsizeiptr>(bytes), access));
    g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
    if (mapped_ == nullptr) {
        g.glDeleteBuffers(1, &buffer_);
        buffer_ = 0;
        return false;
    }
    capacity_ = bytes;
    return true;
}

StagingRing::~StagingRing() {
    if (buffer_ == 0) return;
    const gl::Api& g = gl::api();
    for (gl::GLsync fence : fences_) {
        if (fence != nullptr) g.glDeleteSync(fence);
    }
    g.glDeleteBuffers(1, &buffer_);  // unmaps it
}

bool StagingRing::upload(gl::GLuint target, int64_t offset, const void* data, int64_t bytes) {
    if (!tried_) create();
    if (mapped_ == nullptr || bytes > slice_bytes_ || (bytes & 3) != 0 || (offset & 3) != 0) return false;
    // An upload stays inside one slice.
    const int64_t slice_end = (head_ / slice_bytes_ + 1) * slice_bytes_;
    if (head_ + bytes > slice_end) head_ = slice_end >= capacity_ ? 0 : slice_end;
    const auto slice = static_cast<int>(head_ / slice_bytes_);
    if (slice != current_) {
        if (current_ >= 0) fence(current_);
        wait(slice);
        current_ = slice;
    }
    std::memcpy(mapped_ + head_, data, static_cast<size_t>(bytes));
    const gl::Api& g = gl::api();
    g.glBindBuffer(gl::COPY_READ_BUFFER, buffer_);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, target);
    g.glCopyBufferSubData(gl::COPY_READ_BUFFER, gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(head_),
                          static_cast<gl::GLsizeiptr>(offset), static_cast<gl::GLsizeiptr>(bytes));
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
    head_ = aligned(head_ + bytes, 64);
    if (head_ >= capacity_) {
        fence(current_);
        head_ = 0;
        current_ = -1;
    }
    return true;
}

void StagingRing::fence(int slice) {
    const gl::Api& g = gl::api();
    if (fences_[slice] != nullptr) g.glDeleteSync(fences_[slice]);
    fences_[slice] = g.glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
}

// The copies of the last lap must be done before the slice is written again.
void StagingRing::wait(int slice) {
    if (fences_[slice] == nullptr) return;
    const gl::Api& g = gl::api();
    gl::GLbitfield flags = gl::SYNC_FLUSH_COMMANDS_BIT;
    gl::GLenum status = gl::TIMEOUT_EXPIRED;
    while (status == gl::TIMEOUT_EXPIRED) {
        status = g.glClientWaitSync(fences_[slice], flags, 1000000);
        flags = 0;
    }
    g.glDeleteSync(fences_[slice]);
    fences_[slice] = nullptr;
}

// ---- what arenas share ---------------------------------------------------------------------------

Context::~Context() {
    for (gl::GLuint& id : quads_) {
        if (id != 0) gl::api().glDeleteBuffers(1, &id);
    }
}

gl::GLuint Context::quad_indices(bool stored) {
    gl::GLuint& id = quads_[stored ? 1 : 0];
    if (id != 0 || dry) return id;
    static constexpr uint16_t kPulled[6] = {0, 2, 1, 0, 3, 2};
    static constexpr uint16_t kStored[6] = {0, 1, 2, 0, 2, 3};
    std::vector<uint16_t> indices;
    indices.reserve(static_cast<size_t>(kQuadsPerDraw) * 6);
    for (int32_t q = 0; q < kQuadsPerDraw; q++) {
        for (uint16_t corner : stored ? kStored : kPulled) indices.push_back(static_cast<uint16_t>(q * 4 + corner));
    }
    const gl::Api& g = gl::api();
    g.glGenBuffers(1, &id);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, id);
    g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(indices.size() * sizeof(uint16_t)),
                   indices.data(), gl::STATIC_DRAW);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    return id;
}

bool Context::sparse_ready() {
    if (sparse_state_ < 0) {
        sparse_state_ = 0;
        if (dry) {
            page_ = dry_page;
            sparse_state_ = sparse ? 1 : 0;
        } else if (sparse && gl::api().glBufferPageCommitmentARB != nullptr) {
            gl::GLint page = 0;
            gl::api().glGetIntegerv(gl::SPARSE_BUFFER_PAGE_SIZE_ARB, &page);
            page_ = page > 0 ? page : 65536;
            sparse_state_ = 1;
        }
    }
    return sparse_state_ == 1;
}

void Context::upload(gl::GLuint buffer, int64_t offset, const void* data, int64_t bytes) {
    if (dry || bytes == 0 || (staging && ring.upload(buffer, offset, data, bytes))) return;
    const gl::Api& g = gl::api();
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, buffer);
    g.glBufferSubData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(offset), static_cast<gl::GLsizeiptr>(bytes),
                      data);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

// ---- one arena ------------------------------------------------------------------------------------

BufferArena::BufferArena(Context& context, int32_t element_bytes, int64_t initial_bytes, const mvr_arena& policy,
                         int32_t align)
    : context_(context),
      element_(element_bytes),
      policy_(policy),
      initial_(std::clamp<int64_t>(initial_bytes / element_bytes, 1024, std::numeric_limits<int32_t>::max())),
      allocator_(static_cast<int32_t>(initial_)) {
    policy_.align = align;
    if (policy.sparse != 0 && context.sparse_ready()) {
        page_ = context.page_bytes();
        const int64_t first = initial_ * element_;
        reserved_ = aligned(std::max(std::clamp<int64_t>(first * 32, 16 << 20, 128 << 20), first * 2), page_);
        pages_.resize(static_cast<size_t>(reserved_ / page_));
        buffer_ = reserve(reserved_);
        return;
    }
    if (!context.dry) {
        const gl::Api& g = gl::api();
        g.glGenBuffers(1, &buffer_);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, buffer_);
        g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(initial_ * element_), nullptr, gl::STATIC_DRAW);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    }
    track(initial_ * element_);
}

BufferArena::~BufferArena() {
    track(-bytes_);
    if (context_.dry) return;
    if (pending_fence_ != nullptr) gl::api().glDeleteSync(pending_fence_);
    if (buffer_ != 0) gl::api().glDeleteBuffers(1, &buffer_);
}

void BufferArena::track(int64_t delta) {
    bytes_ += delta;
    context_.mesh_bytes += delta;
}

gl::GLuint BufferArena::reserve(int64_t bytes) const {
    if (context_.dry) return 0;
    const gl::Api& g = gl::api();
    gl::GLuint id = 0;
    g.glGenBuffers(1, &id);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, id);
    g.glBufferStorage(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(bytes), nullptr,
                      gl::DYNAMIC_STORAGE_BIT | gl::SPARSE_STORAGE_BIT_ARB);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
    return id;
}

Segment* BufferArena::add(const void* data, int32_t count, int64_t limit) {
    Segment* segment = allocate(count, limit);
    if (segment == nullptr) return nullptr;
    const int64_t from = static_cast<int64_t>(segment->offset) * element_;
    const int64_t bytes = static_cast<int64_t>(count) * element_;
    if (page_ > 0) commit(from, from + bytes);
    context_.upload(buffer_, from, data, bytes);
    return segment;
}

void BufferArena::remove(Segment* segment) { allocator_.release(segment); }

Segment* BufferArena::allocate(int32_t count, int64_t limit) {
    if (count <= 0) {
        set_error("a mesh needs at least one element");
        return nullptr;
    }
    if (Segment* segment = allocator_.allocate(count)) return segment;
    const int64_t capacity = allocator_.capacity();
    int64_t grown = mvr_grown(allocator_.used() + count, capacity, policy_.growth, policy_.reserve, policy_.align);
    // Growing in place compacts nothing, so the added tail alone must hold the mesh.
    const int64_t extended =
        page_ > 0 ? mvr_grown_in_place(grown, capacity, count, policy_.reserve, policy_.align) : 0;
    const bool in_place = page_ > 0 && extended * element_ <= reserved_;
    const int64_t target = in_place ? extended : grown;
    if (target > std::numeric_limits<int32_t>::max() || (limit > 0 && target > limit)) {
        set_error("the mesh arena is at its size limit");
        return nullptr;
    }
    if (in_place) {
        allocator_.extend(target);
    } else {
        resize(target);
    }
    Segment* segment = allocator_.allocate(count);
    if (segment == nullptr) set_error("the mesh arena could not grow enough");
    return segment;
}

// A new buffer of `capacity` elements with every live segment packed at its tail.
void BufferArena::resize(int64_t capacity) {
    const std::vector<Move> moves = allocator_.compact(capacity);
    int64_t bytes = capacity * element_;
    const gl::GLuint old = buffer_;
    const gl::Api& g = gl::api();
    if (page_ > 0) {
        reserved_ = aligned(std::max(reserved_ * 2, bytes * 2), page_);
        bytes = aligned(bytes, page_);
        buffer_ = reserve(reserved_);
        if (!context_.dry) {
            g.glBindBuffer(gl::COPY_WRITE_BUFFER, buffer_);
            g.glBufferPageCommitmentARB(gl::COPY_WRITE_BUFFER, 0, static_cast<gl::GLsizeiptr>(bytes), gl::TRUE_);
        }
        if (pending_fence_ != nullptr) g.glDeleteSync(pending_fence_);
        pending_fence_ = nullptr;
        pages_.assign(static_cast<size_t>(reserved_ / page_), false);
        committed_ = bytes / page_;
        std::fill_n(pages_.begin(), committed_, true);
    } else if (!context_.dry) {
        g.glGenBuffers(1, &buffer_);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, buffer_);
        g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(bytes), nullptr, gl::STATIC_DRAW);
    }
    if (!context_.dry) g.glBindBuffer(gl::COPY_READ_BUFFER, old);
    for (const Move& m : moves) {
        copied_ += static_cast<int64_t>(m.length) * element_;
        if (context_.dry) continue;
        g.glCopyBufferSubData(gl::COPY_READ_BUFFER, gl::COPY_WRITE_BUFFER,
                              static_cast<gl::GLsizeiptr>(m.from) * element_, static_cast<gl::GLsizeiptr>(m.to) * element_,
                              static_cast<gl::GLsizeiptr>(m.length) * element_);
    }
    if (!context_.dry) {
        g.glBindBuffer(gl::COPY_READ_BUFFER, 0);
        g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
        g.glDeleteBuffers(1, &old);
    }
    generation_++;
    track(bytes - bytes_);
}

void BufferArena::commit(int64_t from, int64_t to) {
    const int64_t first = from / page_;
    const int64_t end = (to + page_ - 1) / page_;
    // A page in use again leaves the schedule: if it dies once more it must wait behind a new fence.
    if (pending_fence_ != nullptr) std::fill(pending_.begin() + first, pending_.begin() + end, false);
    bool bound = false;
    for (int64_t p = first; p < end;) {
        if (pages_[static_cast<size_t>(p)]) {
            p++;
            continue;
        }
        const int64_t start = p;
        while (p < end && !pages_[static_cast<size_t>(p)]) pages_[static_cast<size_t>(p++)] = true;
        committed_ += p - start;
        track((p - start) * page_);
        if (context_.dry) continue;
        if (!bound) gl::api().glBindBuffer(gl::COPY_WRITE_BUFFER, buffer_);
        bound = true;
        gl::api().glBufferPageCommitmentARB(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(start * page_),
                                            static_cast<gl::GLsizeiptr>((p - start) * page_), gl::TRUE_);
    }
    if (bound) gl::api().glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

bool BufferArena::trim() {
    if (page_ > 0) return sweep();
    const int64_t target = mvr_trimmed(allocator_.used(), allocator_.capacity(), initial_, policy_.trim, policy_.reserve,
                                       policy_.align);
    if (target <= 0) return false;
    resize(target);
    return true;
}

// Gives pages back in two steps. A page is dead as soon as the last mesh on it is freed, but draws queued in
// earlier frames may still read that mesh, and GL does not order a commitment change against them: taking the
// page at once draws garbage. So the dead pages are noted behind a fence, and freed once it has passed if they
// are still dead.
bool BufferArena::sweep() {
    if (policy_.trim <= 0) return false;
    if (pending_fence_ != nullptr) {
        if (!signalled(gl::api().glClientWaitSync(pending_fence_, 0, 0))) return false;
        gl::api().glDeleteSync(pending_fence_);
        pending_fence_ = nullptr;
        std::vector<bool> dead = dead_pages();
        bool any = false;
        for (size_t p = 0; p < dead.size(); p++) {
            dead[p] = dead[p] && pending_[p];
            any = any || dead[p];
        }
        if (any) decommit(dead);
        return any;
    }
    // Worth it once an eighth of the memory is dead.
    const int64_t committed = committed_ * page_;
    const int64_t used = allocator_.used() * element_;
    if (committed == 0 || (used > 0 && (committed - used) * 8 < committed)) return false;
    if (allocator_.revision() == swept_revision_) return false;
    std::vector<bool> dead = dead_pages();
    const int64_t bytes = std::count(dead.begin(), dead.end(), true) * page_;
    if (bytes == 0 || (used > 0 && bytes * 8 < committed)) {
        swept_revision_ = allocator_.revision();
        return false;
    }
    if (context_.dry) {
        decommit(dead);
        return true;
    }
    pending_ = std::move(dead);
    pending_fence_ = gl::api().glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
    return false;
}

std::vector<bool> BufferArena::dead_pages() const {
    std::vector<bool> dead = pages_;
    for (const Segment* s = allocator_.first(); s != nullptr; s = s->next) {
        if (s->free) continue;
        const int64_t from = static_cast<int64_t>(s->offset) * element_ / page_;
        const int64_t to = ((static_cast<int64_t>(s->offset) + s->length) * element_ - 1) / page_;
        for (int64_t p = from; p <= to; p++) dead[static_cast<size_t>(p)] = false;
    }
    return dead;
}

void BufferArena::decommit(const std::vector<bool>& dead) {
    if (!context_.dry) gl::api().glBindBuffer(gl::COPY_WRITE_BUFFER, buffer_);
    for (size_t p = 0; p < dead.size();) {
        if (!dead[p]) {
            p++;
            continue;
        }
        const size_t start = p;
        while (p < dead.size() && dead[p]) pages_[p++] = false;
        const auto run = static_cast<int64_t>(p - start);
        committed_ -= run;
        track(-run * page_);
        if (!context_.dry) {
            gl::api().glBufferPageCommitmentARB(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(start) * page_,
                                                static_cast<gl::GLsizeiptr>(run * page_), gl::FALSE_);
        }
    }
    if (!context_.dry) gl::api().glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

}  // namespace mason::terrain
