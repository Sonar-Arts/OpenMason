// Plays an FX system as a game would, on the engine's own runtime, while it is edited: an edit does not begin it anew. Effects that
// changed are exchanged where they are, and the running system goes on as the new one, with its clock and its particles. One that ends
// begins again after a moment. Without a window; view/fx_view draws it.
#pragma once

#include "fx/timeline.hpp"
#include "model/handle.hpp"

#include "mason/particles.h"

#include <array>
#include <deque>
#include <map>
#include <memory>
#include <optional>

namespace mason::editor::fx {

// The box around the particles there are, in the world; none without any.
struct FxBox {
    std::array<double, 3> low, high;
};
std::optional<FxBox> bounds_of(mfx_system* particles);

class Player {
public:
    static constexpr float kHeight = 0.05f;  // above the floor

    // gpu: whether effects that ask for it can run on the graphics card.
    explicit Player(bool gpu = false);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    bool playing = true, loop = true;
    float speed = 1, wind = 0;
    bool floor() const { return collider_.floor; }
    void set_floor(bool there);  // and from the start

    // What it plays from now on. True when that is another system than before, which begins at its start.
    bool show(const std::shared_ptr<const omfx::Document>& d, const std::set<std::string>& muted, const std::set<std::string>& soloed);
    void restart();
    // Of the time that passed. Returns how far the system went.
    float step(float seconds);

    // Values for its parameters, instead of the defaults. They are not part of the document, and stay through edits.
    using Value4 = std::array<float, 4>;
    void set_parameter(const std::string& name, const Value4& value);
    const Value4* parameter(const std::string& name) const;
    void reset_parameters();  // and from the start
    bool raise(const std::string& event);  // false: nothing listens to it

    double time() const;
    // What it told the game, the last first: "1.20s event boom".
    const std::deque<std::string>& log() const { return log_; }
    using Box = FxBox;
    std::optional<Box> bounds() const { return bounds_of(particles_.get()); }
    mfx_system_info info() const;
    // Another one after each restart. Whoever draws it keeps it that long: a renderer knows it by its address.
    std::shared_ptr<mfx_system> particles() const { return particles_; }

private:
    struct Collider {
        bool floor = true;
    };
    void rebuild();
    void start();
    void ready_effects();
    int ready_effect(const omfx::Effect& e);
    int compile_system();
    void apply_parameters();
    void tell(int outputs);

    bool gpu_, gpu_decided_ = false;
    Collider collider_;
    std::shared_ptr<mfx_system> particles_;
    Handle<mfx_world, mfx_world_destroy> world_;  // goes first
    struct Compiled {
        int id;
        omfx::Effect effect;
    };
    std::map<std::string, Compiled> effects_;  // by name; what was renamed or removed plays out

    std::shared_ptr<const omfx::Document> shown_;
    omfx::System system_;  // of it, with the silent emitters silent
    int slot_ = -1;
    float replay_in_ = -1;
    std::map<std::string, Value4> parameters_;
    std::deque<std::string> log_;
};

// A whole document in a runtime of one's own, as a game has it: the ids its effects got, by name, and that of the system. Throws
// std::runtime_error for one that does not work.
struct ReadyFx {
    std::map<std::string, int> effects;
    int system = 0;
};
ReadyFx make_ready(mfx_system* particles, mfx_world* world, const omfx::Document& d);

// Colours as four numbers from 0 to 1, to 0xRRGGBBAA and back.
std::uint32_t pack_color(const std::array<float, 4>& c);
std::array<float, 4> unpack_color(std::uint32_t rgba);

}  // namespace mason::editor::fx
