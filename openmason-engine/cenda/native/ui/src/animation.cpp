#include "animation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace mason::ui {

namespace {

constexpr double kReducedFade = 0.15;  // the longest fade reduced motion leaves
constexpr int kMaxFirings = 64;        // per event and sample: a clock may jump over thousands of loops

const Value* pointer(const std::optional<Value>& v) { return v ? &*v : nullptr; }
std::optional<Value> copied(const Value* v) { return v == nullptr ? std::nullopt : std::optional(*v); }

std::string key_in(std::string_view scope, const std::string& node) {
    return scope.empty() ? node : node.empty() ? std::string(scope) : std::string(scope) + "/" + node;
}

// A style property may be named without its "style:".
std::string target_of(std::string_view name) {
    return std::string(name.starts_with("style:") || name.starts_with("prop:") ? "" : "style:").append(name);
}

// `v`, or what it refers to at `e`.
Value resolved(const Element& e, const Value& v) {
    const std::string_view ref = variable_reference(v);
    if (ref.empty()) return v;
    const auto it = e.computed.customs.find(ref);
    if (it == e.computed.customs.end()) throw std::invalid_argument(*v.string() + " is not defined at " + e.key);
    return it->second;
}

// --- Values -------------------------------------------------------------------------------------------------

enum class Interp { kNumber, kInteger, kLength, kOpacity, kColor, kVisibility, kDiscrete };
constexpr std::string_view kInterpNames[] = {"number", "integer", "length", "opacity", "color", "visibility", "discrete"};

bool adds_up(Interp i) { return i != Interp::kVisibility && i != Interp::kDiscrete; }

// To the nearest integer, halves up; within what a long holds.
double round_half_up(double v) {
    const double down = std::floor(v);
    return std::clamp(v - down >= 0.5 ? down + 1 : down, -9.2e18, 9.2e18);
}

// A length in `unit`, to four decimals.
Value in_unit(double v, std::string_view unit) {
    const double r = round_half_up(v * 1e4) / 1e4;
    return (r == std::rint(r) ? std::to_string(static_cast<long long>(r)) : java_text(r)).append(unit);
}

std::string_view unit_of(Length::Kind kind) { return kind == Length::Kind::kPercent ? "%" : "dpx"; }
bool has_unit(Length::Kind kind) { return kind == Length::Kind::kPercent || kind == Length::Kind::kDevice; }

bool is_color(const Value* v) { return v != nullptr && v->string() != nullptr && v->string()->starts_with('#'); }

Value color_text(uint32_t argb) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = "#";
    for (const int shift : {16, 8, 0, 24}) {
        out += kHex[argb >> (shift + 4) & 15];
        out += kHex[argb >> shift & 15];
    }
    return out;
}

// fn(a, b) of every ARGB byte.
template <typename Fn>
Value mix_colors(const Value& a, const Value& b, Fn&& fn) {
    const uint32_t x = parse_color(&a, 0), y = parse_color(&b, 0);
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        out |= static_cast<uint32_t>(fn(static_cast<int>(x >> shift & 255), static_cast<int>(y >> shift & 255))) << shift;
    }
    return color_text(out);
}

// As the runtime's findings print a value.
std::string printed(const Value& v) {
    if (const std::string* s = v.string()) return "Str[value=" + *s + "]";
    if (const double* n = v.number()) return "Num[value=" + java_text(*n) + "]";
    if (const bool* b = v.boolean()) return *b ? "Bool[value=true]" : "Bool[value=false]";
    if (v.is_null()) return "Null[]";
    std::string out;
    const auto item = [&out](const std::string& s) { out += (out.empty() ? "" : ", ") + s; };
    if (const Array* a = v.array()) {
        for (const Value& x : *a) item(printed(x));
        return "Arr[items=[" + out + "]]";
    }
    for (const Field& f : *v.object()) item(f.first + "=" + printed(f.second));
    return "Obj[fields={" + out + "}]";
}

// What a style property interpolates as; none when unknown or custom.
std::optional<Interp> style_interp(std::string_view name) {
    const auto kind = property_kind(name);
    if (!kind) return std::nullopt;
    if (name == "visibility") return Interp::kVisibility;
    if (name == "-sb-layer") return Interp::kDiscrete;
    switch (*kind) {
        case PropertyKind::kLength:
        case PropertyKind::kLengthNoAuto: return Interp::kLength;
        case PropertyKind::kNumber: return Interp::kNumber;
        case PropertyKind::kUnit: return Interp::kOpacity;
        case PropertyKind::kColor: return Interp::kColor;
        default: return Interp::kDiscrete;
    }
}

// What reduced motion takes away.
constexpr std::string_view kMotion[] = {"translate-x", "translate-y", "scale", "rotate", "left", "top", "right", "bottom", "width", "height",
    "margin-left", "margin-top", "margin-right", "margin-bottom", "flex-basis", "flex-grow"};

}  // namespace

// What a channel animates and how its values combine. A missing value is a property nothing sets.
struct Animator::Property {
    std::string name;
    bool style;
    Interp interp;

    bool motion() const { return style && std::ranges::find(kMotion, name) != std::end(kMotion); }

    // Whether the cascade's own change is eased: "all" leaves out what would relayout every frame.
    bool eased_by(const Transition* t) const {
        return t != nullptr && interp != Interp::kDiscrete && !(t->property == "all" && (property_effects(name) & kLayout) != 0);
    }

