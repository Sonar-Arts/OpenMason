// The behaviour graphs of a UI document without their window (apps/editor uidoc/graph_*; OpenMason #210): what the Java editor's tests
// GraphEditorTest, GraphSceneTest, GraphCanvasViewTest, GraphValuesTest, PinConnectPickerTest and PaletteSelectionTest say.

#include "core/files.hpp"
#include "graph_kinds.hpp"
#include "omui.hpp"
#include "uidoc/graph_view.hpp"

#include <cmath>
#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;
using Editor = GraphSession::Editor;
using ui::PortType;
using ui::Value;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

bool near(double a, double b, double reach = 1e-9) { return std::abs(a - b) <= reach; }

using Names = std::vector<std::string>;
constexpr const char* kCode = R"(local M = {}
--- Adds two numbers.
---@param a integer
---@param b integer
---@return integer sum
function M.add(a, b) return a + b end
return M
)";

ArchivePtr document() {
    auto a = std::make_shared<author::Archive>();
    a->manifest.document_id = "t:ui/edit";
    NodePtr root = make_node("root", "Box");
    root = insert(root, {"root", "", kLast}, make_node("go", "Button"));
    a->document.root = insert(root, {"root", "", kLast}, make_node("out", "Label"));
    a->document.code_behind = "main";
    a->scripts["main"] = kCode;
    return a;
}

std::string add(GraphSession& s, const std::string& kind, const ui::ValueMap& props, double x, double y, const std::string& body = "") {
    return s.edit([&](Editor& e) { return e.add_node(body, kind, props, x, y); });
}
std::string link(GraphSession& s, const std::string& a, const std::string& out, const std::string& b, const std::string& in) {
    return s.edit([&](Editor& e) { return e.connect("", a, out, b, in); });
}
void input(GraphSession& s, const std::string& node, const std::string& port, const Value& v) {
    s.edit([&](Editor& e) { e.set_input("", node, port, v); });
}
void prop(GraphSession& s, const std::string& node, const std::string& name, const Value& v) {
    s.edit([&](Editor& e) { e.set_prop("", node, name, v); });
}

// click(go) -> set-text(out) with a literal.
void click_writes_text(GraphSession& s) {
    const std::string click = add(s, "ui:event.click", {{"target", "go"}}, 0, 0), set = add(s, "ui:element.set-text", {{"target", "out"}}, 300, 0);
    CHECK(link(s, click, "then", set, "exec").empty());
    input(s, set, "text", "hi");
}

std::string text_of(const author::Graph& g) { return author::graph_source_sha256(g); }

void history() {
    GraphSession s(document(), "behaviors");
    CHECK(!s.unsaved() && !s.can_undo() && !s.edited()->graphs.contains("behaviors"));  // the document has no such graph, and gets none for looking
    const std::string empty = text_of(s.graph());
    CHECK(add(s, "ui:event.click", {{"target", "go"}}, 10, 20) == "click");
    const std::string set = add(s, "ui:element.set-text", {{"target", "out"}}, 300, 20);
    link(s, "click", "then", set, "exec");
    input(s, set, "text", "hi");
    const std::string full = text_of(s.graph());
    CHECK(s.undo_label() == "Set text" && !s.redo());
    CHECK(s.undo() && s.undo() && s.undo() && s.undo() && !s.undo() && text_of(s.graph()) == empty);
    while (s.redo()) {}
    CHECK(text_of(s.graph()) == full && s.diagnostics().empty());
    // What changes nothing is no step.
    input(s, set, "text", "hi");
    s.edit([](Editor& e) { e.move_nodes("", {"click"}, 0, 0); });
    CHECK(s.undo_label() == "Set text");
    try {
        s.edit([](Editor& e) { e.set_prop("", "nobody", "target", Value("go")); });
        CHECK(false);
    } catch (const std::invalid_argument&) {
        CHECK(s.undo_label() == "Set text");
    }
}

