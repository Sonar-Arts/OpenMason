#include "uidoc/timeline_session.hpp"

#include "animated_property.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uidoc {

namespace {

std::vector<CopiedKey>& copied() {
    static std::vector<CopiedKey> keys;
    return keys;
}

// How a track's values combine; none when it cannot be animated.
std::optional<ui::AnimatedProperty> property_of(const TrackId& track, const Widget* widget) {
    const std::string_view target = track.property;
    if (target.starts_with("style:")) return ui::AnimatedProperty::of_style(target.substr(6));
    const WidgetProperty* p = target.starts_with("prop:") && widget != nullptr ? widget->property(target.substr(5)) : nullptr;
    return p == nullptr ? std::nullopt : std::optional(ui::AnimatedProperty::of_prop(p->name, p->type));
}

std::string count_label(std::string_view verb, std::size_t keys) { return std::string(verb) + " " + std::to_string(keys) + (keys == 1 ? " key" : " keys"); }

bool has_key(const ui::Clip& clip, const KeyId& k) {
    const ui::AnimTrack* t = track(clip, k.track);
    return t != nullptr && std::ranges::any_of(t->keys, [&](const ui::AnimKey& key) { return std::abs(key.time - k.time) <= kSameTime; });
}

}  // namespace

double snap_time(double t, double fps) { return rounded(fps <= 0 ? t : nearest(t * fps) / fps); }

bool can_animate(const TrackId& track, const Widget* widget) { return property_of(track, widget).has_value(); }

bool blends(const TrackId& track, const Widget* widget) {
    const auto p = property_of(track, widget);
    return p && p->interp != ui::Interp::kDiscrete;
}

std::optional<ui::Value> value_at(const ui::Clip& clip, const TrackId& id, double t, const TrackElement* el) {
    const auto p = property_of(id, el == nullptr ? nullptr : el->widget);
    if (!p) return std::nullopt;
    if (const ui::AnimTrack* own = track(clip, id); own != nullptr && !own->keys.empty()) return p->sample(own->keys, t);
    if (el == nullptr) return std::nullopt;
    const std::optional<ui::Value> shown = el->shown(id.property);
    return shown && !shown->is_null() ? *shown : p->neutral(nullptr);
}

bool TimelineSession::selected(const KeyId& k) const { return std::ranges::find(selection, k) != selection.end(); }

void TimelineSession::select(const KeyId& k) {
    if (!selected(k)) selection.push_back(k);
}

void TimelineSession::deselect(const KeyId& k) { std::erase(selection, k); }

void TimelineSession::retain(const ui::Clip* clip) {
    if (clip == nullptr) {
        selection.clear();
        selected_track.reset();
        return;
    }
    std::erase_if(selection, [&](const KeyId& k) { return !has_key(*clip, k); });
    if (selected_track && track(*clip, *selected_track) == nullptr) selected_track.reset();
    playhead_ = std::min(playhead_, clip->duration);
}

std::optional<Command> TimelineSession::delete_selected(const ui::Clip& clip) {
    if (selection.empty()) return std::nullopt;
    const KeyIds keys = std::exchange(selection, {});
    return edit_clip(count_label("Delete", keys.size()), clip.id, "", [keys](const ui::Clip& c) { return remove_keys(c, keys); });
}

int TimelineSession::copy(const ui::Clip& clip) const {
    if (selection.empty()) return 0;
    copied() = copy_keys(clip, selection);
    return static_cast<int>(copied().size());
}

bool TimelineSession::can_paste() { return !copied().empty(); }

std::optional<Command> TimelineSession::paste(const ui::Clip& clip) {
    if ((!selected_track && selection.empty()) || !can_paste()) return std::nullopt;
    const TrackId into = selected_track ? *selected_track : selection.front().track;
    const std::vector<CopiedKey> keys = copied();
    selection.clear();
    for (const CopiedKey& k : keys) {
        const double t = rounded(playhead_ + k.offset);
        if (t <= clip.duration + kSameTime) select({one_property(keys) ? into : TrackId{into.target, k.property}, t});
    }
    return edit_clip(count_label("Paste", keys.size()), clip.id, "", [into, at = playhead_, keys](const ui::Clip& c) { return paste_keys(c, into, at, keys); });
}

std::optional<Command> TimelineSession::key_at_playhead(const ui::Clip& clip, const TrackId& id, const TrackElement* el) {
    const std::optional<ui::Value> value = value_at(clip, id, playhead_, el);
    if (!value) return std::nullopt;
    const double t = std::min(playhead_, clip.duration);
    selection = {{id, rounded(t)}};
    selected_track = id;
    return edit_clip("Add key", clip.id, "", [id, t, value = *value](const ui::Clip& c) { return set_key(c, id, t, value); });
}

std::optional<Command> TimelineSession::set_easing(const ui::Clip& clip, ui::Easing::Curve easing) const {
    if (selection.empty()) return std::nullopt;
    return edit_clip("Set easing", clip.id, "", [keys = selection, easing](ui::Clip c) {
        for (const KeyId& k : keys) c = uidoc::set_easing(std::move(c), k, easing);
        return c;
    });
}

}  // namespace mason::editor::uidoc
