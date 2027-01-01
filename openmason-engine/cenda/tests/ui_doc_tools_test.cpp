// The rig itself: one small case for each of its tools, so that a failure elsewhere is about what is tested there.
#include "ui_doc_script_samples.hpp"

#include <algorithm>

using namespace doc_rig;

static Doc two_boxes() {
    return screen("t:ui/drag", box("root").style("width", 400).style("height", 300).style("flex-direction", "row")
                                   .kids(box("from").prop("draggable", true).style("width", 50).style("height", 50), box("to").style("width", 50).style("height", 50)));
}

CASE(drags) {
    Strings ends;
    InputRig r(two_boxes());
    r.el("from").on("DRAG_START", [](Event& e) { e.set_payload("stack"); });
    r.el("to").on("DRAG_OVER", [](Event& e) { e.accept_drop(); });
    r.el("from").on("DRAG_END", [&](Event& e) { ends.push_back(e.drag.outcome() + ":" + e.drag.cancel_reason()); });
    CHECK(!r.ui.drag());
    r.ui.pointer_down(r.cx("from"), r.cy("from"));
    r.ui.pointer_move(r.cx("to"), r.cy("to"));
    const Drag d = r.ui.drag();
    CHECK(d.is_live() && d.is_current());
    CHECK_EQ("stack", d.payload());
    CHECK_EQ("MOUSE", d.device());
    CHECK_EQ(r.el("from"), d.source());
    CHECK_EQ(r.el("to"), d.acceptor());
    r.ui.pointer_up(r.cx("to"), r.cy("to"));
    CHECK_EQ(r.el("to"), d.drop_target());
    const Drag second = r.ui.start_drag(r.el("from"), "again", "GAMEPAD");
    r.ui.cancel_drag("PROGRAM");
    CHECK_EQ("PROGRAM", second.cancel_reason());
    CHECK(second.id > d.id);
    CHECK_EQ(list("DROPPED:null", "CANCELLED:PROGRAM"), ends);
}

CASE(text_fields) {
    InputRig r(screen("t:ui/form", box("root").kids(node("name", "TextField").prop("pattern", "[a-zé]+").style("width", 200).style("height", 30))));
    const TextField f = r.ui.text_field(r.el("name"));
    CHECK(!f.focused());
    r.click("name");
    CHECK(f.focused() && f.caret_visible());
    CHECK(r.ui.type("abé"));
    CHECK(r.ui.type_code_point('c'));
    CHECK_EQ("abéc", f.text());
    CHECK_EQ(4, f.caret());
    f.select(1, 3);
    CHECK_EQ("bé", f.selected_text());
    CHECK(r.press(KEY_C, MOD_CONTROL));
    CHECK_EQ("bé", r.ui.clipboard());
    r.ui.clipboard() = "x1";
    CHECK(r.press(KEY_V, MOD_CONTROL));
    CHECK_EQ("ax1c", r.el("name").text());
    CHECK(r.el("name").has_state("invalid"), "the digit does not fit the pattern");
    CHECK(r.ui.composition("START", "", 0));
    r.ui.composition("UPDATE", "zz", 1);
    CHECK_EQ("ax1zzc", f.display_text());
    CHECK_EQ(4, f.display_caret());
    CHECK_THROWS(std::invalid_argument, r.ui.composition("MIDDLE", "", 0));
}

CASE(popups_and_tooltips) {
    Strings reasons;
    InputRig r(screen("t:ui/popup", box("root").style("width", 400).style("height", 300).kids(
        node("opener", "Button").prop("tooltip", "Open").style("width", 60).style("height", 30),
        box("menu").style("position", "absolute").style("top", 100).kids(node("item", "Button").style("width", 60).style("height", 30)))));
    r.ui.open_popup(r.el("menu"), r.el("opener"), [&](std::string reason) { reasons.push_back(reason); });
    CHECK(r.ui.is_open(r.el("menu")));
    r.click("opener");
    CHECK_EQ(list("OUTSIDE_POINTER"), reasons);
    CHECK(!r.ui.is_open(r.el("menu")));
    r.ui.input_settings({.tooltip_delay = 0});
    CHECK_NULL(r.ui.tooltip());
    r.ui.pointer_leave();
    r.ui.pointer_move(r.cx("opener"), r.cy("opener"));
    r.ui.tick(0.1);
    CHECK_NOT_NULL(r.ui.tooltip());
    CHECK_EQ("Open", r.ui.tooltip()->text);
    CHECK_EQ(r.el("opener"), r.ui.tooltip()->target);
    r.ui.action_map(obj("ui.next", arr("key:87")));
    CHECK(r.press(87));
    CHECK_EQ("opener", r.focus_key());
    CHECK(r.ui.gamepad(PAD_DPAD_DOWN, true));
    CHECK_EQ("GAMEPAD", r.ui.last_device());
}

