#include "gpu_queue.hpp"

#include "fx_world.hpp"

#include <algorithm>

namespace mason::particles {

GpuQueue::GpuQueue() {
    requests.reserve(kRequests);
    inbox_.reserve(kInbox);
}

bool GpuQueue::request(GpuRequest r) {
    if (requests.size() == kRequests) {
        requests_dropped++;
        return false;
    }
    seeds_ += 0x9E3779B9U;
    r.seed = seeds_;
    requests.push_back(r);
    return true;
}

GpuQueue::Entry* GpuQueue::find(int32_t owner) {
    const auto slot = static_cast<size_t>(static_cast<uint32_t>(owner) >> 8U);
    if (slot >= index_.size() || index_[slot] < 0) return nullptr;
    return &ledger_[static_cast<size_t>(index_[slot])];
}

void GpuQueue::hold(int32_t owner, int32_t count, double until) {
    const auto slot = static_cast<size_t>(static_cast<uint32_t>(owner) >> 8U);
    if (slot == 0 || count <= 0) return;
    if (slot >= index_.size()) index_.resize(std::max(slot + 1, index_.size() * 2), -1);
    if (index_[slot] < 0) {
        index_[slot] = static_cast<int32_t>(ledger_.size());
        ledger_.push_back({static_cast<int32_t>(slot), 0, until, 0, false});
    }
    Entry& e = ledger_[static_cast<size_t>(index_[slot])];
    e.pending += count;
    e.expiry = std::max(e.expiry, until);
    e.uploaded = std::numeric_limits<int64_t>::max();
    e.drained = false;
}

void GpuQueue::mark_uploaded(int32_t owner, int64_t frame) {
    if (Entry* e = find(owner)) e->uploaded = frame;
}

void GpuQueue::observe(std::span<const int32_t> counts, int64_t frame) {
    for (Entry& e : ledger_) {
        const auto slot = static_cast<size_t>(e.slot);
        if (slot < counts.size() && e.uploaded <= frame && counts[slot] <= 0) e.drained = true;
    }
}

void GpuQueue::retire_at(size_t i, World* world) {
    const Entry gone = ledger_[i];
    ledger_[i] = ledger_.back();
    index_[static_cast<size_t>(ledger_[i].slot)] = static_cast<int32_t>(i);
    ledger_.pop_back();
    index_[static_cast<size_t>(gone.slot)] = -1;
    if (world != nullptr) world->retired(gone.slot, gone.pending);
}

void GpuQueue::retire(double now, World* world) {
    for (size_t i = ledger_.size(); i-- > 0;) {
        if (ledger_[i].expiry <= now || ledger_[i].drained) retire_at(i, world);
    }
}

void GpuQueue::settle(World* world) {
    for (size_t i = ledger_.size(); i-- > 0;) retire_at(i, world);
}

int32_t GpuQueue::max_owner_slot() const {
    int32_t max = 0;
    for (const Entry& e : ledger_) max = std::max(max, e.slot);
    return max;
}

int32_t GpuQueue::held() const {
    int32_t n = 0;
    for (const Entry& e : ledger_) n += e.pending;
    return n;
}

void GpuQueue::post(int32_t owner, int32_t kind, const float at[3], const float velocity[3]) {
    if (inbox_.size() == kInbox) {
        events_dropped++;
        return;
    }
    inbox_.push_back({owner, kind, {at[0], at[1], at[2]}, {velocity[0], velocity[1], velocity[2]}});
}

void GpuQueue::deliver(World* world) {
    if (world != nullptr) {
        for (const Event& e : inbox_) {
            const Vec3 at{e.at[0], e.at[1], e.at[2]}, velocity{e.velocity[0], e.velocity[1], e.velocity[2]};
            // The ledger counts the dead, not their events.
            if (e.kind == kDeath) world->death_event(e.owner, at, velocity); else world->collided(e.owner, at, velocity);
        }
    }
    inbox_.clear();
}

void GpuQueue::clear() {
    requests.clear();
    inbox_.clear();
    ledger_.clear();
    std::fill(index_.begin(), index_.end(), -1);
    clear_requested = true;
}

}  // namespace mason::particles