void begun() {
    GraphSession s(document(), "behaviors");
    const std::string note = s.edit([](Editor& e) { return e.add_comment("", 0, 0, 100, 100, "later"); });
    CHECK(s.unsaved() && s.edited() == s.document());  // that is something in it
    s.undo();
    CHECK(!s.unsaved() && !s.edited()->graphs.contains("behaviors"));
    s.switch_graph("extra");
    CHECK(s.unsaved() && s.edited()->graphs.contains("extra") && !s.edited()->graphs.contains("behaviors"));
    s.mark_saved();
    s.switch_graph("behaviors");
    add(s, "ui:log", {}, 0, 0);
    s.mark_saved();
    s.edit([](Editor& e) { e.remove_nodes("", {"log"}); });
    CHECK(s.edited()->graphs.contains("behaviors"));  // it is the document's now: emptied, not gone
}

void drags() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    const auto move = [&](const std::string& token) { s.edit([](Editor& e) { e.move_nodes("", {"click"}, 5, 0); }, token); };
    move("d1"), move("d1"), move("d1");
    CHECK(s.node("", "click")->x == 15);
    s.undo();
    CHECK(s.node("", "click")->x == 0);
    s.redo();
    s.end_drag();
    move("d1");
    s.undo();
    CHECK(s.node("", "click")->x == 15);
}

void links() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    const std::string format = add(s, "ui:format", {{"template", "n={n}"}}, 0, 200), compare = add(s, "ui:compare", {}, 0, 300), branch = add(s, "ui:flow.branch", {}, 300, 300);
    const Editor& e = s.ask();
    CHECK(e.link_problem("", "click", "then", "set_text", "text") == "exec pins only link to exec pins");
    CHECK(e.link_problem("", compare, "result", "set_text", "text").empty());
    CHECK(e.link_problem("", format, "text", branch, "condition") == "string does not convert to bool");
    CHECK(e.link_problem("", format, "n", "set_text", "text") == "connect an output to an input");
    CHECK(e.link_problem("", format, "text", format, "n") == "a node cannot link to itself");
    CHECK(link(s, "set_text", "text", format, "text").empty());  // from either end
    const auto into = [&](std::string_view port) { return std::ranges::count_if(s.edges(""), [&](const author::GraphEdge& l) { return l.to_node == "set_text" && l.to_port == port; }); };
    CHECK(into("text") == 1 && !s.node("", "set_text")->inputs.contains("text"));
    const std::string other = add(s, "ui:to-text", {}, 0, 400);
    link(s, other, "text", "set_text", "text");
    CHECK(into("text") == 1);
    const std::string log = add(s, "ui:log", {}, 600, 0);
    link(s, "click", "then", log, "exec");
    CHECK(into("exec") == 0);
}

void copies() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    const auto paste = [&](const std::string& clip, double x, double y, const std::string& body = "") { return s.edit([&](Editor& e) { return e.paste(body, clip, x, y); }); };
    CHECK(paste(s.ask().copy("", {"click", "set_text"}), 1000, 1000) == (Names{"click_2", "set_text_2"}));
    CHECK(s.node("", "click_2")->x == 1000 && s.edges("").size() == 2);
    const std::string alone = s.ask().copy("", {"set_text"});
    CHECK(paste(alone, 0, 600).size() == 1 && s.edges("").size() == 2);
    CHECK(paste("not a clip", 0, 0).empty() && paste("{\"id\":\"other\",\"nodes\":[]}", 0, 0).empty());
    const Names twin = s.edit([](Editor& e) { return e.duplicate("", {"click"}); });
    CHECK(s.node("", twin.front())->x == 40);
    s.edit([](Editor& e) { e.add_function("helper", {{"exec", "exec"}}, {{"then", "exec"}}); });
    const Names inside = paste(alone, 0, 100, "helper");
    CHECK(s.node("helper", inside.front()) != nullptr && s.has_body("helper") && !s.has_body("nobody"));
    s.undo(), s.undo();
    CHECK(!s.has_body("helper"));
}

