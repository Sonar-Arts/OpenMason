// What the timeline holds of one document while it is worked on: the playhead, the chosen keys and track; and its gestures as commands.
// What shows the clip on the running document is scrubber.hpp.
#pragma once

#include "uidoc/animation_commands.hpp"
#include "uidoc/widgets.hpp"

namespace mason::editor::uidoc {

// What has to be known of the element a track belongs to.
struct TrackElement {
    const Widget* widget = nullptr;
    // What the cascade gives a style property ("style:opacity"), or what a property ("prop:value") shows. None: nothing sets it.
    std::function<std::optional<ui::Value>(const std::string& target)> shown;
};
// The value a track shows at a time: from its keys, else what the element shows. `el` null: there is none. None: it cannot be told.
std::optional<ui::Value> value_at(const ui::Clip& clip, const TrackId& track, double t, const TrackElement* el);
bool can_animate(const TrackId& track, const Widget* widget);  // style tracks need no widget
bool blends(const TrackId& track, const Widget* widget);       // or switches at the end of a segment

class TimelineSession {
public:
    KeyIds selection;  // in the order they were chosen, each once
    std::optional<TrackId> selected_track;

    double playhead() const { return playhead_; }
    void set_playhead(double seconds) { playhead_ = std::max(0.0, seconds); }
    bool selected(const KeyId& k) const;
    void select(const KeyId& k);  // too
    void deselect(const KeyId& k);

    void retain(const ui::Clip* clip);  // forgets keys and the track the clip does not have; null: no clip

    // Commands to execute; none: there is nothing to do. The selection is changed at once.
    std::optional<Command> delete_selected(const ui::Clip& clip);
    int copy(const ui::Clip& clip) const;  // how many keys. All documents share what was copied
    static bool can_paste();
    std::optional<Command> paste(const ui::Clip& clip);  // at the playhead, into the chosen track or that of the first chosen key
    std::optional<Command> key_at_playhead(const ui::Clip& clip, const TrackId& track, const TrackElement* el);  // of what it shows there
    std::optional<Command> set_easing(const ui::Clip& clip, ui::Easing::Curve easing) const;

private:
    double playhead_ = 0;
};

double snap_time(double t, double fps);  // to a frame; fps 0: to microseconds

}  // namespace mason::editor::uidoc
