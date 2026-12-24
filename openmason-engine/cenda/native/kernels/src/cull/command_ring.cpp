// The culling passes' command ring (command_ring.hpp).

#include "command_ring.hpp"

#include <algorithm>

namespace gl = cenda::gl;

namespace mason::cull {

int64_t CommandRing::allocate(int64_t bytes) {
    if (buffer_ == 0) {
        // Storage ranges must honour the driver's alignment; indirect offsets need 4.
        gl::GLint align = 0;
        gl::api().glGetIntegerv(gl::SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &align);
        alignment_ = std::max(4, align);
        create(kInitial);
    }
    const int64_t size = (bytes + alignment_ - 1) / alignment_ * alignment_;
    if (size > slice_bytes_) grow(size);
    const int64_t slice_end = (head_ / slice_bytes_ + 1) * slice_bytes_;
    if (head_ + size > slice_end) head_ = slice_end >= capacity_ ? 0 : slice_end;
    auto slice = static_cast<int>(head_ / slice_bytes_);
    if (slice != current_) {
        // Lapped by this round, or still being drawn from: take new space rather than wait.
        if (touched_[slice] || !reclaim(slice)) {
            grow(size);
            slice = 0;
        }
        current_ = slice;
    }
    touched_[slice] = true;
    const int64_t offset = head_;
    head_ += size;
    if (head_ >= capacity_) head_ = 0;
    return offset;
}

void CommandRing::end_round() {
    const gl::Api43& g = *gl::api43();
    for (int i = 0; i < kSlices; i++) {
        if (!touched_[i]) continue;
        if (fences_[i] != nullptr) g.glDeleteSync(fences_[i]);
        fences_[i] = g.glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
        touched_[i] = false;
    }
    for (gl::GLuint id : retired_) gl::api().glDeleteBuffers(1, &id);  // the driver keeps it for queued draws
    retired_.clear();
}

// Whether a slice may be written again. Below the size cap it never waits: false means grow.
bool CommandRing::reclaim(int slice) {
    if (fences_[slice] == nullptr) return true;
    const gl::Api43& g = *gl::api43();
    gl::GLenum status = g.glClientWaitSync(fences_[slice], 0, 0);
    if (status != gl::ALREADY_SIGNALED && status != gl::CONDITION_SATISFIED) {
        if (capacity_ < kMaximum) return false;
        gl::GLbitfield flags = gl::SYNC_FLUSH_COMMANDS_BIT;
        do {
            status = g.glClientWaitSync(fences_[slice], flags, 1000000);
            flags = 0;
        } while (status == gl::TIMEOUT_EXPIRED);
    }
    g.glDeleteSync(fences_[slice]);
    fences_[slice] = nullptr;
    return true;
}

void CommandRing::grow(int64_t slice) {
    int64_t target = capacity_ * 2;
    while (target / kSlices < slice) target *= 2;
    retired_.push_back(buffer_);
    for (int i = 0; i < kSlices; i++) {
        if (fences_[i] != nullptr) gl::api43()->glDeleteSync(fences_[i]);  // they guard the old buffer only
        fences_[i] = nullptr;
        touched_[i] = false;
    }
    create(target);
}

void CommandRing::create(int64_t bytes) {
    const gl::Api& g = gl::api();
    capacity_ = bytes;
    slice_bytes_ = bytes / kSlices;
    head_ = 0;
    current_ = -1;
    g.glGenBuffers(1, &buffer_);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, buffer_);
    g.glBufferData(gl::COPY_WRITE_BUFFER, static_cast<gl::GLsizeiptr>(bytes), nullptr, gl::DYNAMIC_COPY);
    g.glBindBuffer(gl::COPY_WRITE_BUFFER, 0);
}

void CommandRing::destroy() {
    if (gl::api43() == nullptr) return;
    for (gl::GLsync& fence : fences_) {
        if (fence != nullptr) gl::api43()->glDeleteSync(fence);
        fence = nullptr;
    }
    if (buffer_ != 0) retired_.push_back(buffer_);
    for (gl::GLuint id : retired_) gl::api().glDeleteBuffers(1, &id);
    retired_.clear();
    buffer_ = 0;
}

}  // namespace mason::cull
