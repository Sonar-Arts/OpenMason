// The parts of the runtime working together through one Session, in the order a host drives them.
#include "session.hpp"

#include <cstdio>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

Value property(const char* name, const char* type) { return Object{{"name", name}, {"type", type}}; }

Context context() {
    Context c;
    c.widgets = WidgetTable::read(Object{{"widgets", Array{
        Object{{"type", "Box"}, {"acceptsChildren", true}},
        Object{{"type", "Button"}, {"acceptsChildren", true}, {"properties", Array{property("tooltip", "string"), property("tooltipKey", "string")}}}}}});
    return c;
}

std::shared_ptr<const Document> document(double wide) {
    return read_document(Object{{"id", "d"}, {"document", Object{{"styleSheets", Array{"main"}},
        {"root", Object{{"id", "root"}, {"type", "Box"}, {"children", Array{Object{{"id", "go"}, {"type", "Button"},
            {"classes", Array{"b"}}, {"props", Object{{"tooltipKey", "tip.go"}}}}}}}}}},
        {"styles", Object{{"main", Object{{"id", "main"}, {"rules", Array{
            Object{{"selector", ".b"}, {"style", Object{{"width", 100}, {"height", 20}}}},
            Object{{"selector", ".b:hover"}, {"style", Object{{"width", wide}}},
                   {"transitions", Array{Object{{"property", "width"}, {"duration", 1}}}}}}}}}}}});
}
}  // namespace

// A bound, virtualized list with live host data: clicks select, pushes reach rows, a recycled row starts over.
void bound_list() {
    Array items;
    for (int i = 0; i < 100; i++) items.push_back(Object{{"id", "i" + std::to_string(i)}, {"wide", 40 + i}});
    const Value row(Object{{"id", "row"}, {"type", "Button"}, {"classes", Array{"b"}},
        {"bindings", Array{Object{{"target", "style:width"}, {"path", ".wide"}}}}});
    Context c = context();
    c.widgets.widgets["ListView"] = Widget{"ListView", 1, true, false, {{"itemHeight", {ValueType::kNumber, 0, {}}}, {"items", {ValueType::kList, {}, {}}},
        {"selectionMode", {ValueType::kString, "single", {}}}}};
    Session s(read_document(Object{{"id", "d"}, {"document", Object{{"root", Object{{"id", "list"}, {"type", "ListView"}, {"style", Object{{"height", 100}}},
        {"props", Object{{"itemHeight", 20}}}, {"bindings", Array{Object{{"target", "prop:items"}, {"path", "bag"}}}}, {"children", Array{row}}}}}}}), std::move(c), {});
    int observed = 0;
    DataHost host;
    host.root = [](const std::string& name) {
        return name == "bag" ? Value(Object{{"contract", "game:bag"}, {"type", Object{{"item", "any"}, {"identity", "id"}}}}) : Value();
    };
    host.state = [&](const std::string&, bool observe) { observed += observe; return Value(Object{{"ready", items}}); };
    host.unobserve = [&](const std::string&) { observed--; };
    s.bind(std::move(host), std::map<std::string, int, std::less<>>{{"game:bag", 1}}, {});
    const Metrics m{300, 100, 1, 1};
    s.layout(m);
    s.layout(m);
    ListBinding& list = *s.binder->list(s.ui.root());
    CHECK(observed == 1 && list.rows().size() == 7 && list.rows()[1]->rect.width == 41 && s.ui.diagnostics().empty());

    s.input.pointer_move(5, 25);
    s.input.pointer_down(5, 25, 0, 0);
    s.input.pointer_up(5, 25, 0, 0);
    CHECK(list.selected() != nullptr && *list.selected()->field("id")->string() == "i1" && list.rows()[1]->has_state("checked"));

    s.scope->changed(Array{Object{{"root", "bag"}, {"changes", Array{Array{"update", 1, Object{{"id", "i1"}, {"wide", 99}}}, Array{"remove", 0}}}}});
    s.layout(m);
    CHECK(list.rows()[0]->rect.width == 99 && list.items().size() == 99);
    s.ui.root().scroll_to(0, 1000);
    s.layout(m);
    CHECK(list.first_index() == 49 && !list.rows()[0]->has_state("checked") && list.rows()[0]->rect.width == 90);
    s.close();
    s.close();
    CHECK(observed == 0);
}

int main() {
    bound_list();
    Session s(document(200), context(), {});
    const Metrics m{400, 300, 1, 1};
    const auto step = [&](double dt) { s.input.tick(dt); s.advance(dt); s.layout(m); };
    const auto width = [&] { return s.ui.find("go")->rect.width; };
    int clicks = 0;
    s.input.events.on(*s.ui.find("go"), EventType::kClick, [&](Event&) { clicks++; });
    step(0);
    CHECK(width() == 100);

    // The pointer hovers the button: its style eases, and layout follows the animation.
    s.input.pointer_move(50, 10);
    step(0);
    CHECK(s.ui.find("go")->has_state("hover"));
    step(0.5);
    CHECK(width() == 150);
    step(0.5);
    CHECK(width() == 200 && !s.motion.animator.animating());

    // The tooltip is the localized one, and a new language shows.
    s.l10n.set_catalog("en", {{"tip.go", "Go!"}});
    step(5);
    CHECK(s.input.tooltips.current() && s.input.tooltips.current()->text == "Go!");

    // A reload keeps handlers and hover by key and takes the new sheet.
    s.reload(document(300));
    step(0);
    step(2);
    CHECK(width() == 300);
    s.input.pointer_down(250, 10, 0, 0);
    CHECK(s.input.pointer_up(250, 10, 0, 0) && clicks == 1);

    // A removed element takes hover, press and handlers with it.
    s.input.pointer_down(250, 10, 0, 0);
    s.ui.remove(*s.ui.find("go"));
    step(0.1);
    s.input.pointer_up(250, 10, 0, 0);
    CHECK(clicks == 1 && s.ui.find("go") == nullptr && !s.motion.animator.animating());

    if (failures == 0) std::puts("ui_session: ok");
    return failures == 0 ? 0 : 1;
}
