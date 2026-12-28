// FX systems at play on a particle system: timelines, parameters, events, lights and sounds (mason/particles.h).
#pragma once

#include "particle_system.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::particles {

inline constexpr size_t kFxEventCapacity = 4096;

// An omfx::System with its names looked up.
struct CompiledFx {
    CompiledFx(const omfx::System& system, std::vector<int32_t> effects);  // the effect id of each emitter

    struct Track {
        int32_t effect;
        omfx::Emitter source;
        int32_t loops;
        std::optional<Vec3> direction;                // unit length
        std::vector<int32_t> on_death, on_collision;  // handlers
        std::vector<int32_t> start_cues;
    };
    struct Binding {
        int32_t parameter;
        omfx::Target target;
        int32_t emitter;  // -1 = all
        float scale, bias;
    };

    omfx::System source;
    std::vector<Track> tracks;
    std::vector<Binding> bindings;
    std::vector<int32_t> spawn_into;                       // by handler, -1 = nowhere
    std::vector<std::vector<int32_t>> custom;              // the handlers of each custom event, by its first handler
    std::vector<int32_t> play_cues, stop_cues;

    [[nodiscard]] int32_t track_of(const std::string& emitter) const;
    [[nodiscard]] int32_t parameter_of(const std::string& name) const;
};

struct Instance {
    struct Track {
        int32_t cycle = 0;
        double cycle_start = 0;
        bool active = false, done = false;
        float owed = 0.F;  // particles due, the fraction so far
        // The emitter's values under the parameters.
        float rate = 1.F, burst = 1.F, size = 1.F, speed = 1.F;
        uint32_t tint = 0xFFFFFFFFU;
        std::optional<Vec3> direction;
        Vec3 offset;
    };

    int32_t slot = 0;
    int32_t fx = -1;
    bool in_use = false;
    bool retained = false;  // the host still has the handle
    bool started = false, stopping = false, tracks_done = false, stopped = false;
    float fade_total = 0.F, fade_left = 0.F;
    Point at;
    double time = 0;
    int32_t live = 0;  // its particles and their children
    int32_t seed = 0;
    bool dirty = false;
    std::vector<std::array<float, 4>> parameters;
    std::vector<Track> tracks;
    float light_intensity = 0.F;
    Vec3 light_color;
    float volume = 1.F;

    [[nodiscard]] bool alive() const { return in_use && (!tracks_done || live > 0); }
    [[nodiscard]] float emission() const;  // 1, down to 0 over a stop's fade
    void end_tracks();
};

class World {
public:
    World(System& system, int32_t max_instances);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    int32_t compile(const omfx::System& fx, std::vector<int32_t> effects);
    int32_t play(int32_t fx, Point at);  // the slot, or -1: no more instances
    // Goes on as `fx`: clock, place and particles stay. True when nothing plays the old one any more; its id is free then.
    bool retarget(Instance& instance, int32_t fx);
    void raise(Instance& instance, int32_t handler);  // the custom event that handler listens to
    static void stop(Instance& instance, float fade);
    void stop_all(float fade);

    // A frame is these four in order; each leaves what the host should hear of in `outputs`.
    void phase(int32_t which, float dt);

    [[nodiscard]] Instance* instance(int32_t slot);
    [[nodiscard]] const CompiledFx* fx(int32_t id) const;
    [[nodiscard]] int32_t instance_count() const { return static_cast<int32_t>(active_.size()); }
    [[nodiscard]] int32_t pooled() const { return static_cast<int32_t>(instances_.size()); }
    void lights(std::vector<mfx_light>& out);

    // What the particle system tells: owner tags are (slot + 1) << 8 | emitter.
    void spawned(int32_t owner, int32_t count);
    void died(int32_t owner, Vec3 at, Vec3 velocity);
    void death_event(int32_t owner, Vec3 at, Vec3 velocity);
    void collided(int32_t owner, Vec3 at, Vec3 velocity);
    void retired(int32_t owner_slot, int32_t count);
    void cleared();

    std::vector<mfx_output> outputs;
    int64_t events_dropped = 0, plays_refused = 0, events_handled = 0;

private:
    struct Event {
        int32_t slot, handler;
        bool at_instance;
        Point at;
        Vec3 velocity;
    };

    [[nodiscard]] const CompiledFx& fx_of(const Instance& i) const { return *fx_[static_cast<size_t>(i.fx)]; }
    Instance& owner_of(int32_t owner) { return *instances_[(static_cast<uint32_t>(owner) >> 8U) - 1]; }
    void resolve(Instance& i);
    static void catch_up(Instance& i, const CompiledFx& fx, size_t track);
    void start_cycles(Instance& i);
    void advance(Instance& i, float dt);
    void finish(Instance& i);
    void handle_events();
    void retire_finished();
    void spawn(const Instance& i, size_t track, Point at, int32_t count, float pre_age, Vec3 inherited);
    void enqueue(const Instance& i, int32_t handler, bool at_instance, Point at, Vec3 velocity);
    void route(const Instance& i, const std::vector<int32_t>& handlers, Vec3 at, Vec3 velocity);
    void play_cues(const Instance& i, const std::vector<int32_t>& cues);
    void put(const Instance& i, int32_t kind, int32_t index, Point at, float volume);

    System& system_;
    size_t max_instances_;
    std::vector<std::unique_ptr<CompiledFx>> fx_;
    std::vector<std::unique_ptr<Instance>> instances_;  // by slot
    std::vector<int32_t> free_, active_;
    size_t most_tracks_ = 0, most_parameters_ = 0;      // slots are made for the largest system there is
    std::vector<Event> events_;
    Random random_{0xF0C0FFEEULL};
    uint32_t seeds_ = 0;
};

}  // namespace mason::particles
