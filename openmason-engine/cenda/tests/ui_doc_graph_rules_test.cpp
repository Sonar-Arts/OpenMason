// One focused check per graph validation rule (#291): code, location and severity of each diagnostic.
#include "ui_doc_rig.hpp"

#include <algorithm>

using namespace doc_rig;

static const Doc DOC = screen("t:ui/v", box("root").kids(node("go", "Button").name("go"),
        node("stop", "Button"), label("status", "-"), box("panel")))
        .with_animation(clip("intro", 1, "once"));

static const std::string CODE = R"(local M = {}

---@param n integer
---@return string text
function M.describe(n)
  return "n=" .. n
end

---@async
---@param n number
---@return number
function M.slow(n)
  return n
end
return M
)";

static Doc with_code(const Doc& doc, const std::string& source) {
    return doc.with_code(source);
}

static std::vector<GraphRemark> check_graph(const Value& graph, const Doc& doc = DOC) {
    return validate_graph(graph, doc);
}

// The one diagnostic with {@code code}; fails when there are none or several.
static GraphRemark one(const std::vector<GraphRemark>& all, const std::string& code) {
    std::vector<GraphRemark> d;
    for (const GraphRemark& x : all) {
        if (x.code == code) d.push_back(x);
    }
    CHECK_EQ(1, d.size(), "exactly one " + code + " in " + show(all));
    if (d.size() != 1) return {};
    return d.front();
}

static void at_place(const GraphRemark& d, const std::string& function, const std::string& node, const std::string& port) {
    CHECK_EQ(function, d.function, show(d));
    CHECK_EQ(node, d.node, show(d));
    CHECK_EQ(port, d.port, show(d));
}

static std::vector<GraphRemark> errors(const std::vector<GraphRemark>& all) {
    std::vector<GraphRemark> out;
    for (const GraphRemark& d : all) {
        if (d.is_error()) out.push_back(d);
    }
    return out;
}

// An error at {@code function}/{@code node}.{@code port} with {@code code}, and nothing else is an error.
static void only_error(const std::vector<GraphRemark>& all, const std::string& code, const std::string& function,
                       const std::string& node, const std::string& port) {
    const GraphRemark d = one(all, code);
    at_place(d, function, node, port);
    CHECK_EQ("ERROR", d.severity, show(d));
    CHECK_EQ(std::vector<GraphRemark>{d}, errors(all), "no other errors");
}

static bool has_remark(const std::vector<GraphRemark>& all, const std::string& code, const std::string& function,
                       const std::string& node, const std::string& port) {
    for (const GraphRemark& d : all) {
        if (d.code == code && d.function == function && d.node == node && d.port == port) return true;
    }
    return false;
}

// A click on "go" that runs {@code log}.
static GraphBuilder click_log() {
    return GraphBuilder("g")
        .node("click", "ui:event.click", "target", "go")
        .node("log", "ui:log", "=message", "hi")
        .link("click.then", "log.exec");
}

CASE(a_valid_graph_has_no_diagnostics) {
    const Value g = click_log().build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));
    CHECK(compile_graph(g, DOC).ok());
}

// ── kinds and versions ──────────────────────────────────────────────────

CASE(unknown_kind) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("x", "ui:does.not-exist").build());
    only_error(d, "UNKNOWN_KIND", "", "x", "");
}

CASE(newer_kind_version) {
    const Value newer = click_log().node("future", "ui:log").version(2).link("log.then", "future.exec").build();
    const std::vector<GraphRemark> d = check_graph(newer);
    only_error(d, "NEWER_KIND_VERSION", "", "future", "");
    CHECK(one(d, "NEWER_KIND_VERSION").message.contains("version 2"), show(d));
}

// ── properties ──────────────────────────────────────────────────────────

CASE(invalid_prop_bad_enum_value) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("cmp", "ui:compare", "op", "approx").build());
    only_error(d, "INVALID_PROP", "", "cmp", "");
}

CASE(invalid_prop_bad_identifier) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("evt", "ui:event.custom", "name", "two words").build());
    only_error(d, "INVALID_PROP", "", "evt", "");
}

