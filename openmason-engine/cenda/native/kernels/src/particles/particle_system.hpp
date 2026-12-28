// The particle simulation: one pool with a fixed budget, its effects, emitters and sub-emitter events (mason/particles.h).
#pragma once

#include "fx_math.hpp"
#include "fx_program.hpp"
#include "gpu_queue.hpp"
#include "sprites.hpp"

#include "mason/particles.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace mason::particles {

class World;

inline constexpr int32_t kMaxCapacity = MFX_MAX_PARTICLES;
inline constexpr int32_t kInitialSlots = 256;
inline constexpr float kMaxStep = 0.25F;
inline constexpr size_t kEventCapacity = 8192;
inline constexpr float kCollisionStep = 0.4F;  // blocks a particle moves between two looks at the collider
inline constexpr float kImpactSpeed = 1.F;     // below it a hit sets nothing off
inline constexpr int32_t kChunk = 256;         // particles an instruction runs over at once
inline constexpr int32_t kGpuIdleLimit = 300;  // steps no renderer took part in before GPU effects move to the CPU
inline constexpr int32_t kDefaultGpuCapacity = 1 << 16;
inline constexpr int32_t kMaxGpuCapacity = 1 << 22;

// The low byte of an owner tag: which emitter of the instance, or this for a sub-emitter's child, which only counts.
inline constexpr int32_t kDerived = 0xFF;

struct Vec3 {
    float x = 0.F, y = 0.F, z = 0.F;
};

struct Point {
    double x = 0, y = 0, z = 0;
};

// An effect in the form the inner loops read.
struct Compiled {
    // `targets`: the effect ids its sub-emitters spawn. Throws std::invalid_argument for a graph that cannot run.
    Compiled(const omfx::Effect& effect, int32_t id, uint32_t serial, std::vector<int32_t> targets);

    omfx::Effect source;
    int32_t id;
    uint32_t serial;  // another one after a replacement
    float life_span;
    float speed_span;
    Vec3 direction, u, v;  // the launch direction and what is square to it
    float cos_spread;
    float start_span, end_span;
    std::vector<float> color_t, color_rgba, size_t_keys, size_v;  // size: none = constant 1
    float inv_fade_in, inv_fade_out;
    float rot_min, rot_span, spin_min, spin_span;
    bool textured, animate, stretched;
    std::vector<int32_t> frames;  // a code per texture, or the procedural sprite's
    std::vector<int32_t> targets;
    std::array<bool, 4> has{};  // by omfx::Trigger
    int32_t max_live;
    float budget;
    int32_t live = 0;

    bool gpu = false;
    float chain_life = 0.F;  // the longest a particle and all it leads to can last
    int32_t gpu_capacity;

    Programs programs;
    std::vector<size_t> custom;  // the system's column of each attribute of the programs

    void resolve(const SpriteLayout* sprites);
    [[nodiscard]] float size_scale(float t) const;
    [[nodiscard]] float fade(float t) const;
};

// The keys around t: the last one at or before it, and how far it is to the next.
struct Segment {
    size_t key;
    float weight;
};
Segment segment(const std::vector<float>& keys, float t);

struct Emitter {
    int32_t id;
    int32_t effect;
    Point at;
    bool aimed = false;
    Vec3 direction;
    float rate_scale = 1.F;
    uint32_t tint = 0xFFFFFFFFU;
    bool active = true;
    float remaining = 0.F;  // seconds until it stops by itself, 0 = never
    bool remove_when_stopped = false;
    float accumulator = 0.F;
    float age = 0.F;
};

struct Spawn {
    Vec3 at;  // relative to the anchor
    Vec3 direction;
    int32_t count = 0;
    uint32_t tint = 0xFFFFFFFFU;
    float pre_age = 0.F;  // births are spread over so many seconds
    Vec3 inherited;
    int32_t owner = 0;
    float size_scale = 1.F;
    float speed_scale = 1.F;
};

class System {
public:
    System(int32_t capacity, uint64_t seed);

    // ---- effects ----
    int32_t compile(const omfx::Effect& effect, std::vector<int32_t> targets);
    // `effect` takes the place of `id`, everywhere and at once. A target of -1 is itself.
    void replace(int32_t id, const omfx::Effect& effect, std::vector<int32_t> targets);
    void set_sprites(std::shared_ptr<const SpriteLayout> sprites);
    [[nodiscard]] const SpriteLayout* sprites() const { return sprites_.get(); }
    [[nodiscard]] const Compiled& effect(int32_t id) const { return *effects_[static_cast<size_t>(id)]; }
    [[nodiscard]] int32_t effect_count() const { return static_cast<int32_t>(effects_.size()); }

