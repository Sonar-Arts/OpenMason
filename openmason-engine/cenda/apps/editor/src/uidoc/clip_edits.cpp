#include "uidoc/clip_edits.hpp"

#include "fx/names.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace mason::editor::uidoc {

namespace {

using ui::AnimKey;
using ui::AnimTrack;
using ui::Clip;

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

double positive(double d) {
    if (!(d > 0) || d > ui::kMaxSeconds) refuse("a clip lasts more than 0 and at most " + std::to_string(static_cast<int>(ui::kMaxSeconds)) + " s");
    return rounded(d);
}

double inside(const Clip& c, double time) {
    if (!(time >= -kSameTime) || time > c.duration + kSameTime) refuse(seconds_text(time) + " s lies outside the clip (0 to " + seconds_text(c.duration) + " s)");
    return rounded(std::clamp(time, 0.0, c.duration));
}

template <typename Keys>
auto key_at(Keys& keys, double t) {
    return std::ranges::find_if(keys, [t](const AnimKey& k) { return std::abs(k.time - t) <= kSameTime; });
}

AnimTrack* track_of(Clip& c, const TrackId& id) { return const_cast<AnimTrack*>(track(c, id)); }

AnimKey& require_key(Clip& c, const KeyId& id) {
    if (AnimTrack* t = track_of(c, id.track)) {
        if (const auto k = key_at(t->keys, id.time); k != t->keys.end()) return *k;
    }
    refuse("no key of " + id.track.property + " at " + seconds_text(id.time) + " s");
}

void sort_keys(AnimTrack& t) { std::ranges::stable_sort(t.keys, {}, &AnimKey::time); }

AnimTrack& make_track(Clip& c, const TrackId& id) {
    const auto order = [](const AnimTrack& t) { return std::tie(t.target, t.property); };
    return *c.tracks.insert(std::ranges::upper_bound(c.tracks, std::tie(id.target, id.property), {}, order), AnimTrack{id.target, id.property, {}});
}

void put_event(Clip& c, ui::AnimEvent e) {
    c.events.push_back(std::move(e));
    std::ranges::stable_sort(c.events, {}, [](const ui::AnimEvent& x) { return std::tie(x.time, x.name); });
}

ui::AnimEvent take_event(Clip& c, int index) {
    if (index < 0 || index >= static_cast<int>(c.events.size())) {
        throw std::out_of_range("Index " + std::to_string(index) + " out of bounds for length " + std::to_string(c.events.size()));
    }
    const auto at = c.events.begin() + index;
    ui::AnimEvent e = std::move(*at);
    c.events.erase(at);
    return e;
}

}  // namespace

double nearest(double v) {
    const double down = std::floor(v);
    return v - down >= 0.5 ? down + 1 : down;
}

double rounded(double t) { return nearest(t * 1e6) / 1e6; }

std::string seconds_text(double seconds) {
    if (!std::isfinite(seconds)) return ui::java_text(seconds);
    const auto thousandths = static_cast<long long>(nearest(nearest(std::abs(seconds) * 1e6) / 1e3));  // halves up, unlike a format
    return std::format("{}{}.{:03}", seconds < 0 ? "-" : "", thousandths / 1000, thousandths % 1000);
}

// --- The clip ---------------------------------------------------------------------------------------------------

Clip create_clip(const std::string& id, double duration) {
    if (!ui::author::is_part_id(id)) refuse("'" + id + "' is not a valid clip id (lowercase, digits, _ - /)");
    Clip c;
    c.id = id;
    c.duration = positive(duration);
    return c;
}

Clip renamed(Clip c, const std::string& id) {
    c.id = create_clip(id, 1).id;
    return c;
}

Clip with_duration(Clip c, double duration) {
    const double d = positive(duration);
    double last = 0;
    for (const AnimTrack& t : c.tracks) for (const AnimKey& k : t.keys) last = std::max(last, k.time);
    for (const ui::AnimEvent& e : c.events) last = std::max(last, e.time);
    if (last > d + kSameTime) refuse("keys or events at " + seconds_text(last) + " s lie after " + seconds_text(d) + " s");
    c.duration = d;
    return c;
}

Clip with_loop(Clip c, ui::Loop loop) {
    c.loop = loop;
    return c;
}

// --- Tracks ----------------------------------------------------------------------------------------------------

const AnimTrack* track(const Clip& c, const TrackId& id) {
    const auto at = std::ranges::find(c.tracks, id, id_of);
    return at == c.tracks.end() ? nullptr : &*at;
}

Clip add_track(Clip c, const std::string& target, const std::string& property) {
    if (track(c, {target, property}) != nullptr) refuse("the clip already animates " + property + " on " + target);
    make_track(c, {target, property});
    return c;
}

Clip remove_track(Clip c, const TrackId& id) {
    if (std::erase_if(c.tracks, [&](const AnimTrack& t) { return id_of(t) == id; }) == 0) refuse("no track " + id.property + " on " + id.target);
    return c;
}