CASE(invalid_prop_sequence_count_out_of_range) {
    for (int count : {1, 17}) {
        const std::vector<GraphRemark> d = check_graph(click_log().node("seq", "ui:flow.sequence", "count", count)
            .link("log.then", "seq.exec").build());
        only_error(d, "INVALID_PROP", "", "seq", "");
    }
    const Value valid = click_log().node("seq", "ui:flow.sequence", "count", 16)
        .link("log.then", "seq.exec").build();
    CHECK(check_graph(valid).empty(), show(check_graph(valid)));
}

CASE(duplicate_variable_name) {
    const std::vector<GraphRemark> d = check_graph(click_log().var("n", "int", 0).var("n", "number", 0).build());
    only_error(d, "DUPLICATE_NAME", "", "", "");
}

// ── inputs ──────────────────────────────────────────────────────────────

CASE(required_input) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("each", "ui:flow.for-each")
        .link("log.then", "each.exec").build());
    only_error(d, "REQUIRED_INPUT", "", "each", "list");
}

CASE(invalid_literal) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("wait", "ui:flow.wait", "=seconds", "soon")
        .link("log.then", "wait.exec").build());
    only_error(d, "INVALID_LITERAL", "", "wait", "seconds");

    const std::vector<GraphRemark> fraction = check_graph(click_log().node("sum", "ui:math", "type", "int", "=a", 1.5)
        .node("show", "ui:element.set-text", "target", "status")
        .link("log.then", "show.exec").link("sum.result", "show.text").build());
    only_error(fraction, "INVALID_LITERAL", "", "sum", "a");
}

// ── links ───────────────────────────────────────────────────────────────

CASE(broken_link_to_a_port_the_node_lacks) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("other", "ui:log")
        .link("log.then", "other.nope").build());
    CHECK(has_remark(d, "BROKEN_LINK", "", "other", "nope"), show(d));
    CHECK_EQ("ERROR", one(d, "BROKEN_LINK").severity);

    const std::vector<GraphRemark> from = check_graph(click_log().node("other", "ui:log")
        .link("log.gone", "other.exec").build());
    CHECK(has_remark(from, "BROKEN_LINK", "", "log", "gone"), show(from));
}

CASE(a_literal_for_a_port_the_node_lacks_is_only_a_warning) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("other", "ui:screen.close", "=volume", 3)
        .link("log.then", "other.exec").build());
    const GraphRemark w = one(d, "BROKEN_LINK");
    at_place(w, "", "other", "volume");
    CHECK_EQ("WARNING", w.severity);
}

CASE(wrong_direction) {
    const std::vector<GraphRemark> from_input = check_graph(click_log()
        .node("show", "ui:element.set-text", "target", "status", "=text", "x")
        .node("other", "ui:log").link("log.then", "show.exec").link("show.then", "other.exec")
        .link("show.text", "other.message").build());
    only_error(from_input, "WRONG_DIRECTION", "", "show", "text");

    const std::vector<GraphRemark> into_output = check_graph(click_log()
        .node("get", "ui:compare").node("fmt", "ui:format", "template", "x")
        .link("get.result", "fmt.text").build());
    only_error(into_output, "WRONG_DIRECTION", "", "fmt", "text");
}

CASE(type_mismatch_string_into_bool) {
    const std::vector<GraphRemark> d = check_graph(click_log()
        .node("fmt", "ui:format", "template", "hello").node("br", "ui:flow.branch")
        .link("log.then", "br.exec").link("fmt.text", "br.condition").build());
    only_error(d, "TYPE_MISMATCH", "", "br", "condition");
}

CASE(type_mismatch_exec_into_data) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .node("click", "ui:event.click", "target", "go")
        .node("show", "ui:element.set-text", "target", "status")
        .node("log", "ui:log")
        .link("click.then", "log.exec").link("log.then", "show.text").build());
    CHECK(has_remark(d, "TYPE_MISMATCH", "", "show", "text"), show(d));
}

CASE(type_mismatch_number_into_int) {
    const std::vector<GraphRemark> d = check_graph(click_log().var("count", "int", 0)
        .node("half", "ui:math", "op", "div", "=a", 1, "=b", 2)
        .node("set", "ui:variable.set", "variable", "count")
        .link("log.then", "set.exec").link("half.result", "set.value").build());
    only_error(d, "TYPE_MISMATCH", "", "set", "value");
}

