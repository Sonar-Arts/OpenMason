// Edits of an animation clip. A track is known by its target and property and a key by its time, never by an index: a file keeps both
// sorted. What would make the clip invalid (two keys at one time, one after the end) throws std::invalid_argument with a message to show.
#pragma once

#include "animation_model.hpp"

#include <array>
#include <compare>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor::uidoc {

namespace ui = mason::ui;

inline constexpr double kSameTime = 1e-6;  // keys closer than this are one

struct TrackId {
    std::string target, property;
    friend auto operator<=>(const TrackId&, const TrackId&) = default;
};
struct KeyId {
    TrackId track;
    double time = 0;
    friend auto operator<=>(const KeyId&, const KeyId&) = default;
};
using KeyIds = std::vector<KeyId>;

struct CopiedKey {
    std::string property;
    double offset = 0;  // from the earliest one copied
    ui::Value value;
    ui::Easing easing = {};
};

inline TrackId id_of(const ui::AnimTrack& t) { return {t.target, t.property}; }

ui::Clip create_clip(const std::string& id, double duration);
ui::Clip renamed(ui::Clip c, const std::string& id);
ui::Clip with_duration(ui::Clip c, double duration);  // not before the last key or event
ui::Clip with_loop(ui::Clip c, ui::Loop loop);

ui::Clip add_track(ui::Clip c, const std::string& target, const std::string& property);
ui::Clip remove_track(ui::Clip c, const TrackId& id);
const ui::AnimTrack* track(const ui::Clip& c, const TrackId& id);  // null: it has none

// Replaces a key at that time, and makes the track when there is none. Without an easing: that of the key before, else linear.
ui::Clip set_key(ui::Clip c, const TrackId& id, double time, const ui::Value& value, std::optional<ui::Easing::Curve> easing = {});
ui::Clip set_easing(ui::Clip c, const KeyId& key, ui::Easing::Curve easing);  // takes a curve of its own away
using Bezier = std::array<double, 4>;
ui::Clip set_curve(ui::Clip c, const KeyId& key, const std::optional<Bezier>& curve);  // none: its named easing again
ui::Clip set_value(ui::Clip c, const KeyId& key, const ui::Value& value);
ui::Clip remove_keys(ui::Clip c, const KeyIds& keys);

struct Moved {
    ui::Clip clip;
    KeyIds keys;  // where they are now
};
Moved move_keys(const ui::Clip& c, const KeyIds& keys, double seconds);  // the group stays inside the clip

std::vector<CopiedKey> copy_keys(const ui::Clip& c, const KeyIds& keys);
// Keys of one property go to `into`; those of several to the tracks of their properties on its element. Left out: what lies past the end.
ui::Clip paste_keys(ui::Clip c, const TrackId& into, double at, const std::vector<CopiedKey>& copied);
bool one_property(const std::vector<CopiedKey>& keys);

ui::Clip add_event(ui::Clip c, double time, const std::string& name);
ui::Clip remove_event(ui::Clip c, int index);
ui::Clip move_event(ui::Clip c, int index, double time);

double nearest(double v);                  // whole number, halves up
double rounded(double seconds);            // to microseconds
std::string seconds_text(double seconds);  // "0.250"

}  // namespace mason::editor::uidoc