    // What an unset end animates from or to.
    Value neutral(const Value* other) const {
        switch (interp) {
            case Interp::kOpacity: return 1;
            case Interp::kNumber:
            case Interp::kInteger: return name == "scale" ? 1 : 0;
            case Interp::kLength: return other != nullptr && other->string() != nullptr && other->string()->ends_with('%') ? Value("0%") : Value(0);
            case Interp::kColor: return color_text(is_color(other) ? parse_color(other, 0) & 0x00FFFFFFu : 0);
            case Interp::kVisibility: return "visible";
            case Interp::kDiscrete: break;
        }
        return other == nullptr ? Value() : *other;
    }

    Value mix(const std::optional<Value>& start, const std::optional<Value>& end, float f) const {
        const Value from = start ? *start : neutral(pointer(end));
        const Value to = end ? *end : neutral(&from);
        if (f >= 1.0f) return to;
        if (f <= 0.0f || interp == Interp::kDiscrete) return from;
        if (interp == Interp::kVisibility) {  // visible all the way when either end is
            const std::string *x = from.string(), *y = to.string();
            return x == nullptr || y == nullptr || *x == "visible" || *y == "visible" ? Value("visible") : from;
        }
        return combined(from, to, [f](double x, double y) { return x + (y - x) * static_cast<double>(f); }, [f](int x, int y) {
            return static_cast<int>(round_half_up(static_cast<double>(static_cast<float>(x) + static_cast<float>(y - x) * f)));
        });
    }

    // fn of two numbers or lengths of one unit, byte_fn of every byte of two colours; else `a`: auto and mixed units
    // would need the layout.
    template <typename Fn, typename ByteFn>
    Value combined(const Value& a, const Value& b, Fn&& fn, ByteFn&& byte_fn) const {
        if (interp == Interp::kColor) return is_color(&a) && is_color(&b) ? mix_colors(a, b, byte_fn) : a;
        if (a.number() != nullptr && b.number() != nullptr) {
            const double v = fn(*a.number(), *b.number());
            return interp == Interp::kInteger ? std::floor(v) : v;
        }
        if (interp != Interp::kLength) return a;
        const Length x = parse_length(&a), y = parse_length(&b);
        if (x.kind != y.kind || !has_unit(x.kind)) return a;
        return in_unit(fn(static_cast<double>(x.value), static_cast<double>(y.value)), unit_of(x.kind));
    }

    // A key track at clip time `t`: held before the first key and after the last, each segment eased by its first key.
    Value sample(const std::vector<AnimKey>& keys, double t) const {
        if (t <= keys.front().time) return keys.front().value;
        const auto next = std::ranges::upper_bound(keys, t, {}, &AnimKey::time);
        if (next == keys.end()) return keys.back().value;
        const AnimKey& a = *(next - 1);
        return mix(a.value, next->value, a.easing.apply(static_cast<float>((t - a.time) / (next->time - a.time))));
    }

    // The delta that adds nothing, in the unit of `other`.
    Value zero(const Value& other) const {
        if (interp == Interp::kColor) return "#00000000";
        const Length::Kind unit = interp == Interp::kLength ? parse_length(&other).kind : Length::Kind::kUnset;
        return has_unit(unit) ? Value("0" + std::string(unit_of(unit))) : Value(0);
    }

    bool is_zero(const Value& delta) const {
        if (interp == Interp::kColor) return is_color(&delta) && parse_color(&delta, 1) == 0;
        if (interp != Interp::kLength) return delta.number() != nullptr && *delta.number() == 0;
        const Length l = parse_length(&delta);
        return l.is_length() && l.value == 0.0f;
    }

    Value add(const std::optional<Value>& under, const Value& delta) const {
        const Value base = under ? *under : interp == Interp::kColor ? Value("#00000000") : neutral(&delta);
        return combined(base, delta, [this](double x, double y) { return interp == Interp::kOpacity ? std::clamp(x + y, 0.0, 1.0) : x + y; },
                        [](int x, int y) { return std::min(255, x + y); });
    }

    // Why `v` cannot be a value, or a delta, of this property; empty when it can.
    std::string problem(const Value& v, const Widget& widget, bool delta) const {
        if (!delta) return style ? style_problem(name, v) : widget.problem(name, v);
        if (!adds_up(interp)) return "cannot add (composite add takes numbers, lengths, opacity and colours)";
        const bool fits = interp == Interp::kColor  ? is_color(&v) && style_problem("color", v).empty()
                        : v.number() != nullptr     ? true
                        : interp == Interp::kLength && has_unit(parse_length(&v).kind);
        return fits ? "" : "a " + std::string(kInterpNames[static_cast<std::size_t>(interp)]) + " delta cannot be " + printed(v);
    }
};

struct Animator::Channel {
    // The delta of one additive animation.
    struct Add {
        Playback* owner;  // null once it ended and the delta is only held
        Owner holder;
        int64_t token;  // the owner's, also after its end
        std::string source;  // clip id, empty for a tween: its next run replaces a held delta
        std::optional<Value> value;
    };
    // The cascade's change on its way; `to` is what the cascade holds already.
    struct Easer {
        Value from;
        std::optional<Value> to;
        double start, delay, duration;
        Easing easing;
        Value shown;
    };

    std::string key;
    Property property;
    Playback* owner = nullptr;  // writes `value`; null once it ended and the value is only held
    Owner holder = 0;
    int64_t token = 0;  // of the animation `value` is from, also after its end
    std::optional<Value> value = {};
    std::optional<Easer> easer = {};
    std::vector<Add> adds = {};