CASE(duplicate_link_into_one_data_input) {
    const std::vector<GraphRemark> d = check_graph(click_log()
        .node("a", "ui:format", "template", "a").node("b", "ui:format", "template", "b")
        .node("show", "ui:element.set-text", "target", "status")
        .link("log.then", "show.exec").link("a.text", "show.text").link("b.text", "show.text").build());
    only_error(d, "DUPLICATE_LINK", "", "show", "text");
}

CASE(duplicate_link_from_one_exec_output) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("other", "ui:log")
        .link("click.then", "other.exec").build());
    only_error(d, "DUPLICATE_LINK", "", "click", "then");
}

CASE(two_links_into_one_exec_input_are_a_join) {
    const Value g = GraphBuilder("g")
        .node("a", "ui:event.click", "target", "go").node("b", "ui:event.click", "target", "stop")
        .node("seq", "ui:flow.sequence").node("done", "ui:log")
        .link("a.then", "seq.exec").link("seq.then0", "done.exec").link("seq.then1", "done.exec")
        .link("b.then", "done.exec").build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));
}

// ── references ──────────────────────────────────────────────────────────

CASE(missing_element) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("show", "ui:element.set-text", "target", "nowhere")
        .link("log.then", "show.exec").build());
    only_error(d, "MISSING_ELEMENT", "", "show", "");

    const std::vector<GraphRemark> none = check_graph(click_log().node("show", "ui:element.set-text")
        .link("log.then", "show.exec").build());
    only_error(none, "MISSING_ELEMENT", "", "show", "");
}

CASE(element_paths_join_through_component_instances) {
    const Doc button = component("t:ui/btn", box("croot").kids(label("label", "x")), contract({}));
    const Doc doc = screen("t:ui/inst", box("root").kids(inst("resume", "t:ui/btn", obj())));
    const Value g = GraphBuilder("g")
        .node("click", "ui:event.click", "target", "resume")
        .node("show", "ui:element.set-text", "target", "resume/label", "=text", "go")
        .link("click.then", "show.exec").build();

    const std::vector<GraphRemark> without_source = validate_graph(g, doc);
    only_error(without_source, "MISSING_ELEMENT", "", "show", "");

    Context context;
    context.with_component(button);
    CHECK(validate_graph(g, doc, context).empty(), show(validate_graph(g, doc, context)));
    const std::string lua = compile_graph(g, doc, context).lua;
    CHECK(lua.contains("ui.get(\"resume/label\"):setText(\"go\")"));
}

CASE(unknown_signal) {
    const Doc comp = component("t:ui/knob", box("kroot"),
        contract({}, {}, {signal("changed", {param("value", "int")})}));
    const Doc doc = screen("t:ui/sig", box("root").kids(inst("knob", "t:ui/knob", obj()), box("plain")));
    Context context;
    context.with_component(comp);

    const Value undeclared = GraphBuilder("g").node("on", "ui:event.signal", "target", "knob", "signal", "pressed").build();
    only_error(validate_graph(undeclared, doc, context), "UNKNOWN_SIGNAL", "", "on", "");

    const Value not_an_instance = GraphBuilder("g").node("on", "ui:event.signal", "target", "plain", "signal", "changed").build();
    only_error(validate_graph(not_an_instance, doc, context), "UNKNOWN_SIGNAL", "", "on", "");

    const Value declared = GraphBuilder("g").node("on", "ui:event.signal", "target", "knob", "signal", "changed")
        .node("log", "ui:log").link("on.then", "log.exec").link("on.value", "log.message").build();
    CHECK(validate_graph(declared, doc, context).empty(), show(validate_graph(declared, doc, context)));

    const Value emit_from_screen = click_log().node("emit", "ui:signal.emit", "signal", "changed")
        .link("log.then", "emit.exec").build();
    only_error(check_graph(emit_from_screen), "UNKNOWN_SIGNAL", "", "emit", "");
}

CASE(unknown_variable) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("get", "ui:variable.get", "variable", "missing").build());
    only_error(d, "UNKNOWN_VARIABLE", "", "get", "");
}

