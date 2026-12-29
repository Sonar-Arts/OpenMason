// Everything that moves in one document instance: style transitions, clips, tweens and state machines
// (docs/ui-program/ui-animation.md). All of it writes the elements' animation layer.
#pragma once

#include "animated_property.hpp"
#include "instance.hpp"

#include <deque>
#include <span>

namespace mason::ui {

// The time sources. Animations read a clock absolutely, so the same reading always shows the same frame.
// "ui" runs with the frames, "game" only while the game does; the host sets others ("battle") and may rewind them.
class Clocks {
public:
    double now(std::string_view name) { return at(name); }
    double& at(std::string_view name);  // stays valid; throws std::invalid_argument for a clock nobody defined
    void advance(std::string_view name, double seconds);  // ignores steps that are not positive and finite
    void define(std::string_view name);  // at 0; does nothing to a clock that exists
    void set(std::string_view name, double seconds);  // defines it too; "ui" cannot be set

private:
    double* find(std::string_view name);

    std::deque<std::pair<std::string, double>> clocks_{{"ui", 0.0}, {"game", 0.0}};
};

enum class Fill { kHold, kRelease };             // at its end: keep the last values, or back to the cascade
enum class StopMode { kHold, kEnd, kRelease };  // keep what shows, jump to the final values, back to the cascade

enum class Signal { kEvent, kFinished, kStopped };  // kStopped: stopped or left without a channel before its end
// Called while sampling, starting or stopping; may be called before play() or tween() returned the token.
using Listener = std::function<void(int64_t token, Signal signal, const std::string& event)>;

struct PlayOptions {
    std::string clock = "ui";
    double speed = 1;  // 0 pauses
    std::optional<Loop> loop = {};  // none: the clip's
    double blend = 0;  // seconds of cross-fade from what each channel shows
    Fill fill = Fill::kHold;
    double at = 0;
    bool restart = true;  // false: a running playback of the same clip by the same owner goes on
    bool add = false;     // values are deltas on top of whatever shows
};

struct TweenOptions {
    double delay = 0;
    std::string clock = "ui";
    Fill fill = Fill::kHold;
    ValueMap from = {};  // where not from what shows
    bool add = false;
};

// The sampler. A channel is one property of one element; it shows, lowest first: the cascade, a style transition easing
// the cascade's own change, the value of the clip or tween that claimed it last (held after its end until released),
// and the sum of all additive animations.
class Animator {
public:
    // Groups animations: a script context, a state machine, the editor's timeline. 0: nobody.
    using Owner = uint64_t;

    Animator(Instance& ui, Clocks& clocks) : ui_(ui), clocks_(clocks) {}
    ~Animator();

    Owner new_owner() { return ++last_owner_; }

    // Both throw std::invalid_argument for what cannot be animated. `targets`: style properties, or "prop:<name>".
    int64_t tween(Owner owner, std::string_view key, const ValueMap& targets, double duration, const Easing& easing,
                  const TweenOptions& options = {}, Listener listener = {});
    // In this order: what the tween interrupts hears of it in the order the targets were written.
    int64_t tween(Owner owner, std::string_view key, std::span<const Field> targets, double duration, const Easing& easing,
                  const TweenOptions& options = {}, Listener listener = {});
    // `scope` is the key of the component instance the clip belongs to, empty for the screen. Tracks that do not fit
    // are reported and skipped.
    int64_t play(Owner owner, const std::shared_ptr<const Clip>& clip, std::string_view scope, const PlayOptions& options = {},
                 Listener listener = {});

    // False (or NaN) once the animation ended.
    bool stop(int64_t token, StopMode mode = StopMode::kHold);
    bool seek(int64_t token, double seconds);  // in its own time; events on the way do not fire
    bool set_speed(int64_t token, double speed);
    double elapsed(int64_t token) const;
    bool running(int64_t token) const { return find(token) != nullptr; }
    std::vector<int64_t> clip_tokens(Owner owner, std::string_view clip) const;  // oldest first

    // Back to the cascade, through the property's declared transition. Running animations lose the channel.
    void release(std::string_view key, std::string_view property);
    // The same for everything `owner` wrote, except what the animation `keep` shows, running or ended: one that
    // ends at once, as every one-shot does under reduced motion, keeps its pose too.
    void release_held(Owner owner, int64_t keep = 0);
    // Ends `owner`'s animations without telling anyone; their values stay.
    void clear(Owner owner);