    // What shows without the additive layers; none: the cascade.
    std::optional<Value> display() const { return value ? value : easer ? std::optional(easer->shown) : std::nullopt; }
    bool empty() const { return owner == nullptr && !value && !easer && adds.empty(); }
    bool only_held_adds() const { return !adds.empty() && std::ranges::none_of(adds, &Add::owner); }
    Add* add_of(const Playback& p) {
        const auto it = std::ranges::find(adds, &p, &Add::owner);
        return it == adds.end() ? nullptr : &*it;
    }
};

// A running clip or tween.
struct Animator::Playback {
    struct Slot {
        ChannelPtr channel;
        std::vector<AnimKey> keys = {};  // a clip's
        std::optional<Value> from = {};  // a tween's
        Value to = {};
        double delay = 0, duration = 0;
        std::optional<Value> blend_from = {};
    };

    int64_t token;
    Owner owner;
    const double& clock;
    Fill fill;
    bool add;
    Listener listener;

    std::vector<Slot> slots = {};
    double base = 0, since = 0, speed = 1;
    bool ended = false;

    Easing easing = {};                       // a tween's
    std::shared_ptr<const Clip> clip = {};    // null: a tween
    Loop loop = Loop::kOnce;
    double blend = 0;
    bool jump = false;           // reduced motion: the end at once, or a loop's first frame
    double last_elapsed = -1;    // where events were last looked for; before the start, one at 0 has not fired

    double elapsed() const { return base + (clock - since) * speed; }
    void rebase(double at, double rate) {
        base = at;
        since = clock;
        speed = rate;
    }
    // Whether it still writes `c`; a newer animation may have taken it.
    bool has(Channel& c) const { return add ? c.add_of(*this) != nullptr : c.owner == this; }
    void notify(Signal signal, const std::string& event = {}) const {
        if (listener) listener(token, signal, event);
    }

    // Clip time at `elapsed`: clamped, wrapped or reflected.
    double local(double elapsed) const {
        const double d = clip->duration;
        if (jump) return loop == Loop::kOnce ? d : 0;
        if (d <= 0) return 0;
        const double e = std::max(0.0, elapsed);
        if (loop == Loop::kOnce) return std::min(e, d);
        if (loop == Loop::kLoop) return std::fmod(e, d);
        const double m = std::fmod(e, 2 * d);
        return m <= d ? m : 2 * d - m;
    }

    // Events count in unwrapped time; that of a loop held on its first frame stands still.
    double event_time(double elapsed) const { return jump && loop != Loop::kOnce ? 0 : std::max(0.0, elapsed); }

    // Fires, in time order, every event passed since the last sample: at t in a one-shot, t + k d in a loop, and also at
    // 2d - t + 2k d on the way back of a ping-pong. The end of a one-shot takes along what lies at or past it. A clock
    // that went backwards fires nothing.
    void fire_events(double elapsed, bool finished) {
        const double now = event_time(elapsed), last = std::exchange(last_elapsed, now), d = clip->duration;
        const bool first = last < 0;
        if (clip->events.empty() || (!first && now <= last && !finished)) return;
        const double until = finished ? std::numeric_limits<double>::infinity() : now;
        std::vector<std::pair<double, const std::string*>> due;
        for (const AnimEvent& e : clip->events) {
            if (loop == Loop::kOnce || d <= 0) {
                if ((first ? e.time >= 0 : e.time > last) && e.time <= until) due.emplace_back(e.time, &e.name);
                continue;
            }
            const double period = loop == Loop::kLoop ? d : 2 * d;
            const auto occurrences = [&](double phase) {
                double k = first || last < phase ? 0 : std::floor((last - phase) / period) + 1;
                if (!first && phase + k * period <= last) k++;  // float noise at an exact boundary
                for (int n = 0; phase + k * period <= until && n < kMaxFirings; n++, k++) due.emplace_back(phase + k * period, &e.name);
            };
            occurrences(e.time);
            if (loop == Loop::kPingPong && e.time > 0 && e.time < d) occurrences(2 * d - e.time);
        }
        std::ranges::stable_sort(due, {}, &std::pair<double, const std::string*>::first);
        for (const auto& [at, name] : due) notify(Signal::kEvent, *name);
    }
};

// --- Clocks -------------------------------------------------------------------------------------------------

double* Clocks::find(std::string_view name) {
    const auto it = std::ranges::find(clocks_, name, &std::pair<std::string, double>::first);
    return it == clocks_.end() ? nullptr : &it->second;
}

double& Clocks::at(std::string_view name) {
    if (double* clock = find(name)) return *clock;
    std::string names;
    for (const auto& c : clocks_) names += (names.empty() ? "" : ", ") + c.first;
    throw std::invalid_argument("no clock '" + std::string(name) + "' (clocks: [" + names + "])");
}

void Clocks::advance(std::string_view name, double seconds) {
    if (seconds > 0 && std::isfinite(seconds)) at(name) += seconds;
}

void Clocks::define(std::string_view name) {
    if (name.find_first_not_of(" \t\r\n") == std::string_view::npos) throw std::invalid_argument("clock name must not be blank");
    if (find(name) == nullptr) clocks_.emplace_back(name, 0.0);
}

void Clocks::set(std::string_view name, double seconds) {
    if (name == "ui") throw std::invalid_argument("the ui clock follows frames; advance it instead");
    if (!std::isfinite(seconds)) throw std::invalid_argument("clock time must be finite");
    define(name);
    at(name) = seconds;
}