CASE(unknown_function) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("call", "ui:function.call", "function", "missing")
        .link("log.then", "call.exec").build());
    CHECK(has_remark(d, "UNKNOWN_FUNCTION", "", "call", ""), show(d));
    CHECK_EQ("ERROR", one(d, "UNKNOWN_FUNCTION").severity);
}

CASE(unknown_lua_function) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("call", "lua:call", "function", "missing").build());
    only_error(d, "UNKNOWN_LUA_FUNCTION", "", "call", "");

    const Doc scripted = with_code(DOC, CODE);
    const std::vector<GraphRemark> known = check_graph(click_log().node("call", "lua:call", "function", "describe", "=n", 3)
        .link("log.then", "call.exec").build(), scripted);
    CHECK(known.empty(), show(known));
}

CASE(unknown_clip) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("play", "ui:anim.play", "clip", "outro")
        .link("log.then", "play.exec").build());
    only_error(d, "UNKNOWN_CLIP", "", "play", "");

    const Value known = click_log().node("play", "ui:anim.play", "clip", "intro")
        .link("log.then", "play.exec").build();
    CHECK(check_graph(known).empty(), show(check_graph(known)));
}

// ── cycles ──────────────────────────────────────────────────────────────

CASE(sync_cycle_pure_data_cycle) {
    const std::vector<GraphRemark> d = check_graph(click_log()
        .node("a", "ui:math").node("b", "ui:math")
        .node("show", "ui:element.set-text", "target", "status")
        .link("log.then", "show.exec").link("a.result", "b.a").link("b.result", "a.a").link("a.result", "show.text")
        .build());
    const GraphRemark c = one(d, "SYNC_CYCLE");
    CHECK_EQ("", c.function);
    const Strings choices = list("a", "b");
    CHECK(std::find(choices.begin(), choices.end(), c.node) != choices.end(), show(c));
}

CASE(sync_cycle_exec_loop_without_a_wait) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("again", "ui:log")
        .link("log.then", "again.exec").link("again.then", "log.exec").build());
    only_error(d, "SYNC_CYCLE", "", "log", "");
}

CASE(an_exec_loop_with_a_wait_is_accepted) {
    const Value g = GraphBuilder("g")
        .node("opened", "ui:event.open")
        .node("tick", "ui:log", "=message", "tick")
        .node("wait", "ui:flow.wait", "=seconds", 1)
        .link("opened.then", "tick.exec").link("tick.then", "wait.exec").link("wait.then", "tick.exec")
        .build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));
    CHECK(compile_graph(g, DOC).ok());
}

// A loop that waits on one way around but not the other still spins (#282 hardening).
CASE(sync_cycle_when_only_one_branch_of_the_loop_waits) {
    const Value g = GraphBuilder("g")
        .node("opened", "ui:event.open")
        .node("check", "ui:flow.branch", "=condition", true)
        .node("wait", "ui:flow.wait", "=seconds", 1)
        .node("tick", "ui:log", "=message", "tick")
        .link("opened.then", "check.exec")
        .link("check.true", "wait.exec").link("wait.then", "tick.exec")
        .link("check.false", "tick.exec")
        .link("tick.then", "check.exec")
        .build();
    const std::vector<GraphRemark> d = check_graph(g);
    const GraphRemark c = one(d, "SYNC_CYCLE");
    CHECK(c.message.contains("check") && c.message.contains("tick"), show(c));
    CHECK(!compile_graph(g, DOC).ok());
}

CASE(a_loop_that_waits_on_every_way_around_is_accepted) {
    const Value g = GraphBuilder("g")
        .node("opened", "ui:event.open")
        .node("check", "ui:flow.branch", "=condition", true)
        .node("wait", "ui:flow.wait", "=seconds", 1)
        .node("pause", "ui:flow.wait", "=seconds", 2)
        .node("tick", "ui:log", "=message", "tick")
        .link("opened.then", "check.exec")
        .link("check.true", "wait.exec").link("wait.then", "tick.exec")
        .link("check.false", "pause.exec").link("pause.then", "tick.exec")
        .link("tick.then", "check.exec")
        .build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));
}

