// Clips and state machines. Scrubbing and playing only pose the designer's screen: nothing of it gets into the document, no script runs.
// The view of it (the open clip, zoom, scroll, snapping) is kept beside the document (uidoc/timeline_view.hpp). Java: TimelinePanel.
#pragma once

#include "app/uidoc/state_machines.hpp"
#include "uidoc/scrubber.hpp"
#include "uidoc/timeline_layout.hpp"
#include "uidoc/timeline_session.hpp"

namespace mason::editor::uiwork {

class TimelinePanel {
public:
    static constexpr const char* kTitle = "Timeline###uiTimeline";
    explicit TimelinePanel(Shared& shared) : s_(shared) {}
    void draw();
    void release_all();  // while the workspace is not shown nothing is posed

    // Of a document that was shown here; null: it was not. For tests.
    const TimelineSession* session(const UiDocument& d) const;

private:
    struct Open {
        std::weak_ptr<UiDocument> document;
        TimelineSession session;
        Scrubber scrubber;
    };
    // What is worked on in this frame. The clip is the one the frame began with, whatever is done to the document meanwhile.
    struct Frame {
        UiDocument& doc;
        Open& open;
        TimelineView& view;
        Screen* screen;  // null: it cannot be shown
        const ui::Clip& clip;
    };
    // Where the tracks are on the screen.
    struct Bars {
        ImVec2 at;
        float left, right;  // of the lanes; the names stand before them
        TimelineLayout layout;
    };

    void draw_content(const UiDocumentPtr& d, bool fresh);  // fresh: no field is typed into
    const ui::Clip* active_clip(const author::Archive& a, TimelineView& view) const;
    void clip_bar(UiDocument& d, Open& o, TimelineView& view, const ui::Clip* clip);
    void transport(Frame& f, bool design);
    void toggle_play(Frame& f);
    void key_inspector(Frame& f);
    void keys(Frame& f);

    // timeline_tracks.cpp
    void body(Frame& f);
    void draw_track(const Frame& f, const Bars& b, const ui::AnimTrack& t, float y) const;
    void input(Frame& f, const Bars& b);
    void press(Frame& f, const Bars& b, ImVec2 mouse, int row, double snap);
    void dragging(Frame& f, const Bars& b, float x, double snap);
    void context_menu(Frame& f);
    void add_event_popup(Frame& f);
    void tooltip(const Frame& f, const Bars& b) const;
    void add_track_row(Frame& f);

    Shared& s_;
    StateMachines machines_;
    std::map<const UiDocument*, Open> open_;
    std::string new_id_, event_name_;
    bool loop_preview_ = false;
    int to_front_ = 0;  // for so many frames
    FieldHold hold_;

    enum class Drag { none, scrub, keys, event, box };
    Drag drag_ = Drag::none;
    ImVec2 pressed_at_;
    float box_top_ = 0;  // where the tracks began when it was drawn from there
    bool box_moved_ = false;
    KeyIds box_base_;                    // what stays chosen beside those in the box
    std::optional<ui::Clip> pressed_clip_;  // a drag changes this one, as far as the mouse is from where it began
    KeyIds pressed_keys_;
    int pressed_event_ = -1;
    double context_time_ = 0;
    std::optional<TrackId> context_track_;
};

// What the timeline has to know of the element a track belongs to; none when it is not there.
std::optional<TrackElement> track_element(Screen* screen, std::string_view key);
inline const TrackElement* pointer(const std::optional<TrackElement>& e) { return e ? &*e : nullptr; }
bool run(UiDocument& d, const std::optional<Command>& command);  // false: refused, or there was nothing to do

}  // namespace mason::editor::uiwork