void annotations() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    const std::string before = text_of(s.graph());
    const std::string note = s.edit([](Editor& e) { return e.add_comment("", -20, -20, 700, 200, "click handling"); });
    s.edit([](Editor& e) { return e.group("", {"click", "set_text"}, "writer"); });
    CHECK(text_of(s.graph()) == before && s.document()->editor.contains("editor/graphs/behaviors.layout.json"));
    s.edit([&](Editor& e) { e.move_comment(note, 100, 0); }, "m");  // with the nodes in it
    CHECK(s.node("", "click")->x == 100 && s.node("", "set_text")->x == 400 && s.layout().comments.front().x == 80);
    s.undo();
    CHECK(s.node("", "click")->x == 0);
    s.edit([](Editor& e) { e.remove_nodes("", {"set_text"}); });
    CHECK(s.edges("").empty() && s.layout().groups.front().nodes == Names{"click"});
    s.undo();
    CHECK(s.edges("").size() == 1 && s.layout().groups.front().nodes == (Names{"click", "set_text"}));
    s.edit([&](Editor& e) { e.remove_comment(note); });
    CHECK(s.groups_of("", "click").size() == 1 && s.groups_of("", "click").front().title == "writer" && s.groups_of("", "nobody").empty());
    s.edit([](Editor& e) { e.ungroup("group"); });
    s.edit([&](Editor& e) { e.ungroup(s.layout().groups.empty() ? "" : s.layout().groups.front().id); });
    CHECK(!s.document()->editor.contains("editor/graphs/behaviors.layout.json"));
}

void renames() {
    GraphSession s(document(), "behaviors");
    s.edit([](Editor& e) { e.add_variable({"score", ui::ValueType::kInt, Value(0)}); });
    const std::string get = add(s, "ui:variable.get", {{"variable", "score"}}, 0, 0);
    s.edit([](Editor& e) { e.rename_variable("score", "points"); });
    CHECK(s.node("", get)->props.at("variable") == Value("points"));
    s.edit([](Editor& e) { e.add_function("twice", {{"x", "number"}}, {{"y", "number"}}); });
    const std::string call = add(s, "ui:function.call", {{"function", "twice"}}, 0, 100);
    s.edit([](Editor& e) { e.add_comment("twice", 0, 0, 100, 100, "inside"); });
    s.edit([](Editor& e) { e.rename_function("twice", "double"); });
    CHECK(s.node("", call)->props.at("function") == Value("double") && s.layout().comments.front().function == "double" && s.node("double", "entry") != nullptr);
}

void checks() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    CHECK(s.diagnostics().empty());
    prop(s, "set_text", "target", "nowhere");
    CHECK(s.diagnostics().front().code == "MISSING_ELEMENT" && s.diagnostics().front().node == "set_text");
    CHECK(to_text(s.diagnostics().front(), "behaviors").starts_with("ERROR MISSING_ELEMENT behaviors#set_text: "));
    CHECK(!s.compile(false).lua && !s.convert_to_script("broken").empty() && s.document()->scripts.size() == 1);
    s.undo();
    CHECK(s.diagnostics().empty());
    s.edit([](Editor& e) { e.add_function("f", {{"exec", "exec"}, {"v", "string"}}, {{"then", "exec"}}); });
    const std::string call = add(s, "ui:function.call", {{"function", "f"}}, 0, 300), text = add(s, "ui:to-text", {}, 0, 400);
    CHECK(link(s, text, "text", call, "v").empty());
    s.edit([](Editor& e) { e.set_signature("f", {{"exec", "exec"}}, {{"then", "exec"}}); });
    CHECK(std::ranges::any_of(s.diagnostics(), [&](const author::GraphDiagnostic& d) { return d.code == "BROKEN_LINK" && d.node == call; }));
    CHECK(graph_view(s, "", [](const std::string&) { return 1.0; }).links.size() == 1);  // the broken one is not drawn
}