CASE(sync_cycle_recursive_function) {
    const std::vector<GraphRemark> d = check_graph(click_log()
        .function("again", [](GraphBody& f) {
            f.in("exec", "exec").out("then", "exec")
                .node("entry", "ui:function.entry").node("self", "ui:function.call", "function", "again")
                .link("entry.then", "self.exec");
        })
        .build());
    only_error(d, "SYNC_CYCLE", "again", "", "");
}

// ── waits ───────────────────────────────────────────────────────────────

CASE(latent_in_sync_wait_after_update) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .node("frame", "ui:event.update").node("wait", "ui:flow.wait")
        .link("frame.then", "wait.exec").build());
    only_error(d, "LATENT_IN_SYNC", "", "wait", "");

    const std::vector<GraphRemark> close = check_graph(GraphBuilder("g")
        .node("bye", "ui:event.close")
        .node("fade", "ui:anim.tween", "target", "panel", "property", "opacity", "=value", 0)
        .link("bye.then", "fade.exec").build());
    only_error(close, "LATENT_IN_SYNC", "", "fade", "");

    const std::vector<GraphRemark> no_wait = check_graph(GraphBuilder("g")
        .node("bye", "ui:event.close")
        .node("fade", "ui:anim.tween", "target", "panel", "property", "opacity", "=value", 0, "wait", false)
        .link("bye.then", "fade.exec").build());
    CHECK(no_wait.empty(), "a tween that does not wait may run on close");
}

CASE(latent_in_sync_a_latent_function_called_from_update) {
    GraphBuilder g = GraphBuilder("g")
        .node("frame", "ui:event.update").node("call", "ui:function.call", "function", "pause")
        .link("frame.then", "call.exec")
        .function("pause", [](GraphBody& f) {
            f.in("exec", "exec").out("then", "exec")
                .node("entry", "ui:function.entry").node("wait", "ui:flow.wait")
                .node("ret", "ui:function.return")
                .link("entry.then", "wait.exec").link("wait.then", "ret.exec");
        });
    only_error(check_graph(g.build()), "LATENT_IN_SYNC", "", "call", "");
}

CASE(latent_in_sync_a_pure_function_that_waits) {
    const Value g = click_log()
        .function("slowly", [](GraphBody& f) {
            f.in("x", "number").out("y", "number")
                .node("entry", "ui:function.entry")
                .node("slow", "lua:call", "function", "slow", "pure", true)
                .node("ret", "ui:function.return")
                .link("entry.x", "slow.n").link("slow.result", "ret.y");
        })
        .build();
    const Doc scripted = with_code(DOC, CODE);
    const std::vector<GraphRemark> d = check_graph(g, scripted);
    CHECK(has_remark(d, "LATENT_IN_SYNC", "slowly", "slow", ""), "the async call cannot be pure: " + show(d));
    CHECK(has_remark(d, "LATENT_IN_SYNC", "slowly", "", ""), "the pure function may not wait: " + show(d));
    const std::vector<GraphRemark> error_list = errors(d);
    CHECK(std::all_of(error_list.begin(), error_list.end(),
                      [](const GraphRemark& x) { return x.code == "LATENT_IN_SYNC"; }), show(d));
}

CASE(latent_in_sync_a_wait_in_a_pure_function_body) {
    const Value g = click_log()
        .function("f", [](GraphBody& f) {
            f.in("x", "number").out("y", "number")
                .node("entry", "ui:function.entry").node("wait", "ui:flow.wait").node("ret", "ui:function.return")
                .link("entry.x", "ret.y");
        })
        .build();
    const std::vector<GraphRemark> d = check_graph(g);
    CHECK(has_remark(d, "LATENT_IN_SYNC", "f", "", ""), show(d));
    CHECK(has_remark(d, "FUNCTION_SHAPE", "f", "wait", ""), "a pure function runs no statements: " + show(d));
}

// ── scope and reachability ──────────────────────────────────────────────

CASE(out_of_scope_reading_an_action_result_from_another_event) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .node("ping", "ui:event.click", "target", "go")
        .node("call", "ui:action.invoke", "action", "test:net.ping")
        .node("later", "ui:event.click", "target", "stop")
        .node("show", "ui:element.set-text", "target", "status")
        .link("ping.then", "call.exec").link("later.then", "show.exec").link("call.error", "show.text")
        .build());
    only_error(d, "OUT_OF_SCOPE", "", "show", "text");
}

