// What the simulation leaves for the GPU backend and what comes back (gpu_backend.cpp): spawn requests, the ledger that
// says when an owner's particles are gone, and events read back. No GL.
#pragma once

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace mason::particles {

class World;
struct Compiled;

struct GpuRequest {
    int32_t effect;
    int32_t count;
    uint32_t tint;
    int32_t owner;
    uint32_t seed;
    double x, y, z;  // in the world: the anchor may move before the upload
    float dx, dy, dz;
    float pre_age;
    float ivx, ivy, ivz;
    float size_scale, speed_scale;
};

class GpuQueue {
public:
    static constexpr size_t kRequests = 4096;
    static constexpr size_t kInbox = 8192;
    static constexpr double kReadbackLatency = 0.25;  // seconds an event may come after what caused it
    enum Kind : int32_t { kDeath = 0, kCollision = 1 };

    GpuQueue();

    // False when the frame's table is full.
    bool request(GpuRequest request);

    // ---- the ledger, by owner slot (owner >> 8) ----
    // `count` particles of the owner are certainly gone at `until`.
    void hold(int32_t owner, int32_t count, double until);
    void mark_uploaded(int32_t owner, int64_t frame);
    // Live particles per owner slot as of `frame`: whoever has none, and had uploaded everything by then, is done.
    void observe(std::span<const int32_t> counts, int64_t frame);
    void retire(double now, World* world);
    void settle(World* world);  // everyone, now
    [[nodiscard]] int32_t max_owner_slot() const;
    [[nodiscard]] int32_t held() const;

    // ---- the inbox ----
    void post(int32_t owner, int32_t kind, const float at[3], const float velocity[3]);
    void deliver(World* world);

    void clear();

    std::vector<GpuRequest> requests;
    int64_t requests_dropped = 0;
    int64_t events_dropped = 0;
    // What the backend has not simulated yet.
    float pending_dt = 0.F;
    float wind[3] = {};
    bool clear_requested = false;
    int32_t idle_steps = 0;

private:
    struct Entry {
        int32_t slot;
        int32_t pending;
        double expiry;
        int64_t uploaded;  // the frame that took the latest request
        bool drained;
    };
    struct Event {
        int32_t owner, kind;
        float at[3], velocity[3];
    };

    Entry* find(int32_t owner);
    void retire_at(size_t index, World* world);

    std::vector<Entry> ledger_;
    std::vector<int32_t> index_;  // by slot: its place in the ledger, -1 = not in it
    std::vector<Event> inbox_;
    uint32_t seeds_ = 0x2545F491U;
};

}  // namespace mason::particles
