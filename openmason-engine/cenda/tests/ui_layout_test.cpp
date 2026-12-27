// Layout, placement and tree edits of an instance, where comparing with the Java runtime cannot reach.
#include "instance.hpp"

#include <cstdio>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

Value node(const char* id, Object style, Array children = {}) {
    return Object{{"id", id}, {"type", "Box"}, {"style", std::move(style)}, {"children", std::move(children)}};
}

Context context() {
    Context c;
    c.widgets = WidgetTable::read(Object{{"widgets", Array{Object{{"type", "Box"}, {"acceptsChildren", true}}}}});
    return c;
}

std::shared_ptr<const Document> document(Value root) { return read_document(Object{{"id", "d"}, {"document", Object{{"root", std::move(root)}}}}); }

bool finite(const Rect& r) { return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) && std::isfinite(r.height); }

// Yoga never visits what is inside a collapsed element, so a child inserted there has no layout yet. It must count
// as empty, not poison scroll ranges and the dirty region (the Java runtime threw here).
void inserting_into_a_collapsed_scroll_container() {
    Instance ui(document(node("root", {}, Array{node("hidden", {{"display", "none"}}, Array{node("list", {{"overflow", "scroll"}, {"height", 50}})})})), context());
    ui.set_metrics({200, 100, 1, 1});
    ui.update();
    ui.take_dirty_region();
    Element& row = ui.insert(*ui.find("list"), -1, read_node(node("row", {{"height", 80}})));
    ui.update();
    CHECK(finite(row.layout_rect) && finite(row.rect) && finite(row.bounds) && finite(ui.take_dirty_region()));
    CHECK(ui.find("list")->max_scroll_y == 0);
    CHECK(!ui.needs_update());
    ui.find("hidden")->write_style("display", "flex");
    ui.update();
    CHECK(row.rect == (Rect{0, 0, 200, 80}) && ui.find("list")->max_scroll_y == 30);
    CHECK(finite(ui.take_dirty_region()));
}

// Whoever still holds a removed element must not see its parent through a dangling pointer.
void a_held_child_outlives_its_parent() {
    ElementPtr child;
    {
        Instance ui(document(node("root", {}, Array{node("a", {}, Array{node("b", {})})})), context());
        child = ui.find("b")->shared_from_this();
        ui.remove(*ui.find("a"));
        CHECK(child->removed);
    }
    CHECK(child->parent == nullptr && !child->collapsed());
}
}  // namespace

int main() {
    inserting_into_a_collapsed_scroll_container();
    a_held_child_outlives_its_parent();
    if (failures == 0) std::puts("ui_layout: ok");
    return failures == 0 ? 0 : 1;
}