static Value reads_another_event_through_a_pure_node() {
    return GraphBuilder("g")
        .node("ping", "ui:event.click", "target", "go")
        .node("other", "ui:event.click", "target", "stop")
        .node("fmt", "ui:format", "template", "at {x}")
        .node("show", "ui:element.set-text", "target", "status")
        .link("other.then", "show.exec").link("ping.x", "fmt.x").link("fmt.text", "show.text")
        .build();
}

CASE(out_of_scope_through_a_pure_node) {
    const std::vector<GraphRemark> d = check_graph(reads_another_event_through_a_pure_node());
    const GraphRemark e = one(d, "OUT_OF_SCOPE");
    CHECK_EQ("show", e.node, "reported at the statement that reads: " + show(e));
    CHECK_EQ(std::vector<GraphRemark>{e}, errors(d));
}

CASE(out_of_scope_through_a_pure_node_names_a_port_of_the_reported_node) {
    const GraphRemark e = one(check_graph(reads_another_event_through_a_pure_node()), "OUT_OF_SCOPE");
    CHECK_EQ("text", e.port, show(e));
}

CASE(out_of_scope_reading_a_value_before_its_statement_runs) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .node("ping", "ui:event.click", "target", "go")
        .node("show", "ui:element.set-text", "target", "status")
        .node("call", "ui:action.invoke", "action", "test:net.ping")
        .link("ping.then", "show.exec").link("show.then", "call.exec").link("call.error", "show.text")
        .build());
    only_error(d, "OUT_OF_SCOPE", "", "show", "text");
}

CASE(out_of_scope_reading_a_value_from_the_other_branch_arm) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .node("ping", "ui:event.click", "target", "go")
        .node("br", "ui:flow.branch")
        .node("call", "ui:action.invoke", "action", "test:net.ping")
        .node("show", "ui:element.set-text", "target", "status")
        .link("ping.then", "br.exec").link("br.true", "call.exec").link("br.false", "show.exec")
        .link("call.error", "show.text")
        .build());
    only_error(d, "OUT_OF_SCOPE", "", "show", "text");
}

CASE(reading_a_value_after_its_statement_on_every_path_is_fine) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .node("ping", "ui:event.click", "target", "go")
        .node("call", "ui:action.invoke", "action", "test:net.ping")
        .node("br", "ui:flow.branch")
        .node("a", "ui:element.set-text", "target", "status")
        .node("b", "ui:log")
        .node("show", "ui:element.set-text", "target", "status")
        .link("ping.then", "call.exec").link("call.then", "br.exec").link("br.true", "a.exec")
        .link("br.false", "b.exec").link("a.then", "show.exec").link("b.then", "show.exec")
        .link("call.error", "show.text")
        .build());
    CHECK(errors(d).empty(), "call runs before the join on both arms");
}

CASE(a_multi_exit_return_must_name_its_output) {
    const std::vector<GraphRemark> d = check_graph(GraphBuilder("g")
        .function("f", [](GraphBody& f) {
            f.in("exec", "exec").out("yes", "exec").out("no", "exec")
                .node("entry", "ui:function.entry").node("ret", "ui:function.return")
                .link("entry.then", "ret.exec");
        })
        .build());
    only_error(d, "INVALID_PROP", "f", "ret", "");
}

CASE(unreachable_is_a_warning_and_the_graph_still_compiles) {
    const Value g = click_log().node("orphan", "ui:log", "=message", "orphaned words").build();
    const std::vector<GraphRemark> d = check_graph(g);
    const GraphRemark w = one(d, "UNREACHABLE");
    at_place(w, "", "orphan", "");
    CHECK_EQ("WARNING", w.severity);
    const CompiledGraph c = compile_graph(g, DOC);
    CHECK(c.ok(), show(c.remarks));
    CHECK(!c.lua.contains("orphaned words"), "an unreachable node is not compiled");
}

// ── function shapes ─────────────────────────────────────────────────────

CASE(function_shape_no_entry) {
    const std::vector<GraphRemark> d = check_graph(click_log()
        .function("f", [](GraphBody& f) {
            f.in("x", "number").out("y", "number").node("ret", "ui:function.return", "=y", 1);
        })
        .build());
    only_error(d, "FUNCTION_SHAPE", "f", "", "");
}