CASE(animations) {
    Lines clip_lines, tween_lines;
    Ui ui = run(screen("t:ui/anim", box("root").kids(box("panel").style("opacity", 1))));
    const double played = ui.play(with_events(clip("c", 1, "once", track("panel", "style:translate-x", key(0, 0), key(1, 100))), {{0.5, "mid"}}), {.speed = 2}, &clip_lines);
    const int owner = ui.new_owner();
    ui.tween("panel", obj("opacity", 0), 1, "linear", {.owner = owner}, &tween_lines);
    frame(ui, 0.25);
    CHECK_NEAR(50, num(ui, "panel", "translate-x"), 1e-6);
    CHECK_NEAR(0.75, num(ui, "panel", "opacity"), 1e-6);
    CHECK(ui.is_running(played));
    CHECK_NEAR(0.5, ui.elapsed(played), 1e-6);
    CHECK_EQ(2, ui.active());
    ui.clear_animations(owner);
    frame(ui, 0.25);
    CHECK_EQ(list("event:mid", "done"), clip_lines);
    CHECK(tween_lines.empty(), "cleared without a word");
    ui.release("panel", "translate-x");
    frame(ui, 0);
    CHECK_NULL(shown(ui, "panel", "translate-x"));
    ui.clock_define("battle");
    ui.clock_set("battle", 3);
    CHECK_EQ(3, ui.clock("battle"));
    CHECK_NEAR(0.5, ui.clock(), 1e-9);
}

CASE(state_machines) {
    Lines lines;
    Ui ui(screen("t:ui/machine", box("root").kids(box("panel")))
              .with_animation(clip("closed", 0.1, "once", track("panel", "style:opacity", key(0, 0))))
              .with_animation(clip("open_in", 0.4, "once", track("panel", "style:opacity", key(0, 0), key(0.4, 1))))
              .with_state_machine(machine("door", "manual", "", "closed", {state("closed", "closed"), state("open")}, {change("*", "open", "open_in")})));
    frame(ui, 0);
    CHECK_EQ("closed", ui.machine_state("", "door"));
    CHECK_EQ(0, num(ui, "panel", "opacity"));
    CHECK(ui.machine_set("", "door", "open", &lines) != 0);
    frame(ui, 0.2);
    CHECK_NEAR(0.5, num(ui, "panel", "opacity"), 1e-6);
    frame(ui, 0.2);
    CHECK_EQ(list("done"), lines);
    CHECK_EQ("", ui.machine_state("", "window"));
}