// --- Starting -----------------------------------------------------------------------------------------------

Animator::~Animator() = default;

// `target`: "style:<name>" or "prop:<name>". None when it cannot be animated on `e`.
std::optional<Animator::Property> Animator::property_of(std::string_view target, const Element& e) {
    if (target.starts_with("style:")) {
        std::string name(target.substr(6));
        const auto interp = style_interp(name);
        return interp ? std::optional(Property{std::move(name), true, *interp}) : std::nullopt;
    }
    if (!target.starts_with("prop:")) return std::nullopt;
    const auto p = e.widget.properties.find(target.substr(5));
    if (p == e.widget.properties.end()) return std::nullopt;
    const ValueType type = p->second.type;
    return Property{p->first, false, type == ValueType::kNumber ? Interp::kNumber : type == ValueType::kInt ? Interp::kInteger
                                         : type == ValueType::kColor ? Interp::kColor : Interp::kDiscrete};
}

std::optional<Value> Animator::cascaded(const Element& e, const Property& p) {
    if (p.style) return copied(e.base.get(p.name));
    const Value& v = e.base_prop(p.name);
    return v.is_null() ? std::nullopt : std::optional(v);
}

// What shows beneath the additive layers: what a replacing animation starts from, so that a shake running at that moment
// is not baked into it.
std::optional<Value> Animator::underlying(const Element& e, const Property& p) const {
    if (const ChannelPtr c = existing(e.key, p.name, p.style); c != nullptr && !c->adds.empty()) {
        const std::optional<Value> shown = c->display();
        return shown ? shown : cascaded(e, p);
    }
    if (p.style) return copied(e.computed.get(p.name));
    const Value& v = e.prop(p.name);
    return v.is_null() ? std::nullopt : std::optional(v);
}

int64_t Animator::tween(Owner owner, std::string_view key, const ValueMap& targets, double duration, const Easing& easing,
                        const TweenOptions& o, Listener listener) {
    return tween(owner, key, std::span<const Field>(Object(targets.begin(), targets.end())), duration, easing, o, std::move(listener));
}

int64_t Animator::tween(Owner owner, std::string_view key, std::span<const Field> targets, double duration, const Easing& easing,
                        const TweenOptions& o, Listener listener) {
    const Element* e = ui_.find(key);
    if (e == nullptr) throw std::invalid_argument("no element " + std::string(key));
    const double& clock = clocks_.at(o.clock);
    ui_.resolve_styles();  // start from what shows now, writes of this frame included
    const auto p = std::make_shared<Playback>(Playback{next_token_++, owner, clock, o.fill, o.add, std::move(listener)});
    p->easing = easing;
    const bool reduced = ui_.reduced_motion();
    for (const auto& [name, target] : targets) {
        const auto property = property_of(target_of(name), *e);
        if (!property) throw std::invalid_argument(name + " cannot be animated on " + e->node->type + " (style properties, or prop:<name> of the widget)");
        const Value to = resolved(*e, target);
        if (const std::string problem = property->problem(to, e->widget, o.add); !problem.empty()) throw std::invalid_argument(name + ": " + problem);
        const auto given = o.from.find(name);
        const std::optional<Value> from = given != o.from.end() ? resolved(*e, given->second) : o.add ? property->zero(to) : underlying(*e, *property);
        const double shortened = !reduced ? duration : property->motion() ? 0 : std::min(duration, kReducedFade);
        p->slots.push_back({channel(e->key, *property), {}, from, to, reduced ? 0 : std::max(0.0, o.delay), std::max(0.0, shortened)});
    }
    return start(p, 0, 1);
}

int64_t Animator::play(Owner owner, const std::shared_ptr<const Clip>& clip, std::string_view scope, const PlayOptions& o, Listener listener) {
    if (!(o.speed >= 0) || !std::isfinite(o.speed)) throw std::invalid_argument("speed must be a finite number >= 0");
    const double& clock = clocks_.at(o.clock);
    if (!o.restart) {
        if (const auto same = clip_tokens(owner, clip->id); !same.empty()) return same.front();
    }
    ui_.resolve_styles();
    const auto p = std::make_shared<Playback>(Playback{next_token_++, owner, clock, o.fill, o.add, std::move(listener)});
    p->clip = clip;
    p->loop = o.loop.value_or(clip->loop);
    p->blend = std::max(0.0, o.blend);
    p->jump = ui_.reduced_motion();
    for (const AnimTrack& track : clip->tracks) {
        const std::string key = key_in(scope, track.target);
        const Element* e = ui_.find(key);
        const auto property = e == nullptr ? std::nullopt : property_of(track.property, *e);
        std::vector<AnimKey> keys = track.keys;
        std::string problem;
        if (e == nullptr) {
            problem = "no element '" + key + "' for track " + track.target + " " + track.property;
        } else if (!property) {
            problem = track.property + " cannot be animated on " + e->node->type;
        } else {
            try {
                for (AnimKey& k : keys) k.value = resolved(*e, k.value);
                for (auto k = keys.begin(); problem.empty() && k != keys.end(); ++k) {
                    problem = property->problem(k->value, e->widget, o.add);
                    if (!problem.empty()) problem = track.property + " key at " + java_text(k->time) + " s: " + problem;
                }
            } catch (const std::invalid_argument& undefined) {
                problem = track.property + ": " + undefined.what();
            }
        }
        if (!problem.empty()) ui_.report({Diagnostic::Severity::kWarning, "ANIMATION_TRACK", key, "clip " + clip->id + ": " + problem});
        else if (!keys.empty()) p->slots.push_back({channel(key, *property), std::move(keys)});
    }
    return start(p, std::max(0.0, o.at), o.speed);
}