CASE(function_shape_two_returns_in_a_pure_function) {
    const std::vector<GraphRemark> d = check_graph(click_log()
        .function("f", [](GraphBody& f) {
            f.in("x", "number").out("y", "number")
                .node("entry", "ui:function.entry")
                .node("r1", "ui:function.return").node("r2", "ui:function.return")
                .link("entry.x", "r1.y").link("entry.x", "r2.y");
        })
        .build());
    only_error(d, "FUNCTION_SHAPE", "f", "", "");
}

CASE(function_shape_entry_in_the_event_graph) {
    const std::vector<GraphRemark> d = check_graph(click_log().node("entry", "ui:function.entry").build());
    only_error(d, "FUNCTION_SHAPE", "", "entry", "");
}

CASE(an_exec_function_may_have_several_returns) {
    const Value g = click_log()
        .node("call", "ui:function.call", "function", "pick", "=n", 3).link("log.then", "call.exec")
        .function("pick", [](GraphBody& f) {
            f.in("exec", "exec").in("n", "int").out("high", "exec").out("low", "exec")
                .node("entry", "ui:function.entry").node("cmp", "ui:compare", "op", "gt", "=b", 2)
                .node("br", "ui:flow.branch")
                .node("hi", "ui:function.return", "output", "high").node("lo", "ui:function.return", "output", "low")
                .link("entry.then", "br.exec").link("entry.n", "cmp.a").link("cmp.result", "br.condition")
                .link("br.true", "hi.exec").link("br.false", "lo.exec");
        })
        .build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));

    const Value bad_exit = click_log()
        .function("pick", [](GraphBody& f) {
            f.in("exec", "exec").out("high", "exec").out("low", "exec")
                .node("entry", "ui:function.entry").node("ret", "ui:function.return", "output", "middle")
                .link("entry.then", "ret.exec");
        })
        .build();
    only_error(check_graph(bad_exit), "INVALID_PROP", "pick", "ret", "");
}

// ── implicit conversions ────────────────────────────────────────────────

CASE(an_int_feeds_a_number_input_directly) {
    const Value g = click_log().var("count", "int", 2).var("ratio", "number", 0)
        .node("get", "ui:variable.get", "variable", "count")
        .node("half", "ui:math", "op", "div", "=b", 2)
        .node("set", "ui:variable.set", "variable", "ratio")
        .link("log.then", "set.exec").link("get.value", "half.a").link("half.result", "set.value")
        .build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));
    const std::string lua = compile_graph(g, DOC).lua;
    CHECK(lua.contains("local t_half_result = t_get_value / 2"), lua);
    CHECK(!lua.contains("text("), "no conversion between int and number: " + lua);
}

CASE(an_int_reaches_a_text_input_through_the_text_helper) {
    const Value g = click_log().var("count", "int", 2)
        .node("get", "ui:variable.get", "variable", "count")
        .node("show", "ui:element.set-text", "target", "status")
        .link("log.then", "show.exec").link("get.value", "show.text")
        .build();
    CHECK(check_graph(g).empty(), show(check_graph(g)));
    const std::string lua = compile_graph(g, DOC).lua;
    CHECK(lua.contains("local function text(v)"), "the helper is emitted once used: " + lua);
    CHECK(lua.contains("ui.get(\"status\"):setText(text(t_get_value))"), lua);
}

CASE(strings_reach_text_inputs_without_the_helper) {
    const Value g = click_log()
        .node("show", "ui:element.set-text", "target", "status", "=text", "plain")
        .link("log.then", "show.exec").build();
    const std::string lua = compile_graph(g, DOC).lua;
    CHECK(!lua.contains("text("), lua);
}

CASE(diagnostics_sort_errors_first) {
    const Value g = click_log().node("orphan", "ui:log").node("x", "ui:nope").build();
    const CompiledGraph c = compile_graph(g, DOC);
    CHECK(!c.ok());
    CHECK_EQ("ERROR", c.remarks.front().severity, show(c.remarks));
    CHECK_EQ("WARNING", c.remarks.back().severity, show(c.remarks));
    CHECK_EQ("x", c.remarks.front().node);
}