void palette() {
    GraphSession s(document(), "behaviors");
    const auto all = s.ask().palette("", "add");
    const auto call = std::ranges::find(all, "lua:call", &author::PaletteEntry::kind);
    CHECK(call != all.end() && call->props == (ui::ValueMap{{"function", "add"}}));
    CHECK(s.ports_of("", *call).input("a") != nullptr && s.ports_of("", *call).output("sum") != nullptr);
    CHECK(s.ports_of("", {"no:kind", "", "", ""}).inputs.empty());
    CHECK(add(s, call->kind, call->props, 0, 0) == "add" && s.ask().ports("", "add").input("a") != nullptr);
    CHECK(s.ask().palette("", "bran").front().title == "Branch");
    const auto any = s.ask().palette("", "");
    CHECK(std::ranges::find(any, "ui:function.entry", &author::PaletteEntry::kind) == any.end());
    const std::string click = add(s, "ui:event.click", {}, 0, 100);
    CHECK(s.ask().options("", click, "target") == (Names{"root", "go", "out"}));
    prop(s, click, "target", "go");
    CHECK(s.ask().targets("", click) == Names{"go"});
}

void scripts() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    s.edit([](Editor& e) { return e.add_comment("", 0, 0, 400, 100, "note"); });
    // What is saved is what was there.
    s.mark_saved();
    CHECK(!s.unsaved());
    const auto back = std::make_shared<const author::Archive>(author::read_omui(author::write_omui(*s.document())).archive);
    GraphSession again(back, "behaviors");
    CHECK(text_of(again.graph()) == text_of(s.graph()) && again.layout().comments.size() == 1 && !again.unsaved());

    CHECK(s.convert_to_script("behaviors_script").empty());
    const std::string module = s.document()->scripts.at("behaviors_script");
    CHECK(module.contains("function G.bind(module)") && module.contains("-- node set_text") && !module.contains("-- @node") && s.undo_label() == "Convert behaviors to script");
    for (const char* name : {"behaviors_script", "Not An Id"}) {
        try {
            s.convert_to_script(name);
            CHECK(false);
        } catch (const std::invalid_argument& e) {
            CHECK(std::string(e.what()) == (name[0] == 'N' ? "'Not An Id' is not a part id" : "scripts/behaviors_script.lua exists"));
        }
    }
    s.undo();
    CHECK(!s.document()->scripts.contains("behaviors_script") && !s.unsaved());
}

void arrange() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    const std::string format = add(s, "ui:format", {{"template", "x{n}"}}, 900, 900);
    link(s, format, "text", "set_text", "text");
    const std::string open = add(s, "ui:event.open", {}, 500, -500), log = add(s, "ui:log", {}, 0, 0);
    link(s, open, "then", log, "exec");
    s.edit([](Editor& e) { e.arrange(""); });
    const auto at = [&](const std::string& id) { return s.node("", id); };
    CHECK(at("click")->x == 0 && at("set_text")->x == 280 && at("click")->y == at("set_text")->y);
    CHECK(at(format)->y > at("set_text")->y && at(open)->y > at(format)->y && s.undo_label() == "Arrange");
}

void several_graphs() {
    GraphSession s(document(), "behaviors");
    click_writes_text(s);
    s.mark_saved();
    s.switch_graph("extra");
    CHECK(s.undo_label() == "New graph extra" && s.unsaved());
    add(s, "ui:event.open", {}, 0, 0);
    s.switch_graph("behaviors");
    s.edit([](Editor& e) { e.remove_nodes("", {"set_text"}); });
    s.undo();
    CHECK(s.graph_id() == "behaviors" && s.node("", "set_text") != nullptr);
    s.undo();
    CHECK(s.graph_id() == "extra" && s.nodes("").empty());
    s.undo();
    CHECK(s.graph_id() == "behaviors" && !s.document()->graphs.contains("extra") && !s.unsaved());
    s.redo(), s.redo();
    CHECK(s.graph_id() == "extra" && s.nodes("").size() == 1);
    try {
        s.switch_graph("No Id");
        CHECK(false);
    } catch (const std::invalid_argument& e) {
        CHECK(std::string(e.what()) == "'No Id' is not a part id (lowercase, digits, _ - /)");
    }
}