    // ---- emitters ----
    int32_t create_emitter(int32_t effect, Point at);
    Emitter* emitter(int32_t id);  // null once removed
    void remove_emitter(int32_t id);
    int32_t burst(Emitter& emitter, int32_t count);
    [[nodiscard]] int32_t emitter_count() const { return static_cast<int32_t>(emitters_.size()); }

    // ---- particles ----
    int32_t burst(int32_t effect, Point at, const Vec3* direction, int32_t count, uint32_t tint);
    int32_t spawn(int32_t effect, Spawn s);
    void flush_events();
    void update(float dt);
    void clear_particles();
    void clear();
    [[nodiscard]] float emitter_rate(const Compiled& effect, float age, float dt);

    // ---- surroundings ----
    void set_anchor(Point anchor);
    [[nodiscard]] Point anchor() const { return anchor_; }
    [[nodiscard]] Vec3 relative(Point p) const;
    void set_viewer(const Point* viewer);
    void set_wind(Vec3 wind) { wind_ = wind; }
    void set_collider(mfx_collider collider, void* user);
    void set_seed(uint64_t seed);

    // ---- owners: the FX world ----
    void set_world(World* world);
    [[nodiscard]] World* world() const { return world_; }
    void retag_owners(int32_t slot_tag, std::span<const int32_t> map);
    void clear_owners();

    // ---- the GPU ----
    void start_gpu();
    void fall_back_to_cpu();
    [[nodiscard]] GpuQueue* gpu() { return gpu_.get(); }

    // ---- state ----
    std::array<std::vector<float>, kBuiltinColumns> columns;
    std::vector<uint32_t> tint;
    std::vector<int32_t> effect_id;
    std::vector<int32_t> frame_offset;  // the texture picked at birth
    std::vector<int32_t> owner;
    std::vector<std::vector<float>> custom;
    std::vector<std::string> custom_names;

    [[nodiscard]] int32_t live() const { return live_; }
    [[nodiscard]] int32_t capacity() const { return capacity_; }
    [[nodiscard]] int32_t slots() const { return slots_; }
    [[nodiscard]] int64_t memory_bytes() const;
    int64_t spawned = 0, dropped = 0, lod_skipped = 0, events_dropped = 0;

private:
    struct Event {
        Vec3 at, velocity;
        int32_t effect, count, owner;
        int32_t key;      // where the particle-by-particle order has it: 2 * index, + 1 after the particle has moved
        float expected;   // trail: rounded once the order is known; NaN = `count` counts
    };
    struct Run;  // one program over some particles

    [[nodiscard]] Compiled& at(int32_t id) { return *effects_[static_cast<size_t>(id)]; }
    std::unique_ptr<Compiled> make(const omfx::Effect& effect, int32_t id, std::vector<int32_t> targets);
    void promote(Compiled& c);
    void allocate(int32_t slots);
    void kill(int32_t i);
    int32_t spawn_gpu(const Compiled& e, const Spawn& s);
    void queue(const Compiled& e, omfx::Trigger trigger, int32_t i, int32_t key, float dt);
    void order_events();
    bool rounded(Event& e);
    void step(float dt);
    void run_emitters(float dt);
    int32_t emit(const Emitter& emitter, int32_t count, float pre_age);
    void run(const Program& program, const Compiled& e, const int32_t* indices, int32_t from, int32_t count, float dt);
    void execute(const Program& program, const std::vector<int32_t>& code, float* registers, int32_t stride, Run& run);
    void move(const Compiled& e, const Run& run, const float* vx, const float* vy, const float* vz);

    int32_t capacity_;
    int32_t slots_ = 0;
    int32_t live_ = 0;
    std::vector<std::unique_ptr<Compiled>> effects_;
    uint32_t serials_ = 0;
    std::vector<Emitter> emitters_;
    int32_t emitter_ids_ = 0;
    std::vector<Event> events_, events_scratch_;
    bool keyed_ = false;
    Point anchor_, viewer_;
    bool has_viewer_ = false;
    Vec3 wind_;
    mfx_collider collider_ = nullptr;
    void* collider_user_ = nullptr;
    std::shared_ptr<const SpriteLayout> sprites_;
    Random random_;
    Random program_random_;  // of graphs, so that they leave the built-in draws where they are
    std::vector<float> lanes_, uniforms_;
    std::vector<int32_t> order_, group_;
    float step_dt_ = 0.F;
    double time_ = 0;
    World* world_ = nullptr;
    std::unique_ptr<GpuQueue> gpu_;
};

}  // namespace mason::particles