CASE(host_data_and_actions) {
    Host host;
    Host::Root& session = host.cell("session", type_object("online", "bool", "user", "string?"), obj("online", false, "user", "Ann"), {.contract = "t:session"});
    Host::Root& inventory = host.cell("inventory", type_list(type_object("id", "string", "name", "string"), "id"), arr(obj("id", "a", "name", "Stone")), {.contract = "t:session"});
    host.converter("display_if", "string", [](const Value& v) -> Value { return v.is_true() ? "flex" : "none"; });
    double token = 0;
    host.action("t:session.join", type_object("who", "string"), [&](const Call& c) -> std::optional<Value> {
        CHECK_EQ("Ann", get(c.args, "who"));
        token = c.token;
        return std::nullopt;
    }, {.contract = "t:session", .cancellable = true});
    const Doc doc = declare(screen("t:ui/host", box("root").data("session").kids(label("user", "?").bind("prop:text", ".user"),
                                box("lamp").bind("style:display", ".online", "to-target", "display_if"),
                                node("list", "ListView").bind("prop:items", "inventory").kids(label("row", "?").bind("prop:text", ".name")))),
                            list("ui-data"), list("t:session@1")).with_code(R"(
        function on_open(ui)
          ui.async(function()
            local call = ui.action("t:session.join", { who = "Ann" })
            local result, err = ui.await(call)
            ui.log(tostring(result) .. " " .. tostring(err))
          end)
        end
    )");
    ScriptRig rig(doc, fixed_text(), &host);
    CHECK_EQ("Ann", rig.text("user"));
    CHECK_EQ("none", rig.el("lamp").style("display"));
    session.set_path(".online", true);
    session.set_path(".user", "Bob");
    rig.layout();
    CHECK_EQ("Bob", rig.text("user"));
    CHECK_EQ("flex", rig.el("lamp").style("display"));
    CHECK_EQ("ACTIVE", status(rig.ui, "user", "prop:text")->state);
    session.fail("gone");
    CHECK_EQ("FAILED", status(rig.ui, "user", "prop:text")->state);

    const List rows = *list_of(rig.ui, "list");
    const Element stone = rows.rows().at(0);
    inventory.insert(0, obj("id", "b", "name", "Dirt"));
    inventory.update(obj("id", "a", "name", "Marble"));
    CHECK_EQ(2, rows.rows().size());
    CHECK_EQ(stone, rows.rows().at(1), "the row follows its item");
    CHECK_EQ("Marble", stone.text());
    rows.select(1);
    CHECK_EQ("a", get(rows.selected_item(), "id"));
    inventory.set_all(arr(obj("id", "a", "name", "Marble"), obj("id", "c", "name", "Log")));
    CHECK_EQ(stone, rows.rows().at(0));
    inventory.remove("c");
    CHECK_EQ(1, rows.items().size());

    CHECK_EQ(1, host.calls.size());
    host.complete(token, "welcome");
    rig.frame(0.1);
    CHECK_EQ(1, rig.log().size(), show(rig.log()));
    CHECK(!rig.log().empty() && rig.log()[0].starts_with("welcome"), show(rig.log()));
    CHECK_THROWS(std::logic_error, host.complete(token));
}

CASE(epochs_cancel_what_is_pending) {
    Host host;
    host.action("t:net.ping", type_object(), [](const Call&) -> std::optional<Value> { return std::nullopt; }, {.contract = "t:net", .cancellable = true});
    ScriptRig rig(declare(screen("t:ui/epoch", box("root")), {}, list("t:net@1")).with_code("function on_open(ui) ui.async(function() ui.await(ui.action('t:net.ping')) end) end"), fixed_text(), &host);
    CHECK_EQ(1, host.calls.size(), show(rig.diagnostics()));
    host.advance_epoch("left the world");
    CHECK_EQ(1, host.cancelled.size());
}

CASE(graphs) {
    const Value graph = GraphBuilder("g").var("clicks", "int", 0).node("click", "ui:event.click", "target", "go").node("count", "ui:variable.increment", "variable", "clicks")
                            .link("click.then", "count.exec").build();
    const Doc doc = screen("t:ui/graph", box("root").kids(node("go", "Button").name("go").style("width", 40).style("height", 20))).with_graph(graph);
    ScriptRig rig(doc, fixed_text(), nullptr, {.graph_debug = true});
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
    rig.click("go");
    const Value debug = rig.ui.call("graph_debug");
    CHECK_EQ(1, item(get(get(debug, "hits"), "g#count"), 1), show(debug));
    CHECK(validate_graph(graph, doc).empty());
    CHECK(compile_graph(graph, doc).lua.contains("v_clicks"));
    const CompiledGraph lost = compile_graph(graph, screen("t:ui/empty", box("root")));
    CHECK(!lost.ok());
    CHECK_EQ("MISSING_ELEMENT", lost.remarks.at(0).code, show(lost.remarks));
}

CASE(pictures) {
    Raster p(screen("t:ui/picture", box("root").kids(box("red").style("width", 10).style("height", 10).style("background-color", "#FF0000"), label("text", "Hi").style("color", "#FFFFFF"))),
             Context(), 64, 48);
    p.render();
    CHECK_EQ(0xFFFF0000u, p.color(5, 5));
    CHECK_EQ(0xFF000000u, p.color(40, 40));
    CHECK(p.ui.el("text").rect().width > 0, "the house font measures it");
    const std::vector<std::uint32_t> all = p.pixels();
    CHECK(std::ranges::count(all, 0xFFFF0000u) == 100);
    CHECK(std::ranges::any_of(all, [](std::uint32_t c) { return (c & 0xFF) > 0x80; }), "the text shows");
    p.render(2);
    CHECK_EQ(0xFFFF0000u, p.color(19, 19));
}