// --- Keys ------------------------------------------------------------------------------------------------------

Clip set_key(Clip c, const TrackId& id, double time, const ui::Value& value, std::optional<ui::Easing::Curve> easing) {
    const double t = inside(c, time);
    AnimTrack* to = track_of(c, id);
    if (to == nullptr) to = &make_track(c, id);
    AnimKey key;
    if (const auto old = key_at(to->keys, t); old != to->keys.end()) {
        key = std::move(*old);
        to->keys.erase(old);
    }
    key.time = t;
    key.value = ui::canonical(value);
    if (easing) key.easing = {*easing, {}};
    to->keys.push_back(std::move(key));
    sort_keys(*to);
    return c;
}

Clip set_easing(Clip c, const KeyId& key, ui::Easing::Curve easing) {
    require_key(c, key).easing = {easing, {}};
    return c;
}

Clip set_curve(Clip c, const KeyId& key, const std::optional<Bezier>& curve) {
    if (const std::string problem = ui::bezier_problem({ui::Easing::Curve::kLinear, curve}); !problem.empty()) refuse(problem);
    require_key(c, key).easing.bezier = curve;
    return c;
}

Clip set_value(Clip c, const KeyId& key, const ui::Value& value) {
    require_key(c, key).value = ui::canonical(value);
    return c;
}

Clip remove_keys(Clip c, const KeyIds& keys) {
    for (const KeyId& id : keys) {
        require_key(c, id);
        std::vector<AnimKey>& all = track_of(c, id.track)->keys;
        all.erase(key_at(all, id.time));
    }
    return c;
}

Moved move_keys(const Clip& c, const KeyIds& keys, double seconds) {
    Moved out{c, {}};
    if (keys.empty()) return out;
    double first = std::numeric_limits<double>::max(), last = -first;
    for (const KeyId& k : keys) {
        require_key(out.clip, k);
        first = std::min(first, k.time);
        last = std::max(last, k.time);
    }
    const double shift = std::min(std::max(seconds, -first), c.duration - last);
    for (AnimTrack& t : out.clip.tracks) {
        const TrackId id = id_of(t);
        const auto moves = [&](const AnimKey& k) { return std::ranges::find(keys, KeyId{id, k.time}) != keys.end(); };
        std::vector<AnimKey> next, stay;
        for (AnimKey& k : t.keys) (moves(k) ? next : stay).push_back(std::move(k));
        for (AnimKey& k : next) {
            k.time = rounded(k.time + shift);
            if (key_at(stay, k.time) != stay.end()) refuse("a key of " + id.property + " is already at " + seconds_text(k.time) + " s");
            out.keys.push_back({id, k.time});
        }
        std::ranges::move(next, std::back_inserter(stay));
        t.keys = std::move(stay);
        sort_keys(t);
    }
    return out;
}

// --- Copy and paste ---------------------------------------------------------------------------------------------

std::vector<CopiedKey> copy_keys(const Clip& c, const KeyIds& keys) {
    std::vector<CopiedKey> out;
    if (keys.empty()) return out;
    const double first = std::ranges::min_element(keys, {}, &KeyId::time)->time;
    Clip from = c;
    for (const KeyId& id : keys) {
        const AnimKey& k = require_key(from, id);
        out.push_back({id.track.property, id.time - first, k.value, k.easing});
    }
    std::ranges::stable_sort(out, {}, &CopiedKey::offset);
    return out;
}

bool one_property(const std::vector<CopiedKey>& keys) {
    return std::ranges::all_of(keys, [&](const CopiedKey& k) { return k.property == keys.front().property; });
}

Clip paste_keys(Clip c, const TrackId& into, double at, const std::vector<CopiedKey>& copied) {
    const bool one = one_property(copied);
    for (const CopiedKey& k : copied) {
        const double t = rounded(at + k.offset);
        if (t < 0 || t > c.duration + kSameTime) continue;
        const TrackId target = one ? into : TrackId{into.target, k.property};
        c = set_key(std::move(c), target, t, k.value, k.easing.curve);
        if (k.easing.bezier) c = set_curve(std::move(c), {target, t}, k.easing.bezier);
    }
    return c;
}

// --- Events ----------------------------------------------------------------------------------------------------

Clip add_event(Clip c, double time, const std::string& name) {
    const std::string said = fx::trimmed(name);
    if (said.empty()) refuse("an event needs a name");
    put_event(c, {inside(c, time), said});
    return c;
}

Clip remove_event(Clip c, int index) {
    take_event(c, index);
    return c;
}

Clip move_event(Clip c, int index, double time) {
    ui::AnimEvent e = take_event(c, index);
    e.time = inside(c, time);
    put_event(c, std::move(e));
    return c;
}

}  // namespace mason::editor::uidoc