// --- The canvas -------------------------------------------------------------------------------------------

void picture() {
    const std::string file = std::string(UI_DOCUMENTS) + "/script/graph_pause.omui";
    GraphSession s(std::make_shared<const author::Archive>(author::read_omui(*read_file(file)).archive), "pause");
    const auto view = [&] { return graph_view(s, "", [](const std::string& t) { return static_cast<double>(t.size()) * 7; }); };
    const GraphView v = view();
    CHECK(v.nodes.size() == s.nodes("").size() && v.links.size() == s.edges("").size() && !v.links.empty());
    for (const GraphView::Link& l : v.links) {
        const int from = v.index_of(l.edge.from_node);
        const CanvasPoint a = v.boxes[static_cast<std::size_t>(from)].pin(true, pin_index(v.find(l.edge.from_node)->outputs, l.edge.from_port));
        CHECK(near(a.x, l.curve.points[0].x) && near(a.y, l.curve.points[0].y));
    }
    const auto has = [&](GraphView::Role r) { return std::ranges::any_of(v.nodes, [&](const GraphView::Node& n) { return n.role == r; }); };
    CHECK(has(GraphView::Role::event) && has(GraphView::Role::statement));
    CHECK(std::ranges::any_of(v.nodes, [](const GraphView::Node& n) { return std::ranges::any_of(n.outputs, &GraphView::Pin::connected); }));
    CanvasView camera;
    camera.frame(v.boxes, 1200, 800);
    for (const CanvasBox& b : v.boxes) {
        const int hit = camera.box_at(v.boxes, camera.to_screen(b.middle()));
        CHECK(hit >= 0 && v.boxes[static_cast<std::size_t>(hit)].contains(b.middle()));
    }
    const GraphView::Link first = v.links.front();
    s.edit([&](Editor& e) { e.move_nodes("", {first.edge.from_node}, 30, 10); }, "t");
    const GraphView moved = view();
    const auto same_link = std::ranges::find_if(moved.links, [&](const GraphView::Link& l) { return l.edge == first.edge; });
    CHECK(same_link != moved.links.end() && near(same_link->curve.points[0].x, first.curve.points[0].x + 30));

    // The value of an input that nothing leads to stands beside it.
    GraphSession t(document(), "behaviors");
    click_writes_text(t);
    const GraphView named = graph_view(t, "", [](const std::string&) { return 10.0; });
    CHECK(named.find("set_text")->inputs[1].label == "text = \"hi\"" && named.find("set_text")->inputs[0].label == "exec" && named.find("nobody") == nullptr);
}

void comments() {
    const std::vector<author::GraphComment> all{{"c1", "", 100, 100, 300, 200, "x", ""}};
    CanvasView v;
    const CommentHit title = comment_at(v, all, {150, 110}), grip = comment_at(v, all, {395, 295});
    CHECK(title.comment == 0 && !title.grip && grip.comment == 0 && grip.grip);
    CHECK(comment_at(v, all, {250, 200}).comment == -1 && comment_at(v, all, {50, 50}).comment == -1);
    // Links are met near their curve only, the nearest of them.
    const CanvasCurve a = CanvasCurve::between({0, 0}, {300, 100}), b = CanvasCurve::between({0, 200}, {300, 300});
    const std::vector<CanvasCurve> curves{a, b};
    const CanvasPoint m = a.at(0.5);
    CHECK(v.curve_at(curves, {m.x + 2, m.y + 2}, 7) == 0 && v.curve_at(curves, {m.x + 40, m.y - 40}, 7) == -1 && v.curve_at(curves, b.at(0.3), 7) == 1);
}

// --- Values and choices ----------------------------------------------------------------------------------