CASE(samples_and_format) {
    const Doc pause = pause_menu();
    CHECK_EQ(PAUSE_ID, pause.id());
    Ui ui = run(pause, Context().with_component(stone_button()).with_sheet(THEME_ID, sheet("stone")));
    CHECK_EQ("Resume Game", ui.el("resume/label").text());
    CHECK(!validate(screen("t:ui/x", box("root").kids(node("f", "TextField")))).empty(), "ui-input is not declared");
    CHECK_EQ(list(), validate(screen("t:ui/x", box("root").kids(node("f", "TextField"))).with_features(list("ui-input"))));
    CHECK_THROWS(std::invalid_argument, Doc::read("no archive"));
}

CASE(languages) {
    Ui ui(screen("t:ui/l10n", box("root").kids(node("n", "Label").prop("textKey", "ui.items").prop("textArgs", obj("count", 3)))),
          Context().with_catalog("en", obj("ui.items", "{count, plural, one {# item} other {# items}}")).with_catalog("de", obj("ui.items", "{count} Dinge")));
    CHECK_EQ("3 items", ui.label_text(ui.find("n")));
    ui.locale("de");
    CHECK_EQ("3 Dinge", ui.label_text(ui.find("n")));
}

CASE(edits_and_invocations) {
    Host host;
    const Value type = type_object("name", "string");
    Array saves;
    Host::Root& settings = host.cell("settings", type, obj("name", "Steve"), {.contract = "t:settings", .commit = "t:settings.apply",
        .validator = [](const std::string& path, const Value& v, const Value&) { return path == "settings.name" && text(v) == " " ? "a name is needed" : ""; }});
    host.action("t:settings.apply", type_object("value", type), [&](const Call& c) -> std::optional<Value> {
        saves.push_back(get(c.args, "value"));
        settings.set(get(c.args, "value"));
        return Value();
    }, {.contract = "t:settings"});
    host.action("t:settings.slow", type_object(), [](const Call&) -> std::optional<Value> { return std::nullopt; }, {.contract = "t:settings", .cancellable = true});
    Ui ui = run(declare(screen("t:ui/edit", box("root").data("settings").kids(label("name", "?").bind("prop:text", ".name", "two-way"))), list("ui-data"), list("t:settings@1")));
    host.bind(ui);
    CHECK_EQ(1, settings.subscriber_count());
    CHECK(watch_count(ui) > 0);
    const Element name = ui.find("name");
    CHECK_EQ("Steve", name.text());
    name.set_prop("text", " ");
    CHECK(name.has_state("invalid"));
    CHECK(!is_dirty(ui));
    name.set_prop("text", "Alex");
    CHECK(is_dirty(ui) && saves.empty());
    CHECK_EQ(list("SUCCEEDED"), apply_edits(ui));
    CHECK_EQ(1, saves.size());
    name.set_prop("text", "Bob");
    revert_edits(ui);
    CHECK_EQ("Alex", name.text());
    const auto call = invoke(ui, "t:settings.slow", {}, "name", "SCRIPT");
    CHECK_EQ("PENDING", call->state);
    host.complete(host.calls.back().token, 5);
    CHECK_EQ("SUCCEEDED", call->state);
    CHECK_EQ(5, call->result);
    CHECK_THROWS(std::invalid_argument, invoke(ui, "t:settings.apply", obj("value", 3)));
}

