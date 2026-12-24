// The arena allocator (arena.hpp).

#include "arena.hpp"

namespace mason::terrain {

ArenaAllocator::ArenaAllocator(int32_t capacity)
    : head_(new Segment{0, capacity, true}), capacity_(capacity) {}

ArenaAllocator::~ArenaAllocator() {
    while (head_ != nullptr) {
        Segment* next = head_->next;
        delete head_;
        head_ = next;
    }
}

Segment* ArenaAllocator::allocate(int32_t length) {
    Segment* best = nullptr;
    for (Segment* s = head_; s != nullptr; s = s->next) {
        if (!s->free || s->length < length) continue;
        if (best == nullptr || s->length < best->length) best = s;
        if (s->length == length) break;
    }
    if (best == nullptr) return nullptr;
    Segment* result = best;
    if (best->length != length) {
        result = new Segment{best->offset + best->length - length, length, false, best, best->next};
        if (result->next != nullptr) result->next->prev = result;
        best->length -= length;
        best->next = result;
    }
    result->free = false;
    used_ += length;
    revision_++;
    return result;
}

void ArenaAllocator::release(Segment* segment) {
    segment->free = true;
    used_ -= segment->length;
    revision_++;
    if (segment->next != nullptr && segment->next->free) absorb_next(segment);
    if (segment->prev != nullptr && segment->prev->free) absorb_next(segment->prev);
}

void ArenaAllocator::absorb_next(Segment* a) {
    Segment* b = a->next;
    a->length += b->length;
    a->next = b->next;
    if (a->next != nullptr) a->next->prev = a;
    delete b;
}

void ArenaAllocator::extend(int64_t capacity) {
    if (capacity <= capacity_) return;
    const auto added = static_cast<int32_t>(capacity - capacity_);
    Segment* tail = head_;
    while (tail->next != nullptr) tail = tail->next;
    if (tail->free) {
        tail->length += added;
    } else {
        tail->next = new Segment{static_cast<int32_t>(capacity_), added, true, tail, nullptr};
    }
    capacity_ = capacity;
}

std::vector<Move> ArenaAllocator::compact(int64_t capacity) {
    revision_++;
    std::vector<Move> moves;
    const auto free_length = static_cast<int32_t>(capacity - used_);
    auto* span = new Segment{0, free_length, true};
    Segment* last = span;
    int32_t to = free_length;
    for (Segment* s = head_; s != nullptr;) {
        Segment* next = s->next;
        if (s->free) {
            delete s;
        } else {
            if (!moves.empty() && s->offset == moves.back().from + moves.back().length) {
                moves.back().length += s->length;
            } else {
                moves.push_back(Move{s->offset, to, s->length});
            }
            s->offset = to;
            to += s->length;
            last->next = s;
            s->prev = last;
            last = s;
        }
        s = next;
    }
    last->next = nullptr;
    head_ = span;
    if (free_length == 0 && span->next != nullptr) {
        head_ = span->next;
        head_->prev = nullptr;
        delete span;
    }
    capacity_ = capacity;
    return moves;
}

}  // namespace mason::terrain