int64_t Animator::start(const PlaybackPtr& p, double at, double speed) {
    p->rebase(at, speed);
    for (Playback::Slot& s : p->slots) {
        Channel& c = *s.channel;
        if (p->has(c)) continue;  // the same target twice
        if (p->add) {
            const std::string source = p->clip ? p->clip->id : std::string();
            // Its last run's held delta goes: a shake replayed on every hit never piles up.
            std::erase_if(c.adds, [&](const Channel::Add& a) { return a.owner == nullptr && a.holder == p->owner && a.source == source; });
            c.adds.push_back({p.get(), p->owner, p->token, source, {}});
            continue;
        }
        if (p->blend > 0) s.blend_from = c.display() ? c.display() : underlying(*ui_.find(c.key), c.property);
        if (c.owner != nullptr) take(c, *c.owner);
        c.owner = p.get();
        c.holder = p->owner;
        c.token = p->token;
    }
    running_.push_back(p);
    sample(p, p->elapsed());  // the first frame now: the unanimated state never flashes
    return p->token;
}

// --- Control -----------------------------------------------------------------------------------------------

Animator::PlaybackPtr Animator::find(int64_t token) const {
    const auto it = std::ranges::find(running_, token, &Playback::token);
    return it == running_.end() ? nullptr : *it;
}

bool Animator::stop(int64_t token, StopMode mode) {
    const PlaybackPtr p = find(token);
    if (p == nullptr) return false;
    // A loop has no end: it keeps the frame it shows.
    if (mode == StopMode::kEnd && p->loop == Loop::kOnce) pose(*p, std::numeric_limits<double>::infinity());
    end(*p, Signal::kStopped, mode == StopMode::kRelease);
    return true;
}

bool Animator::seek(int64_t token, double seconds) {
    const PlaybackPtr p = find(token);
    if (p == nullptr || !std::isfinite(seconds)) return false;
    const double t = std::max(0.0, seconds);
    p->rebase(t, p->speed);
    if (p->clip) p->last_elapsed = p->event_time(t);
    sample(p, t);
    return true;
}

bool Animator::set_speed(int64_t token, double speed) {
    const PlaybackPtr p = find(token);
    if (p == nullptr || !(speed >= 0) || !std::isfinite(speed)) return false;
    p->rebase(p->elapsed(), speed);
    return true;
}

double Animator::elapsed(int64_t token) const {
    const PlaybackPtr p = find(token);
    return p == nullptr ? std::numeric_limits<double>::quiet_NaN() : p->elapsed();
}

std::vector<int64_t> Animator::clip_tokens(Owner owner, std::string_view clip) const {
    std::vector<int64_t> out;
    for (const PlaybackPtr& p : running_) if (p->clip && p->clip->id == clip && p->owner == owner) out.push_back(p->token);
    return out;
}

void Animator::release(std::string_view key, std::string_view property) {
    const std::string target = target_of(property);
    const ChannelPtr c = existing(key, std::string_view(target).substr(target.find(':') + 1), target.starts_with("style:"));
    if (c == nullptr) return;
    if (c->owner != nullptr) take(*c, *c->owner);
    drop_adds(*c, 0, 0);
    release(*c);
}

void Animator::release_held(Owner owner, int64_t keep) {
    if (owner == 0) return;
    std::vector<ChannelPtr> held, added;
    for (const auto& [key, channels] : channels_) {
        for (const ChannelPtr& c : channels) {
            if (c->holder == owner && c->token != keep) held.push_back(c);
            if (std::ranges::any_of(c->adds, [&](const Channel::Add& a) { return a.holder == owner && a.token != keep; })) added.push_back(c);
        }
    }
    for (const ChannelPtr& c : added) {
        drop_adds(*c, owner, keep);
        apply(*c);
    }
    for (const ChannelPtr& c : held) {
        if (c->owner != nullptr) take(*c, *c->owner);
        release(*c);
    }
}

void Animator::clear(Owner owner) {
    std::erase_if(running_, [owner](const PlaybackPtr& p) {
        if (p->owner != owner) return false;
        p->ended = true;
        for (const Playback::Slot& s : p->slots) {
            if (Channel::Add* a = s.channel->add_of(*p)) a->owner = nullptr;
            if (s.channel->owner == p.get()) s.channel->owner = nullptr;
        }
        return true;
    });
}

void Animator::forget(const std::string& key) {
    const auto gone = channels_.extract(key);
    if (gone.empty()) return;
    Element* e = ui_.find(key);
    for (const ChannelPtr& c : gone.mapped()) {
        c->easer.reset();
        if (c->owner != nullptr) take(*c, *c->owner);
        while (!c->adds.empty()) {
            if (Playback* p = c->adds.front().owner) take(*c, *p);
            else c->adds.erase(c->adds.begin());
        }
        if (e != nullptr) show(*e, c->property, nullptr);
    }
}

// --- Sampling ----------------------------------------------------------------------------------------------