CASE(what_a_host_draws) {
    Strings asked;
    Context c = Context().with_drawer([&](const Drawing& d) {
        asked.push_back((d.prepare ? "prepare:" : "draw:") + d.element.key());
        if (d.kind == "widget") {
            if (!d.prepare) d.fill(d.rect, 0xFF0000FF), d.draw_provider();
            return d.name == "t:Slot";
        }
        if (!d.prepare) d.fill({d.rect.x, d.rect.y, 4, 4}, 0xFF00FF00);
        return d.name == "rec";
    });
    c.widgets = arr(obj("type", "t:Slot", "version", 1, "properties", arr(obj("name", "provider", "type", "string"))));
    c.provider_widgets = list("t:Slot");
    c.with_image("t:checker", 4, 4, [](int x, int y) { return (x + y) % 2 == 0 ? 0xFFFFFFFFu : 0xFF000000u; });
    c.with_font("t:mono", "fonts/JetBrainsMono-Regular.ttf");
    Raster p(screen("t:ui/draw", box("root").style("align-items", "flex-start").kids(node("rec", "DrawProvider").prop("provider", "rec").style("width", 10).style("height", 10),
                 node("slot", "t:Slot").prop("provider", "rec").style("width", 10).style("height", 10), node("picture", "Image").prop("source", "t:checker"),
                 label("i", "iiii").style("font", "t:mono"), label("w", "WWWW").style("font", "t:mono"))), c, 100, 100);
    p.layout();
    p.prepare();
    CHECK_EQ(list("prepare:rec", "prepare:slot"), asked);
    asked.clear();
    p.paint();
    CHECK_EQ(list("draw:rec", "draw:slot", "draw:slot"), asked);
    CHECK_EQ(0xFF00FF00u, p.color(1, 1));
    CHECK_EQ(0xFF0000FFu, p.color(8, 18));
    CHECK_EQ(0xFFFFFFFFu, p.color(0, 20));
    CHECK_EQ(0xFF000000u, p.color(1, 20));
    CHECK_NEAR(p.ui.el("i").rect().width, p.ui.el("w").rect().width, 0.5);
}

CASE(archives_and_refusals) {
    const Doc doc = screen("t:ui/a", box("root").kids(label("l", "x"))).with_embedded("t:s/u", "script", "return {}", "assets/scripts/u.lua");
    const std::string bytes = write_omui(doc);
    auto entries = unzip(bytes);
    CHECK_EQ("return {}", entries.at("assets/scripts/u.lua"));
    CHECK_EQ(bytes, zip(entries));
    CHECK_EQ("t:ui/a", read_omui(bytes).doc.id());
    entries["document.json"] = "{";
    CHECK(refusal([&] { read_omui(zip(entries)); }).has("MALFORMED_JSON"));
    CHECK(refusal([&] { read_omui(plain_zip({{"manifest.json", entries.at("manifest.json")}, {"../evil.json", "x"}})); }).has("UNSAFE_ENTRY_PATH"));
    CHECK(refusal([&] { read_omui(bytes, archive_limits(1, 1 << 20, 1 << 20, 1 << 20, 100, 10, 100)); }).has("LIMIT_EXCEEDED"));
    CHECK_EQ("{\n  \"a\": {\n    \"b\": 2\n  }\n}\n", json_bytes(without_field(with_field(json(R"({"a": {}, "d": 1})"), "a.b", 2), "d")));
    const Value sbui = export_sbui(doc);
    CHECK_EQ("t:ui/a", get(get(sbui, "manifest"), "assetId"));
    CHECK_EQ("embedded", get(dependency(get(sbui, "manifest"), "t:s/u"), "mode"));
    const OpenedSbui again = read_sbui(write_sbui(sbui));
    CHECK_EQ(bytes, write_omui(Doc::from(get(again.archive, "source"))));
    CHECK(import_editable(again.archive).editor.size() == 1);
    CHECK_EQ("t:ui/a", import_portable(again.archive).doc.id());
    CHECK_EQ(list("ui-text"), used_features(screen("t:ui/a", box("root").kids(label("l", "x").prop("rich", true)))));
}

CASE(script_samples) {
    PingHost h;
    ScriptRig rig(declared(screen("t:ui/s", root(inst("c", "t:ui/counter"), button("go"), label("out", "").name("out")))).with_code(R"(
        function on_open(ui)
          ui.get("c"):on("changed", function(args) ui.q("#out"):setText("changed " .. args.value) end)
          ui.q("#go"):on("click", function() local r = ui.await(ui.action("test:net.ping", { n = 1 })) ui.q("#out"):setText("pong " .. r.pong) end)
        end
    )"), fixed_text().with_component(counter_component()), &h.host);
    CHECK_EQ(list("main.lua", "counter.lua@c"), rig.modules());
    rig.click("c/plus");
    CHECK_EQ("changed 1", rig.text("out"));
    rig.click("go");
    CHECK_EQ(1, rig.pending());
    h.complete(0, 41);
    rig.frame(0.016);
    CHECK_EQ("pong 41", rig.text("out"));
    rig.close_scripts();
    CHECK(rig.is_closed());
}

DATA_CASE(heavy_cases_run_on_request) {
    Ui ui = run(screen("t:ui/heavy", box("root")));
    CHECK_EQ("root", ui.root().key());
}