    void sample();
    void base_changed(Element& element, const ComputedStyle& before, const ComputedStyle& after);  // Hooks::base_changed
    void forget(const std::string& key);  // Hooks::forgotten; an element still in the tree shows its cascade again

    bool animating() const { return !running_.empty() || transitions() > 0; }
    std::size_t active() const { return running_.size(); }
    std::size_t transitions() const;
    std::size_t channels() const;

private:
    struct Channel;
    struct Playback;
    using ChannelPtr = std::shared_ptr<Channel>;
    using PlaybackPtr = std::shared_ptr<Playback>;

    static std::optional<AnimatedProperty> property_of(std::string_view target, const Element& element);
    static std::optional<Value> cascaded(const Element& element, const AnimatedProperty& property);
    static void show(Element& element, const AnimatedProperty& property, const Value* value);
    std::optional<Value> underlying(const Element& element, const AnimatedProperty& property) const;

    PlaybackPtr find(int64_t token) const;
    int64_t start(const PlaybackPtr& playback, double at, double speed);
    void sample(PlaybackPtr playback, double elapsed);
    bool pose(Playback& playback, double elapsed);
    void end(Playback& playback, Signal signal, bool release_channels);

    ChannelPtr existing(std::string_view key, std::string_view property, bool style) const;
    ChannelPtr channel(const std::string& key, const AnimatedProperty& property);
    void take(Channel& channel, Playback& from);
    void drop_adds(Channel& channel, Owner holder, int64_t keep);
    void release(Channel& channel);
    void ease(Channel& channel, std::optional<Value> from, const Value* to, const Transition& timing);
    void apply(Channel& channel);

    Instance& ui_;
    Clocks& clocks_;
    std::map<std::string, std::vector<ChannelPtr>, std::less<>> channels_;
    std::vector<PlaybackPtr> running_;
    Owner last_owner_ = 0;
    int64_t next_token_ = int64_t{1} << 40;  // clear of the tokens a script runtime counts from 1
};

// Runs the state machines of every authoring scope: the screen's and each component instance's own.
class StateMachines {
public:
    StateMachines(Instance& ui, Animator& animator);
    ~StateMachines();

    // Lets interaction machines follow their element. Once per frame, before sampling.
    void poll();
    // Returns the token of the clip whose end means the state is reached, 0 when it already is. Throws
    // std::invalid_argument for an unknown machine or state.
    int64_t set(std::string_view scope, std::string_view machine, const std::string& state, Listener listener = {});
    const std::string* state(std::string_view scope, std::string_view machine);  // null: no such machine
    // The machines of these scopes start over in their initial state.
    void restart(const std::vector<std::string>& scopes);

private:
    struct Machine;

    void sync();
    std::unique_ptr<Machine>* find(std::string_view scope, std::string_view id);
    void start(std::unique_ptr<Machine>& slot, const AuthoringScope& scope, std::shared_ptr<const StateMachine> definition);
    void close(const Machine& machine);
    int64_t enter(Machine& machine, const std::string& state, Listener listener);
    int64_t play_state(Machine& machine, double blend, Listener listener);
    int64_t play(Machine& machine, const std::shared_ptr<const Clip>& clip, double blend, Listener listener);
    std::shared_ptr<const Clip> clip(const Machine& machine, const std::optional<std::string>& id);
    const std::string* wanted(const Machine& machine) const;

    Instance& ui_;
    Animator& animator_;
    std::vector<AuthoringScope> scopes_;  // as of the last sync
    std::vector<std::unique_ptr<Machine>> machines_;
};

// The animation of one instance, in one object.
struct Motion {
    explicit Motion(Instance& instance) : ui(instance), animator(ui, clocks), machines(ui, animator) {}

    Instance& ui;
    Clocks clocks;
    Animator animator;
    StateMachines machines;

    // One frame: the ui clock, the state machines, then every animation at its clock's new reading. The host has moved
    // the other clocks before.
    void advance(double seconds);
    // A list row shows another item: its subtree drops every animation state, as if freshly built. Returns the
    // component instances inside, whose scripts start over too.
    std::vector<std::string> recycled(Element& row);
};

}  // namespace mason::ui