void Animator::sample() {
    const std::vector<PlaybackPtr> playbacks = running_;  // listeners may start and stop some
    for (const PlaybackPtr& p : playbacks) if (!p->ended) sample(p, p->elapsed());
    std::vector<ChannelPtr> moving;
    for (const auto& [key, channels] : channels_) {
        for (const ChannelPtr& c : channels) if (c->easer || c->only_held_adds()) moving.push_back(c);
    }
    for (const ChannelPtr& c : moving) {
        if (c->easer) {
            Channel::Easer& e = *c->easer;
            const double t = clocks_.now("ui") - e.start - e.delay;
            const double u = t < 0 ? 0 : e.duration <= 0 ? 1 : std::min(1.0, t / e.duration);
            if (u >= 1) c->easer.reset();
            else e.shown = c->property.mix(e.from, e.to, e.easing.apply(static_cast<float>(u)));
        }
        apply(*c);  // under held deltas the cascade moves, and nothing else writes them
    }
}

// By value: a listener may stop it.
void Animator::sample(PlaybackPtr p, double elapsed) {
    const bool finished = pose(*p, elapsed);
    if (p->clip) p->fire_events(elapsed, finished);
    if (finished) end(*p, Signal::kFinished, p->fill == Fill::kRelease);
}

// Writes the channels it has. True at its end.
bool Animator::pose(Playback& p, double elapsed) {
    bool finished = p.clip == nullptr || (p.loop == Loop::kOnce && (p.jump || elapsed >= p.clip->duration));
    for (const Playback::Slot& s : p.slots) {
        Channel& c = *s.channel;
        if (!p.has(c)) continue;
        Value v;
        if (p.clip) {
            v = c.property.sample(s.keys, p.local(elapsed));
        } else {
            const double t = elapsed - s.delay;
            const double u = t < 0 ? 0 : s.duration <= 0 ? 1 : std::min(1.0, t / s.duration);
            finished = finished && u >= 1;
            v = c.property.mix(s.from, s.to, p.easing.apply(static_cast<float>(u)));
        }
        if (p.blend > 0 && elapsed < p.blend && !p.jump) {
            const float f = Easing{Easing::Curve::kInOut}.apply(static_cast<float>(std::max(0.0, elapsed / p.blend)));
            v = c.property.mix(p.add ? std::optional(c.property.zero(v)) : s.blend_from, v, f);
        }
        (p.add ? c.add_of(p)->value : c.value) = std::move(v);
        apply(c);
    }
    return finished;
}

void Animator::end(Playback& playback, Signal signal, bool release_channels) {
    if (playback.ended) return;
    const auto it = std::ranges::find_if(running_, [&playback](const PlaybackPtr& r) { return r.get() == &playback; });
    const PlaybackPtr p = *it;
    running_.erase(it);
    p->ended = true;
    for (const Playback::Slot& s : p->slots) {
        Channel& c = *s.channel;
        if (Channel::Add* a = c.add_of(*p)) {
            a->owner = nullptr;
            if (release_channels || !a->value || c.property.is_zero(*a->value)) c.adds.erase(c.adds.begin() + (a - c.adds.data()));
            apply(c);
        } else if (c.owner == p.get()) {
            c.owner = nullptr;
            if (release_channels) release(c);
        }
    }
    p->notify(signal);
}

// --- Style transitions ---------------------------------------------------------------------------------------

void Animator::base_changed(Element& e, const ComputedStyle& before, const ComputedStyle& after) {
    const auto changed = [&](const std::string& name) {
        const ChannelPtr c = existing(e.key, name, true);
        const Transition* t = after.transition(name);
        if (c == nullptr && t == nullptr) return;
        const auto property = c != nullptr ? std::optional(c->property) : property_of("style:" + name, e);
        if (!property) return;
        const bool easing = c != nullptr && c->easer;
        const Value* to = after.get(name);
        if (!property->eased_by(t)) {
            if (easing) {
                c->easer.reset();
                apply(*c);
            }
        } else if (!easing || c->easer->to != copied(to)) {  // else on its way there already
            ease(*(c != nullptr ? c : channel(e.key, *property)), easing ? std::optional(c->easer->shown) : copied(before.get(name)), to, *t);
        }
        if (c != nullptr && !c->adds.empty()) apply(*c);  // deltas follow the new value at once
    };
    for (const auto& [name, value] : after.values) {
        const Value* old = before.get(name);
        if (old == nullptr || !(*old == value)) changed(name);
    }
    for (const auto& [name, value] : before.values) if (after.get(name) == nullptr) changed(name);
}

void Animator::ease(Channel& c, std::optional<Value> from, const Value* to, const Transition& t) {
    const bool reduced = ui_.reduced_motion();
    const double duration = !reduced ? t.duration : c.property.motion() ? 0 : std::min(t.duration, kReducedFade);
    const double delay = reduced ? 0 : t.delay;
    c.easer.reset();
    if (duration + delay > 0 && from != copied(to)) {
        if (!from) from = c.property.neutral(to);
        c.easer = Channel::Easer{*from, copied(to), clocks_.now("ui"), delay, duration, t.easing, *from};
    }
    apply(c);
}

// --- Channels ----------------------------------------------------------------------------------------------

Animator::ChannelPtr Animator::existing(std::string_view key, std::string_view name, bool style) const {
    const auto at = channels_.find(key);
    if (at == channels_.end()) return nullptr;
    const auto c = std::ranges::find_if(at->second, [&](const ChannelPtr& x) { return x->property.style == style && x->property.name == name; });
    return c == at->second.end() ? nullptr : *c;
}

Animator::ChannelPtr Animator::channel(const std::string& key, const Property& property) {
    if (ChannelPtr c = existing(key, property.name, property.style)) return c;
    return channels_[key].emplace_back(std::make_shared<Channel>(Channel{key, property}));
}

