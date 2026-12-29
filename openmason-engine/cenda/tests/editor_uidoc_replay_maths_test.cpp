// The numbers of the canvas and the timeline of UI documents, recorded from the Java editor (*.maths, by UiDocMathsFixtureTest;
// OpenMason #210).

#include "editor_uidoc_steps.hpp"
#include "uidoc/align.hpp"
#include "uidoc/canvas_transform.hpp"
#include "uidoc/snap.hpp"
#include "uidoc/timeline_layout.hpp"

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::replay;

namespace {

std::string told(float v) { return mason::ui::java_text(v); }
std::string told(double v) { return mason::ui::java_text(v); }
std::string told(bool v) { return truth(v); }
template <typename First, typename Second, typename... More>
std::string told(First first, Second second, More... more) {
    std::string out = told(first);
    return ((out += " " + told(second)), ..., (out += " " + told(more)));
}
std::string told(const Box& b) { return told(b.l, b.t, b.r, b.b); }

float at(const Value& list, std::size_t i) { return static_cast<float>((*list.array())[i].as_number(0)); }
Box box(const Value& v) { return {at(v, 0), at(v, 1), at(v, 2), at(v, 3)}; }
Box box(const std::string& s) { return box(json(s)); }
std::vector<Box> boxes(const std::string& s) {
    std::vector<Box> out;
    const Value all = json(s);
    for (const Value& b : *all.array()) out.push_back(box(b));
    return out;
}
ResizeHandle handle(const std::string& s) { return kHandles[integer(s)]; }
SnapSettings settings(const Words& s, std::size_t from) { return {on(s[from]), on(s[from + 1]), real32(s[from + 2]), real32(s[from + 3])}; }

std::string told(const Declarations& style) {
    std::string out;
    for (const auto& [property, value] : style) out += (out.empty() ? "" : " ") + property + " " + told(*value.value().number());
    return out;
}

std::string told(const Snapped& r) {
    std::string out = told(r.dx, r.dy);
    for (const Guide& g : r.guides) out += (g.vertical ? " | x " : " | y ") + told(g.at, g.from, g.to);
    return out;
}

std::string align(const Words& s) {
    std::vector<AlignItem> items;
    const Value all = json(s[2]);
    for (const Value& i : *all.array()) items.push_back({(*i.array())[0].as_string(), box((*i.array())[1]), at(i, 2), at(i, 3)});
    std::string out;
    for (const Placement& p : aligned(static_cast<Align>(integer(s[1])), items, s[3] == "null" ? std::nullopt : std::optional(box(s[3])), real32(s[4]))) {
        out += (out.empty() ? "" : " ") + p.key + " " + told(p.left, p.top);
    }
    return out.empty() ? "nothing" : out;
}

std::string view(const std::vector<Words>& steps) {
    CanvasTransform t;
    for (const Words& s : steps) {
        const auto n = [&](std::size_t i) { return real32(s[i]); };
        if (s[0] == "set") t.set(n(1), n(2), n(3));
        else if (s[0] == "origin") t.set_origin(n(1), n(2));
        else if (s[0] == "pan") t.pan_by(n(1), n(2));
        else if (s[0] == "at") t.zoom_at(n(1), n(2), n(3));
        else if (s[0] == "step") t.zoom_at(t.step(integer(s[1])), n(2), n(3));
        else if (s[0] == "fit") t.fit(n(1), n(2), n(3), n(4), n(5), n(6), n(7), n(8));
        else throw std::logic_error("what is " + s[0]);
    }
    return told(t.zoom(), t.pan_x(), t.pan_y(), t.to_screen_x(10), t.to_screen_y(20), t.to_frame_x(30), t.to_frame_y(40), t.step(1), t.step(-1));
}

std::string answer(const std::string& line) {
    const Words s = words(line);
    const std::string& what = s[0];
    const auto n = [&](std::size_t i) { return real32(s[i]); };
    if (what == "view") return view(parts(s, 1));
    if (what == "handle") {
        const Box b = box(s[1]);
        const auto h = handle_at(b, n(2), n(3), n(4));
        return h ? std::to_string(std::ranges::find(kHandles, *h) - std::begin(kHandles)) + " " + told(h->x(b), h->y(b)) : "none";
    }
    if (what == "resized") return told(resized(box(s[1]), handle(s[2]), n(3), n(4)));
    if (what == "resizestyle") return told(resize_style(box(s[1]), box(s[2]), handle(s[3]), n(4), on(s[5]), n(6), n(7)));
    if (what == "movestyle") return told(move_style(n(1), n(2), n(3), n(4), n(5)));
    if (what == "snapmove") return told(snap_move(box(s[1]), n(2), n(3), boxes(s[4]), settings(s, 5)));
    if (what == "snapresize") return told(snap_resize(box(s[1]), handle(s[2]), n(3), n(4), boxes(s[5]), settings(s, 6)));
    if (what == "align") return align(s);
    if (what == "boxes") {
        const Box a = box(s[1]), b = box(s[2]);
        return told(a.united(b)) + " " + told(a.intersects(b), a.contains(n(3), n(4))) + " " + told(Box::spanning(a.l, a.t, b.l, b.t)) + " " + told(a.cx(), a.cy());
    }
    if (what == "layout") {
        const TimelineLayout t(n(1), n(2), n(3), n(4), n(5));
        std::string out = told(t.visible_start(), t.visible_end(), t.visible_length());
        const Value all = json(s[6]);
        for (std::size_t i = 0; i < all.array()->size(); ++i) {
            const float v = at(all, i);
            out += " " + told(t.x_of(v), t.time_at(v), t.seconds_of(v), t.visible(v));
        }
        return out;
    }
    if (what == "zoom") return told(TimelineLayout::clamp_zoom(n(1)), TimelineLayout::clamp_scroll(n(2), n(1), n(3)));
    if (what == "anchor") return told(TimelineLayout::scroll_for_zoom(n(1), n(2), n(3), n(4), n(5), n(6)));
    if (what == "frame") return told(TimelineLayout::snapped(n(1), n(2)), snap_time(real(s[1]), real(s[2])));
    if (what == "seconds") return told(rounded(real(s[1]))) + " " + seconds_text(real(s[1]));
    throw std::logic_error("what is " + what);
}

struct Maths {
    std::string answer(const std::string& line) const { return ::answer(line); }
    void show_document() const {}
};

}  // namespace

int main() {
    replay_all(".maths", [] { return std::make_unique<Maths>(); });
    return failures == 0 ? 0 : 1;
}
