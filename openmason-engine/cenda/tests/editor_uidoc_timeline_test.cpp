// The timeline of UI documents (apps/editor uidoc/; OpenMason #210): edits of clips, the gestures as steps, time and pixels, and how it
// was last looked at.

#include "core/files.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/timeline_layout.hpp"
#include "uidoc/timeline_session.hpp"
#include "uidoc/timeline_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;
using Curve = ui::Easing::Curve;

namespace {

int failures = 0;
#define CHECK(...)                                                                 \
    do {                                                                           \
        if (!(__VA_ARGS__)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            ++failures;                                                            \
        }                                                                          \
    } while (0)

const TrackId kOpacity{"panel", "style:opacity"}, kSlide{"panel", "style:translate-y"};
constexpr Bezier kCurve{0.3, 1.4, 0.6, 1};

// Opacity 0 to 1 (ease-out) and translate-y 30 to 0 over half a second.
ui::Clip intro() {
    ui::Clip c = create_clip("intro", 0.5);
    c = set_key(c, kOpacity, 0, 0, Curve::kOut);
    c = set_key(c, kOpacity, 0.5, 1);
    c = set_key(c, kSlide, 0, 30);
    return set_key(c, kSlide, 0.5, 0);
}

struct Doc : UiDocument {
    Doc() : UiDocument(fs::path(UI_DOCUMENTS "/omui/pause_menu.omui")) {
        execute(add_clip("intro", 0.5));
        execute(edit_clip("Keys", "intro", "", [](const ui::Clip&) { return intro(); }));
        end_interaction();
    }
    const ui::Clip& clip() const { return archive().animations.at("intro"); }
    const std::vector<ui::AnimKey>& keys(const TrackId& id) const { return track(clip(), id)->keys; }
    bool run(const std::optional<Command>& c) { return c && execute(*c); }
};

bool equal(const ui::Clip& a, const ui::Clip& b) { return ui::write_clip(a) == ui::write_clip(b); }

template <typename Fn>
bool refuses(Fn&& fn, std::string_view why) {
    try {
        fn();
    } catch (const std::invalid_argument& e) {
        if (e.what() != why) std::fprintf(stderr, "  \"%s\"\n", e.what());
        return e.what() == why;
    }
    return false;
}

std::vector<double> times(const std::vector<ui::AnimKey>& keys) {
    std::vector<double> out;
    for (const ui::AnimKey& k : keys) out.push_back(k.time);
    return out;
}

void clips() {
    const ui::Clip c = intro();
    CHECK(c.tracks.size() == 2 && track(c, kOpacity)->keys.front().easing.curve == Curve::kOut);
    CHECK(refuses([&] { with_duration(c, 0.25); }, "keys or events at 0.500 s lie after 0.250 s"));
    CHECK(refuses([&] { with_duration(c, 0); }, "a clip lasts more than 0 and at most 3600 s"));
    CHECK(with_duration(c, 0.5).duration == 0.5 && with_loop(c, ui::Loop::kLoop).loop == ui::Loop::kLoop);
    CHECK(refuses([&] { set_key(c, kOpacity, 0.6, 0); }, "0.600 s lies outside the clip (0 to 0.500 s)"));
    CHECK(refuses([&] { move_keys(c, {{kOpacity, 0}}, 0.5); }, "a key of style:opacity is already at 0.500 s"));
    CHECK(refuses([&] { remove_keys(c, {{kOpacity, 0.1}}); }, "no key of style:opacity at 0.100 s"));
    CHECK(refuses([&] { add_track(c, "panel", "style:opacity"); }, "the clip already animates style:opacity on panel"));
    CHECK(refuses([&] { remove_track(c, {"title", "style:opacity"}); }, "no track style:opacity on title"));
    CHECK(refuses([&] { set_curve(c, {kOpacity, 0}, Bezier{2, 0, 1, 1}); }, "bezier x values must lie in [0, 1]"));

    CHECK(add_track(c, "a", "style:color").tracks.front().target == "a" && remove_track(c, kSlide).tracks.size() == 1);  // sorted
    const ui::Clip again = set_key(set_curve(c, {kOpacity, 0}, kCurve), kOpacity, 0.0000001, 0.5);  // the key that is there: its curve stays
    CHECK(track(again, kOpacity)->keys.size() == 2 && track(again, kOpacity)->keys[0].value == ui::Value(0.5) && track(again, kOpacity)->keys[0].easing.bezier == kCurve);
    CHECK(!track(set_easing(again, {kOpacity, 0}, Curve::kIn), kOpacity)->keys[0].easing.bezier);
    CHECK(track(set_value(c, {kSlide, 0}, 9), kSlide)->keys[0].value == ui::Value(9));

    // All of them, as far as the clip goes.
    const Moved all = move_keys(remove_keys(set_key(c, kSlide, 0.25, 5), {{kSlide, 0.5}}), {{kOpacity, 0}, {kSlide, 0.25}}, 9);
    CHECK(all.keys == (KeyIds{{kOpacity, 0.25}, {kSlide, 0.5}}));
}

void events() {
    ui::Clip c = add_event(add_event(intro(), 0.4, "late"), 0.1, " early ");
    CHECK(c.events[0].name == "early" && c.events[1].name == "late");
    CHECK(refuses([&] { add_event(c, 0, "  "); }, "an event needs a name"));
    c = move_event(c, 0, 0.5);
    CHECK(c.events[1].name == "early" && c.events[1].time == 0.5 && remove_event(c, 1).events.size() == 1);
}

void texts() {
    CHECK(seconds_text(0.0625) == "0.063" && seconds_text(12) == "12.000" && seconds_text(-0.5) == "-0.500" && rounded(0.1 + 0.2) == 0.3);
    CHECK(snap_time(0.51, 30) == 0.5 && snap_time(0.52, 30) == 0.533333 && snap_time(0.1234567, 0) == 0.123457);
}

void steps() {
    Doc d;
    const ui::Clip before = d.clip();
    CHECK(!d.execute(edit_clip("Move", "intro", "", [](const ui::Clip& c) { return move_keys(c, {{kOpacity, 0}}, 0.5).clip; })) && equal(d.clip(), before));
    CHECK(d.message == "a key of style:opacity is already at 0.500 s");

    // A drag is many frames and one step.
    const std::size_t done = d.steps().undo_labels().size();
    for (const double dt : {0.05, 0.1, 0.2}) {
        CHECK(d.execute(edit_clip("Move keys", "intro", "move", [&](const ui::Clip&) { return move_keys(before, {{kSlide, 0}}, dt).clip; })));
    }
    d.end_interaction();
    CHECK(d.steps().undo_labels().size() == done + 1 && d.keys(kSlide).front().time == 0.2);
    CHECK(d.history().undo() && equal(d.clip(), before));
}

void session() {
    Doc d;
    TimelineSession s;
    CHECK(s.copy(d.clip()) == 0 && !s.delete_selected(d.clip()) && !s.set_easing(d.clip(), Curve::kIn));
    s.select({kOpacity, 0});
    s.select({kOpacity, 0.5});
    s.select({kOpacity, 0.5});
    CHECK(s.copy(d.clip()) == 2 && TimelineSession::can_paste());
    CHECK(d.execute(edit_clip("Longer", "intro", "", [](const ui::Clip& c) { return with_duration(c, 2); })));
    s.selected_track = kOpacity;
    s.set_playhead(1);
    CHECK(d.run(s.paste(d.clip())) && d.steps().undo_label() == "Paste 2 keys");
    CHECK(s.selection == (KeyIds{{kOpacity, 1}, {kOpacity, 1.5}}));
    CHECK(times(d.keys(kOpacity)) == (std::vector<double>{0, 0.5, 1, 1.5}) && d.keys(kOpacity)[2].easing.curve == Curve::kOut);

    // A new key holds what the track showed there, or what the element shows when it has none.
    s.set_playhead(0.25);
    CHECK(d.run(s.key_at_playhead(d.clip(), kSlide, nullptr)) && d.keys(kSlide)[1].value == ui::Value(15));
    CHECK(s.selection == KeyIds{{kSlide, 0.25}});
    CHECK(s.selected_track == kSlide);
    const TrackElement label{find_widget("Label"), [](const std::string& target) { return target == "style:color" ? std::optional(ui::Value("#112233")) : std::nullopt; }};
    CHECK(value_at(d.clip(), {"title", "style:color"}, 0, &label) == ui::Value("#112233") && value_at(d.clip(), {"title", "style:scale"}, 0, &label) == ui::Value(1));
    CHECK(!value_at(d.clip(), {"title", "style:color"}, 0, nullptr) && !value_at(d.clip(), {"title", "prop:nothing"}, 0, &label));
    CHECK(can_animate({"title", "prop:text"}, label.widget) && !blends({"title", "prop:text"}, label.widget) && blends(kOpacity, nullptr));
    CHECK(!s.key_at_playhead(d.clip(), {"title", "style:color"}, nullptr));

    CHECK(d.run(s.set_easing(d.clip(), Curve::kStep)) && d.keys(kSlide)[1].easing.curve == Curve::kStep);
    CHECK(d.run(s.delete_selected(d.clip())) && d.steps().undo_label() == "Delete 1 key" && s.selection.empty());

    // The curve goes along, also to another track.
    CHECK(d.execute(edit_clip("Curve", "intro", "", [](const ui::Clip& c) { return set_curve(c, {kOpacity, 0}, kCurve); })));
    CHECK(track(move_keys(d.clip(), {{kOpacity, 0}}, 0.1).clip, kOpacity)->keys[0].easing.bezier == kCurve);
    s.selection = {{kOpacity, 0}};
    s.copy(d.clip());
    s.selected_track = kSlide;
    CHECK(d.run(s.paste(d.clip())) && d.keys(kSlide)[1].easing.bezier == kCurve);

    // Several properties go to tracks of their own; what lies past the end is left out.
    s.selection = {{kSlide, 0}, {kOpacity, 1.5}};
    CHECK(s.copy(d.clip()) == 2);
    s.selected_track = TrackId{"title", "style:left"};
    s.set_playhead(1);
    CHECK(d.run(s.paste(d.clip())) && track(d.clip(), {"title", "style:translate-y"})->keys.size() == 1 && track(d.clip(), {"title", "style:opacity"}) == nullptr);
    CHECK(s.selection == KeyIds{{{"title", "style:translate-y"}, 1}});

    s.set_playhead(9);
    s.selection.push_back({kOpacity, 0.7});
    s.retain(&d.clip());
    CHECK(s.selection.size() == 1 && !s.selected_track && s.playhead() == 2);
    s.retain(nullptr);
    CHECK(s.selection.empty());
}

bool close(float a, float b, float by = 1e-4f) { return std::abs(a - b) <= by; }

void layout() {
    const TimelineLayout whole(100, 400, 2, 1, 0);
    CHECK(close(whole.visible_start(), 0) && close(whole.visible_end(), 2) && close(whole.x_of(0), 100) && close(whole.x_of(2), 500) && close(whole.x_of(1), 300));
    const TimelineLayout part(50, 300, 4, 4, 1.5f);
    CHECK(close(part.visible_start(), 1.5f) && close(part.visible_end(), 2.5f) && part.visible(1.5f) && part.visible(2.5f) && !part.visible(1.4f) && !part.visible(2.6f));
    for (const float t : {1.5f, 1.7f, 2.0f, 2.5f}) CHECK(close(part.time_at(part.x_of(t)), t));
    CHECK(close(whole.time_at(-50), 0) && close(whole.time_at(900), 2));
    CHECK(close(TimelineLayout(0, 100, 1, 1, 0).seconds_of(50), 0.5f) && close(TimelineLayout(0, 100, 1, 2, 0).seconds_of(50), 0.25f));

    CHECK(close(TimelineLayout::clamp_scroll(5, 2, 2), 1) && close(TimelineLayout::clamp_scroll(-1, 2, 2), 0) && close(TimelineLayout::clamp_scroll(0.5f, 1, 2), 0));
    CHECK(close(TimelineLayout::snapped(0.51f, 30), 0.5f) && close(TimelineLayout::snapped(0.52f, 30), 0.5333333f) && TimelineLayout::snapped(0.517f, 0) == 0.517f);
    const float anchor = TimelineLayout(100, 400, 4, 1, 0).time_at(300);
    const TimelineLayout zoomed(100, 400, 4, 2, TimelineLayout::scroll_for_zoom(anchor, 300, 100, 400, 2, 4));
    CHECK(close(zoomed.time_at(300), anchor, 1e-3f));
}

void view() {
    Doc d;
    TimelineView v;
    v.active_clip = "intro";
    v.clip("intro").zoom = 4;
    v.clip("gone").scroll = 1;
    const auto bytes = v.stamp(d.archive());
    CHECK(bytes && bytes->text() ==
                       "{\n  \"activeClip\" : \"intro\",\n  \"clips\" : {\n    \"intro\" : {\n      \"scroll\" : 0.0,\n      \"zoom\" : 4.0\n    }\n  },\n"
                       "  \"snapFps\" : 60.0\n}");
    if (!bytes) return;
    author::Archive a = d.archive();
    a.editor.insert_or_assign(std::string(TimelineView::kEntry), *bytes);
    const TimelineView back = TimelineView::restore(a);
    CHECK(back.active_clip == "intro" && back.clips.size() == 1 && back.clips.at("intro").zoom == 4 && back.snap_fps == 60);
    a.editor.insert_or_assign(std::string(TimelineView::kEntry), author::Bytes("{oops"));
    CHECK(TimelineView::restore(a).clips.empty());
    a.animations.clear();
    CHECK(!v.stamp(a) && v.active_clip.empty());
}

}  // namespace

int main() {
    clips();
    events();
    texts();
    steps();
    session();
    layout();
    view();
    return failures == 0 ? 0 : 1;
}
