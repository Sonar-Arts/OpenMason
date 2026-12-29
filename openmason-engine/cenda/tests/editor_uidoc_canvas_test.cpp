// The maths of the UI designer's canvas (apps/editor uidoc/; OpenMason #210): zoom, handles, resizing and moving as style, snapping,
// where a drop goes, aligning.

#include "uidoc/align.hpp"
#include "uidoc/canvas_transform.hpp"
#include "uidoc/drop_targets.hpp"
#include "uidoc/snap.hpp"

#include <cmath>
#include <cstdio>

using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(...)                                                                 \
    do {                                                                           \
        if (!(__VA_ARGS__)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            ++failures;                                                            \
        }                                                                          \
    } while (0)

bool near(float a, float b, float by = 1e-3f) { return std::abs(a - b) <= by; }

constexpr ResizeHandle kNW{-1, -1}, kN{0, -1}, kE{1, 0}, kSE{1, 1};

void transform() {
    CanvasTransform t;
    t.set_origin(100, 50);
    t.set(1, 20, 30);
    const float x = t.to_frame_x(400), y = t.to_frame_y(300);
    t.zoom_at(3, 400, 300);  // the point under the pointer stays there
    CHECK(near(t.to_screen_x(x), 400) && near(t.to_screen_y(y), 300) && near(t.to_frame_x(t.to_screen_x(x)), x));
    t.zoom_at(99, 0, 0);
    CHECK(t.zoom() == CanvasTransform::kMaxZoom && t.step(1) == 16.0f);

    CanvasTransform f;
    f.fit(0, 0, 1920, 1080, 1000, 800, 20, 1);
    CHECK(near(f.zoom(), 960 / 1920.0f) && near(f.to_screen_x(960), 500, 1e-2f));  // in the middle
    f.fit(0, 0, 100, 100, 1000, 800, 20, 1);
    CHECK(f.zoom() == 1);  // never larger than asked for
    f.fit(0, 0, 100, 100, 30, 30, 20, 1);
    CHECK(near(f.pan_x(), 450));  // no room: as it was

    // On whole pixels at whole zooms, for the picture and the mouse alike; what is stored stays.
    CanvasTransform s;
    s.set_origin(10, 20);
    s.sharpen(true);
    s.set(1, 5.5f, 7.3f);
    CHECK(s.to_screen_x(0) == 16 && s.to_screen_y(0) == 27 && s.to_screen_x(3) == 19 && s.to_frame_x(19) == 3 && s.to_frame_y(27) == 0);
    CHECK(s.pan_x() == 5.5f && s.pan_y() == 7.3f);
    s.set(3.00001f, 5.4f, 7.6f);  // as the wheel leaves it
    CHECK(s.to_screen_x(0) == 15 && s.to_screen_x(100) == 315 && s.to_screen_y(0) == 28 && s.to_frame_x(315) == 100);
    s.set(1.5f, 5.5f, 7.3f);
    CHECK(s.to_screen_x(0) == 15.5f && near(s.to_frame_x(18.5f), 2));
    s.zoom_at(2, 100, 90);
    const float under = s.to_frame_x(100);
    s.zoom_at(0.75f, 100, 90);
    CHECK(near(s.to_frame_x(100), under));

    t.set(1, 0, 0);
    CHECK(t.step(1) == 1.5f && t.step(-1) == 0.75f);
    t.set(0.05f, 0, 0);
    CHECK(t.step(-1) == 0.05f);
}

void handles() {
    const Box box{0, 0, 100, 50};
    CHECK(handle_at(box, 101, 51, 6) == kSE && handle_at(box, 50, 1, 6) == kN && !handle_at(box, 50, 25, 6));
    CHECK(handle_at({0, 0, 10, 10}, 5, 0, 6) != kN);  // a tiny box has only its corners
}

void resizing() {
    const Box start{100, 100, 300, 200};  // at two device pixels a logical one
    CHECK(resize_style(start, resized(start, kSE, 40, 20), kSE, 2, false, 0, 0) == (Declarations{{"width", 120}, {"height", 60}}));
    CHECK(resize_style(start, resized(start, kNW, 20, 10), kNW, 2, true, 50, 40) == (Declarations{{"width", 90}, {"left", 60}, {"height", 45}, {"top", 45}}));
    CHECK(resized(start, kE, -500, 0).width() >= 1);
    CHECK(move_style(10, 20, 10, 10, 2) == (Declarations{{"left", 15}, {"top", 25}}));
    CHECK(move_style(0, 0, -3, 3, 2) == (Declarations{{"left", -1}, {"top", 2}}));  // halves up
}