void values() {
    const auto is = [](PortType t, const char* text, std::optional<Value> v) { return parse_literal(t, text) == v; };
    CHECK(is(PortType::kBool, " True ", Value(true)) && is(PortType::kBool, "yes", std::nullopt));
    CHECK(is(PortType::kInt, "12", Value(12)) && is(PortType::kInt, "+3", Value(3)) && is(PortType::kInt, "1.5", std::nullopt));
    CHECK(is(PortType::kNumber, "1.5", Value(1.5)) && is(PortType::kNumber, "abc", std::nullopt) && is(PortType::kString, "", Value("")));
    CHECK(is(PortType::kColor, "#FF8800", Value("#FF8800")) && is(PortType::kColor, "red", std::nullopt));
    CHECK(is(PortType::kList, "[1,\"a\"]", Value(ui::Array{Value(1), Value("a")})) && is(PortType::kList, "{\"a\":1}", std::nullopt));
    CHECK(parse_literal(PortType::kObject, "{\"a\":1}")->object() != nullptr && is(PortType::kObject, "{oops", std::nullopt));
    CHECK(is(PortType::kAny, "3", Value(3)) && is(PortType::kAny, "true", Value(true)) && is(PortType::kAny, "hello", Value("hello")));
    const std::pair<PortType, Value> back[] = {{PortType::kInt, Value(7)}, {PortType::kNumber, Value(2.25)}, {PortType::kString, Value("a b")}, {PortType::kBool, Value(false)},
                                               {PortType::kList, Value(ui::Array{Value(1), Value(2)})}};
    for (const auto& [type, v] : back) CHECK(parse_literal(type, edit_text(v)) == v);
    CHECK(short_text(Value(12)) == "12" && short_text(Value("hi")) == "\"hi\"" && short_text(Value(ui::Array{Value(1), Value(2)})) == "[2]" && short_text(Value()) == "nil");
    CHECK(short_text(Value("a very long line of text\nsecond")) == "\"a very long li~" && edit_text(Value()).empty() && edit_text(Value(0.0005)) == "5.0E-4");
}

void ports() {
    using author::Port;
    const author::Ports print{{{"exec", PortType::kExec}, {"text", PortType::kString}, {"count", PortType::kNumber}}, {{"then", PortType::kExec}}};
    const author::Ports sum{{{"a", PortType::kNumber}}, {{"sum", PortType::kNumber}}}, source{{}, {{"label", PortType::kString}, {"n", PortType::kInt}}};
    const Port then{"then", PortType::kExec};
    CHECK(port_for(then, true, print) == "exec" && port_for(then, true, sum).empty());
    CHECK(port_for({"v", PortType::kNumber}, true, print) == "count" && port_for({"flag", PortType::kBool}, true, print) == "text");
    CHECK(port_for({"count", PortType::kNumber}, false, source) == "n" && port_for({"text", PortType::kString}, false, source) == "label");
    CHECK(port_for({"flags", PortType::kList}, false, source).empty() && !port_for({"v", PortType::kAny}, true, print).empty());
    CHECK(port_for({"v", PortType::kAny}, false, {{{"exec", PortType::kExec}}, {}}).empty());
}

void rows() {
    LitRow r;
    r.set_count(3);
    r.move(-1);
    CHECK(r.row() == 0);
    r.move(1), r.move(1), r.move(1);
    CHECK(r.row() == 2 && r.lit(2) && !r.lit(0));
    r.set_count(10);
    r.set(7);
    CHECK(!r.set_count(10) && r.row() == 7 && r.set_count(4) && r.row() == 0);
    r.set_count(0);
    r.move(1);
    CHECK(r.row() == 0 && !r.lit(0));
}

}  // namespace

int main() {
    history();
    begun();
    drags();
    links();
    copies();
    annotations();
    renames();
    checks();
    palette();
    scripts();
    arrange();
    several_graphs();
    picture();
    comments();
    values();
    ports();
    rows();
    if (failures == 0) std::puts("editor_uidoc_graphs: ok");
    return failures == 0 ? 0 : 1;
}