// `p` loses the channel; left with none, it is interrupted.
void Animator::take(Channel& c, Playback& p) {
    if (c.owner == &p) c.owner = nullptr;
    std::erase_if(c.adds, [&p](const Channel::Add& a) { return a.owner == &p; });
    if (std::ranges::none_of(p.slots, [&p](const Playback::Slot& s) { return p.has(*s.channel); })) end(p, Signal::kStopped, false);
}

// Removes the additive layers of `holder` (0: all) but those of the animation `keep`.
void Animator::drop_adds(Channel& c, Owner holder, int64_t keep) {
    for (std::size_t i = c.adds.size(); i-- > 0;) {
        const Channel::Add& a = c.adds[i];
        if ((holder != 0 && a.holder != holder) || (keep != 0 && a.token == keep)) continue;
        if (a.owner != nullptr) take(c, *a.owner);
        else c.adds.erase(c.adds.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// Hands the channel back to the cascade, through the property's declared transition.
void Animator::release(Channel& c) {
    const std::optional<Value> shown = c.display();
    c.value.reset();
    c.holder = 0;
    const Element* e = c.property.style && shown && !c.easer ? ui_.find(c.key) : nullptr;
    const Transition* t = e == nullptr ? nullptr : e->base.transition(c.property.name);
    if (c.property.eased_by(t)) ease(c, shown, e->base.get(c.property.name), *t);
    else apply(c);
}

// Shows what the channel holds; an empty one goes.
void Animator::apply(Channel& c) {
    if (Element* e = ui_.find(c.key)) {
        std::optional<Value> v = c.display();
        if (!v && !c.adds.empty()) v = cascaded(*e, c.property);
        for (const Channel::Add& a : c.adds) if (a.value) v = c.property.add(v, *a.value);
        show(*e, c.property, pointer(v));
    }
    if (!c.empty()) return;
    const auto at = channels_.find(c.key);
    if (at == channels_.end()) return;
    std::erase_if(at->second, [&c](const ChannelPtr& x) { return x.get() == &c; });
    if (at->second.empty()) channels_.erase(at);
}

void Animator::show(Element& e, const Property& p, const Value* v) {
    if (p.style) e.set_style(Layer::kAnimation, p.name, v);
    else e.set_prop(Layer::kAnimation, p.name, v);
}

std::size_t Animator::transitions() const {
    std::size_t n = 0;
    for (const auto& [key, channels] : channels_) n += static_cast<std::size_t>(std::ranges::count_if(channels, [](const ChannelPtr& c) { return c->easer.has_value(); }));
    return n;
}

std::size_t Animator::channels() const {
    std::size_t n = 0;
    for (const auto& [key, channels] : channels_) n += channels.size();
    return n;
}

// --- State machines -------------------------------------------------------------------------------------------

struct StateMachines::Machine {
    AuthoringScope scope;
    std::shared_ptr<const StateMachine> definition;
    Animator::Owner owner;
    std::string state = {};
    int entered = 0, plays = 0;  // counts: an old transition clip must not chain into a state left since
    bool live = true;
};

StateMachines::StateMachines(Instance& ui, Animator& animator) : ui_(ui), animator_(animator) {}
StateMachines::~StateMachines() = default;

std::unique_ptr<StateMachines::Machine>* StateMachines::find(std::string_view scope, std::string_view id) {
    const auto it = std::ranges::find_if(machines_, [&](const auto& m) { return m->scope.key == scope && m->definition->id == id; });
    return it == machines_.end() ? nullptr : &*it;
}

// Follows the instance's scopes. A machine whose definition did not change keeps its state; its clip restarts when an
// edit changed it. Replaced and removed ones hand back what they held.
void StateMachines::sync() {
    if (std::ranges::equal(ui_.scopes(), scopes_, [](const AuthoringScope& a, const AuthoringScope& b) { return a.document == b.document && a.key == b.key; })) return;
    scopes_ = ui_.scopes();
    for (const auto& m : machines_) m->live = false;
    for (const AuthoringScope& scope : scopes_) {
        for (const auto& [id, definition] : scope.document->animations->machines) {
            std::unique_ptr<Machine>* slot = find(scope.key, id);
            if (slot == nullptr || !((*slot)->definition->source == definition->source)) {
                if (slot != nullptr) close(**slot);
                start(slot == nullptr ? machines_.emplace_back() : *slot, scope, definition);
                continue;
            }
            Machine& m = **slot;
            m.live = true;
            const auto before = std::exchange(m.scope, scope).document;
            const auto source = [&](const Document& d) {
                const StateMachine::State* s = m.definition->state(m.state);
                const auto& clips = d.animations->clips;
                const auto c = s == nullptr || !s->clip ? clips.end() : clips.find(*s->clip);
                return c == clips.end() ? Value() : c->second->source;
            };
            if (before == scope.document || source(*before) == source(*scope.document)) continue;
            m.entered++;
            play_state(m, 0, {});
        }
    }
    std::erase_if(machines_, [this](const auto& m) {
        if (!m->live) close(*m);
        return !m->live;
    });
}

void StateMachines::start(std::unique_ptr<Machine>& slot, const AuthoringScope& scope, std::shared_ptr<const StateMachine> definition) {
    slot = std::make_unique<Machine>(Machine{scope, std::move(definition), animator_.new_owner()});
    const std::string* first = slot->definition->interaction ? wanted(*slot) : nullptr;
    enter(*slot, first != nullptr ? *first : slot->definition->initial, {});
}

void StateMachines::close(const Machine& m) {
    animator_.clear(m.owner);
    animator_.release_held(m.owner);
}

void StateMachines::restart(const std::vector<std::string>& scopes) {
    for (auto& m : machines_) {
        if (std::ranges::find(scopes, m->scope.key) == scopes.end()) continue;
        close(*m);
        start(m, AuthoringScope(m->scope), m->definition);
    }
}

void StateMachines::poll() {
    sync();
    for (const auto& m : machines_) {
        const std::string* state = m->definition->interaction ? wanted(*m) : nullptr;
        if (state != nullptr && *state != m->state) enter(*m, *state, {});
    }
}

int64_t StateMachines::set(std::string_view scope, std::string_view id, const std::string& state, Listener listener) {
    sync();
    const auto* slot = find(scope, id);
    if (slot == nullptr) {
        std::string ids;
        for (const auto& m : machines_) if (m->scope.key == scope) ids += (ids.empty() ? "" : ", ") + m->definition->id;
        throw std::invalid_argument("no state machine '" + std::string(id) + "'" + (scope.empty() ? "" : " in " + std::string(scope)) + " (machines: [" + ids + "])");
    }
    Machine& m = **slot;
    if (m.definition->state(state) == nullptr) throw std::invalid_argument("state machine " + std::string(id) + " has no state '" + state + "'");
    return state == m.state ? 0 : enter(m, state, std::move(listener));
}

const std::string* StateMachines::state(std::string_view scope, std::string_view id) {
    sync();
    const auto* slot = find(scope, id);
    return slot == nullptr ? nullptr : &(*slot)->state;
}

// Plays the transition's clip, then the state's.
int64_t StateMachines::enter(Machine& m, const std::string& state, Listener listener) {
    const std::string from = std::exchange(m.state, state);
    const int entered = ++m.entered;
    const StateMachine::Change* t = from.empty() ? nullptr : m.definition->transition(from, state);
    const double blend = t == nullptr ? 0 : t->blend;
    const auto c = t == nullptr ? nullptr : clip(m, ui_.reduced_motion() ? t->reduced : t->clip);
    if (c == nullptr) return play_state(m, blend, std::move(listener));
    return play(m, c, blend, [this, &m, entered, listener = std::move(listener)](int64_t token, Signal signal, const std::string& event) {
        if (signal == Signal::kEvent) return;
        if (signal == Signal::kFinished && m.entered == entered) play_state(m, 0, {});
        if (listener) listener(token, signal, event);
    });
}

// Without a clip the machine's channels go back to the cascade. A state is reached at the end of a one-shot clip, else
// at once (0).
int64_t StateMachines::play_state(Machine& m, double blend, Listener listener) {
    const StateMachine::State* s = m.definition->state(m.state);
    const auto c = s == nullptr ? nullptr : clip(m, s->clip);
    if (c == nullptr) {
        animator_.release_held(m.owner);
        return 0;
    }
    const bool once = c->loop == Loop::kOnce;
    const int64_t token = play(m, c, blend, once ? std::move(listener) : Listener());
    return once ? token : 0;
}

// Plays `c`; whatever else the machine held goes back to the cascade.
int64_t StateMachines::play(Machine& m, const std::shared_ptr<const Clip>& c, double blend, Listener listener) {
    const int mine = ++m.plays;
    PlayOptions options;
    options.blend = blend;
    const int64_t token = animator_.play(m.owner, c, m.scope.key, options, std::move(listener));
    if (m.plays == mine) animator_.release_held(m.owner, token);  // a clip that ended at once may have chained the next
    return token;
}

std::shared_ptr<const Clip> StateMachines::clip(const Machine& m, const std::optional<std::string>& id) {
    if (!id) return nullptr;
    const auto& clips = m.scope.document->animations->clips;
    if (const auto c = clips.find(*id); c != clips.end()) return c->second;
    ui_.report({Diagnostic::Severity::kWarning, "STATE_MACHINE", m.scope.key, "state machine " + m.definition->id + ": no clip '" + *id + "'"});
    return nullptr;
}

// The state its element asks for: the first declared of these. Null without the element.
const std::string* StateMachines::wanted(const Machine& m) const {
    const std::optional<std::string>& node = m.definition->element;
    const Element* e = !node ? nullptr : ui_.find(key_in(m.scope.key, *node));
    if (e == nullptr) return nullptr;
    static constexpr std::pair<std::string_view, std::string_view> kStates[] = {{"disabled", "disabled"}, {"pressed", "active"}, {"hover", "hover"}, {"focused", "focus"}, {"normal", ""}};
    for (const auto& [name, pseudo] : kStates) {
        const StateMachine::State* s = m.definition->state(name);
        if (s != nullptr && (pseudo.empty() || e->has_state(pseudo))) return &s->name;
    }
    return &m.definition->initial;
}

// --- One instance's animation ---------------------------------------------------------------------------------

void Motion::advance(double seconds) {
    clocks.advance("ui", seconds);
    machines.poll();
    animator.sample();
}

std::vector<std::string> Motion::recycled(Element& row) {
    std::vector<std::string> scopes;
    const auto drop = [&](auto&& self, Element& e) -> void {
        if (std::ranges::find(ui.scopes(), e.key, &AuthoringScope::key) != ui.scopes().end()) scopes.push_back(e.key);
        animator.forget(e.key);
        ui.settle(e);
        for (const ElementPtr& c : e.children) self(self, *c);
    };
    drop(drop, row);
    machines.restart(scopes);
    return scopes;
}

}  // namespace mason::ui