void snapping() {
    const Box moving{0, 0, 50, 50};
    const std::vector<Box> sibling{{100, 0, 150, 50}};
    const Snapped s = snap_move(moving, 47, 3, sibling, {true, true, 8, 5});
    CHECK(near(s.dx, 50) && near(s.dy, 0));
    CHECK(s.guides == (std::vector<Guide>{{true, 100, 0, 50}, {false, 0, 50, 150}}));

    const Snapped grid = snap_move(moving, 300, 300, {}, {false, true, 8, 2});
    CHECK(near(std::fmod(grid.dx, 8.0f), 0) && grid.guides.empty());
    CHECK(near(snap_move(moving, 47, 3, sibling, {}).dx, 47));

    const Snapped edge = snap_resize(moving, kE, 48, 9, sibling, {true, false, 0, 5});
    CHECK(near(edge.dx, 50) && near(edge.dy, 9) && edge.guides.size() == 1 && edge.guides[0].at == 100);
}

// A column "root" with "a" and "b" (40 high each, 10 apart), and a row "bar" below them with "c"; "free" has a position of its own.
struct Canvas {
    NodePtr root = make_node("root", "Box");
    std::map<std::string, CanvasElement> all{{"root", {"", {0, 0, 200, 200}}}, {"a", {"root", {10, 10, 100, 40}}}, {"b", {"root", {10, 60, 100, 40}}},
        {"free", {"root", {10, 11, 5, 5}, "column", true}}, {"bar", {"root", {0, 120, 200, 40}, "row"}}, {"c", {"bar", {20, 120, 30, 40}}}, {"c/in", {"c", {20, 120, 30, 40}}}};
    std::string hit;

    Canvas() {
        root = insert(root, {"root", "", kLast}, make_node("free", "Label"));
        for (const char* id : {"a", "b"}) root = insert(root, {"root", "", kLast}, make_node(id, "Label"));
        root = insert(root, {"root", "", kLast}, make_node("bar", "Box"));
        root = insert(root, {"bar", "", kLast}, make_node("c", "Label"));
    }
    std::optional<Drop> at(const std::string& under, float x, float y, const Names& dragged = {}) {
        const CanvasElements e{"root", [&](float, float) { return under; }, [this](const std::string& key) -> std::optional<CanvasElement> {
                                   const auto found = all.find(key);
                                   return found == all.end() ? std::nullopt : std::optional(found->second);
                               }};
        return drop_at(e, *root, x, y, dragged);
    }
};

void drops() {
    Canvas c;
    const auto between = c.at("b", 50, 65);  // over b, a label: into root, before it
    CHECK(between && between->place == (Place{"root", "", 2}) && between->container == "root");
    CHECK(between && near(between->y0, 55) && near(between->y1, 55) && near(between->x0, 10) && near(between->x1, 110));
    const auto first = c.at("root", 50, 12);  // "free" does not count
    CHECK(first && first->place.index == 1 && near(first->y0, 8));
    const auto row = c.at("c/in", 60, 130);  // from inside a component up to the row, behind its only child
    CHECK(row && row->place == (Place{"bar", "", 1}) && near(row->x0, 52) && near(row->x1, 52) && near(row->y0, 120) && near(row->y1, 160));
    c.all["bar"].direction = "row-reverse";
    CHECK(c.at("bar", 60, 130)->place.index == 0);

    const auto elsewhere = c.at("c", 60, 130, {"bar"});  // what is dragged does not take it, nor what is in it
    CHECK(elsewhere && elsewhere->container == "root" && elsewhere->place.index == 3);
    CHECK(!c.at("", 0, 0, {"root"}) && c.at("", 0, 500)->place.index == 4);

    c.root = remove(c.root, "c");  // an empty one shows the line at its start
    const auto empty = c.at("bar", 100, 130);
    CHECK(empty && near(empty->x0, 4) && near(empty->y0, 124) && near(empty->y1, 156));
}

void aligning() {
    const std::vector<AlignItem> items{{"a", {0, 0, 10, 10}, 0, 0}, {"b", {40, 20, 60, 30}, 40, 20}, {"c", {100, 5, 110, 15}, 100, 5}};
    CHECK(aligned(Align::left, items, std::nullopt, 1) == (std::vector<Placement>{{"b", 0, 20}, {"c", 0, 5}}));
    CHECK(aligned(Align::bottom, items, std::nullopt, 1) == (std::vector<Placement>{{"a", 0, 20}, {"c", 100, 20}}));
    CHECK(aligned(Align::distribute_x, items, std::nullopt, 1) == (std::vector<Placement>{{"b", 45, 20}}));  // gaps of 35
    CHECK(aligned(Align::distribute_x, {items[0], items[1]}, std::nullopt, 1).empty());
    const auto one = aligned(Align::center_x, {items[0]}, Box{0, 0, 200, 100}, 2);  // in its parent
    CHECK(one.size() == 1 && one[0].left == 48);
    CHECK(aligned(Align::left, {items[1]}, std::nullopt, 1).empty());
}

}  // namespace

int main() {
    transform();
    handles();
    resizing();
    snapping();
    drops();
    aligning();
    return failures == 0 ? 0 : 1;
}
