// Declarative host-data bindings, their diagnostics and lifetime, and two-way settings edits through a real text field.
#include "ui_doc_rig.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

using namespace doc_rig;

static Doc with_data(const Doc& doc, const Strings& apis = {}) {
    return declare(doc, list("ui-data", "ui-input", "ui-l10n"), apis);
}

static std::string display(Ui& ui, const std::string& key) {
    ui.resolve_styles();
    return ui.find(key).keyword("display", "flex");
}

// --- pauseOnlineStateFollowsNotifications ---
CASE(pause_online_state_follows_notifications) {
    Context context = fixed_text().with_component(stone_button());
    Host host;
    Host::Root& session = host.cell("session", type_object("online", "bool"), obj("online", false), {.contract = "stonebreak:session"});
    host.converter("display_if", "string", [](const Value& v) -> Value { return v.is_true() ? "flex" : "none"; });
    Ui ui(pause_menu(), context);
    host.bind(ui);

    CHECK_EQ("none", display(ui, "resync"), "offline: the resync button collapses");
    session.set(obj("online", true));
    CHECK_EQ("flex", display(ui, "resync"), "a notification, not a poll, shows it");
    CHECK_EQ("ACTIVE", status(ui, "resync", "style:display")->state);
    CHECK_EQ("Resync", ui.find("resync/label").text("text"), "static component params still bind");
    CHECK_EQ(1, session.subscriber_count());
    ui.close();
    CHECK_EQ(0, session.subscriber_count(), "closing the binder releases the host subscription");
}

// --- furnaceProgressBindsWidthAndLocalizedText ---
CASE(furnace_progress_binds_width_and_localized_text) {
    const Doc doc = with_data(
        screen("t:ui/furnace", box("root").data("furnace").kids(
            box("bar").bind("style:width", ".progress", "to-target", "percent"),
            label("pct", "").prop("textKey", "furnace.progress").bind("prop:textArgs", "."))),
        list("stonebreak:furnace@1"));
    Context context = fixed_text().with_catalog("en", obj("furnace.progress", "Smelting {progress, number, percent}"));
    Host host;
    Host::Root& furnace = host.cell("furnace", type_object("progress", "number", "lit", "bool"),
                                    obj("progress", 0, "lit", false), {.contract = "stonebreak:furnace"});
    host.converter("percent", "string", [](const Value& v) -> Value {
        return std::to_string(std::lround(number(v) * 100)) + "%";
    });
    Ui ui(doc, context);
    host.bind(ui);

    furnace.set(obj("progress", 0.25, "lit", true));  // from the server thread's side
    ui.resolve_styles();
    CHECK_EQ("25%", ui.find("bar").style("width"));
    CHECK_EQ("Smelting 25%", ui.label_text(ui.find("pct")));
    furnace.set(obj("progress", 0.5, "lit", true));
    CHECK_EQ("Smelting 50%", ui.label_text(ui.find("pct")));
    CHECK(ui.diagnostics().empty(), show(ui.diagnostics()));
}

// --- relativePathsResolveAgainstTheNearestSource ---
CASE(relative_paths_resolve_against_the_nearest_source) {
    const Doc doc = with_data(
        screen("t:ui/x", box("root").data("world").kids(
            box("player").data(".player").kids(label("name", "?").bind("prop:text", ".name")),
            label("seed", "?").bind("prop:text", ".seedText"),
            label("abs", "?").bind("prop:text", "world.player.name"))),
        list("t:world@1"));
    Host host;
    Host::Root& world = host.cell("world", "any", obj("seedText", "42", "player", obj("name", "Steve")), {.contract = "t:world"});
    Ui ui(doc);
    host.bind(ui);

    CHECK_EQ("Steve", ui.find("name").text("text"));
    CHECK_EQ("42", ui.find("seed").text("text"));
    CHECK_EQ("Steve", ui.find("abs").text("text"));
    world.set(obj("seedText", "7", "player", obj("name", "Alex")));
    CHECK_EQ("Alex", ui.find("name").text("text"));
    CHECK_EQ("Alex", ui.find("abs").text("text"));
}

// --- instanceParamBindingsFeedTheComponentAndSlotsKeepTheirAuthorsSource ---
CASE(instance_param_bindings_feed_the_component_and_slots_keep_their_authors_source) {
    const Doc button = component("t:ui/button", box("frame").kids(
        label("label", "?").bind("prop:text", ".label"), box("slot_host")),
        contract({param("label", "string", "Button")}, {slot("icon", "slot_host")}));
    const Doc doc = with_data(
        screen("t:ui/x", box("root").data("session").kids(
            inst("b", "t:ui/button", obj(), {}, {{"icon", {label("slotted", "?").bind("prop:text", ".user")}}})
                .bind("prop:label", ".user"))),
        list("stonebreak:session@1"));
    Host host;
    Host::Root& s = host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    Context context;
    context.with_component(button);
    Ui ui(doc, context);
    host.bind(ui);

    CHECK_EQ("Steve", ui.find("b/label").text("text"), "param bound live into the component");
    CHECK_EQ("Steve", ui.find("slotted").text("text"), "slot content reads its author's source");
    s.set(obj("user", "Alex"));
    CHECK_EQ("Alex", ui.find("b/label").text("text"));
    CHECK_EQ("Alex", ui.find("slotted").text("text"));
}

// --- nonReadyStatesFallBackToTheAuthoredValue ---
CASE(non_ready_states_fall_back_to_the_authored_value) {
    const Doc doc = with_data(
        screen("t:ui/x", box("root").kids(
            label("name", "unknown").bind("prop:text", "session.name"),
            label("ghost", "none").bind("prop:text", "nope.name"))),
        list("stonebreak:session@1"));
    Host host;
    Host::Root& s = host.cell("session", type_object("name", "string?"), Value(), {.contract = "stonebreak:session"});
    s.loading();
    Ui ui(doc);
    host.bind(ui);

    CHECK_EQ("unknown", ui.find("name").text("text"));
    CHECK_EQ("LOADING", status(ui, "name", "prop:text")->state);
    s.set(obj("name", "Steve"));
    CHECK_EQ("Steve", ui.find("name").text("text"));
    s.set(obj("name", nullptr));
    CHECK_EQ("unknown", ui.find("name").text("text"));
    CHECK_EQ("NULL", status(ui, "name", "prop:text")->state);
    s.fail("server unreachable");
    CHECK_EQ("unknown", ui.find("name").text("text"));
    CHECK_EQ("FAILED", status(ui, "name", "prop:text")->state);
    CHECK(ui.has("BINDING_SOURCE_FAILED"));
    CHECK(ui.has("UNKNOWN_DATA_SOURCE"), "unknown root 'nope'");
    CHECK_EQ("MISSING", status(ui, "ghost", "prop:text")->state);
}

// --- typeMismatchesAndMissingConvertersAreDiagnostics ---
CASE(type_mismatches_and_missing_converters_are_diagnostics) {
    const Doc doc = with_data(
        screen("t:ui/x", box("root").kids(
            label("count", "0").bind("prop:text", "stats.count"),
            box("c").bind("class:online", "stats.count"),
            box("d").bind("style:display", "stats.count", "to-target", "no_such"))),
        list("t:stats@1"));
    Host host;
    host.cell("stats", type_object("count", "int"), obj("count", 3), {.contract = "t:stats"});
    Ui ui(doc);
    host.bind(ui);

    CHECK_EQ("0", ui.find("count").text("text"));
    CHECK_EQ("INVALID", status(ui, "count", "prop:text")->state);
    CHECK(ui.has("BINDING_TYPE"));
    CHECK(ui.has("MISSING_CONVERTER"));
    CHECK(!ui.find("c").has_class("online"));
}

// --- onceAppliesTheFirstValueOnly ---
CASE(once_applies_the_first_value_only) {
    const Doc doc = with_data(
        screen("t:ui/x", box("root").kids(label("l", "?").bind("prop:text", "session.user", "once"))),
        list("stonebreak:session@1"));
    Host host;
    Host::Root& s = host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    Ui ui(doc);
    host.bind(ui);

    s.set(obj("user", "Alex"));
    CHECK_EQ("Steve", ui.find("l").text("text"));
    CHECK_EQ(0, s.subscriber_count());
}

// --- toTargetBindingsStillOwnTheirTargets ---
CASE(to_target_bindings_still_own_their_targets) {
    const Doc doc = with_data(
        screen("t:ui/x", box("root").kids(label("l", "?").bind("prop:text", "session.user"))),
        list("stonebreak:session@1"));
    Host host;
    host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    Ui ui(doc);
    host.bind(ui);

    CHECK(!ui.find("l").set_prop("text", "hacked"));
    CHECK_EQ("Steve", ui.find("l").text("text"));
    CHECK(ui.has("BOUND_PROPERTY_WRITE"));
}

// --- bindingsToUndeclaredRootsAreRefusedWithADiagnostic ---
CASE(bindings_to_undeclared_roots_are_refused_with_a_diagnostic) {
    const Doc doc = with_data(
        screen("t:ui/x", box("root").kids(
            label("ok", "?").bind("prop:text", "session.user"),
            label("hp", "hidden").bind("prop:text", "vitals.health"))),
        list("stonebreak:session@1"));
    Host host;
    host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    Host::Root& vitals = host.cell("vitals", type_object("health", "int"), obj("health", 20),
                                   {.contract = "stonebreak:player.vitals"});
    Ui ui(doc);
    host.bind(ui);

    CHECK_EQ("Steve", ui.find("ok").text("text"));
    CHECK_EQ("hidden", ui.find("hp").text("text"), "the authored value; host data never reaches the element (#327)");
    CHECK_EQ("FAILED", status(ui, "hp", "prop:text")->state);
    CHECK(ui.has("CAPABILITY_MISSING"));
    CHECK_EQ(0, vitals.subscriber_count());
    vitals.set(obj("health", 3));
    CHECK_EQ("hidden", ui.find("hp").text("text"));
}

// --- scriptsGraphsAndBindingsShareOneContract ---
CASE(scripts_graphs_and_bindings_share_one_contract) {
    const Doc doc = declare(
        screen("t:ui/pause", box("root").kids(label("who", "?").bind("prop:text", "session.user"))),
        list(), list("stonebreak:session@1"));
    Host host;
    Host::Root& s = host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    host.action("stonebreak:session.kick", type_object("player", "string"), [&](const Call&) -> std::optional<Value> {
        return Value(true);
    }, {.contract = "stonebreak:session", .result = "bool"});
    Ui ui(doc);
    host.bind(ui);

    // what Lua code-behind (#292) and a compiled graph (#291) call: the same scope
    Array script_saw;
    ui.answer("watched", [&](const Value& v) -> Value {
        script_saw.push_back(get(item(v, 1), "ready"));
        return {};
    });
    ui.call("watch", arr("session.user", 1));
    s.set(obj("user", "Alex"));
    CHECK_EQ(arr("Alex"), script_saw);
    CHECK_EQ(ui.find("who").text("text"), get(ui.call("read", arr("session.user")), "ready"));
    const Strings origins = list("SCRIPT", "GRAPH", "BINDING");
    for (const std::string& origin : origins) {
        std::string why;
        try {
            invoke(ui, "stonebreak:session.kick", obj("player", 3), "who", origin);
        } catch (const std::invalid_argument& e) {
            why = e.what();
        }
        CHECK(why.contains("document t:ui/pause, node who"), "refused, and says where: " + why);
        CHECK_EQ("SUCCEEDED", invoke(ui, "stonebreak:session.kick", obj("player", "x"), "who", origin)->state);
    }
}

// --- closingReleasesSubscriptionsAndRejectsLateResults ---
CASE(closing_releases_subscriptions_and_rejects_late_results) {
    const Doc doc = declare(
        screen("t:ui/pause", box("root").data("session").kids(
            label("a", "?").bind("prop:text", ".user"), label("b", "?").bind("prop:text", "session.user"))),
        list(), list("stonebreak:session@1"));
    Host host;
    Host::Root& s = host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    double token = 0;
    host.action("stonebreak:session.refresh", type_object(), [&](const Call& c) -> std::optional<Value> {
        token = c.token;
        return std::nullopt;
    }, {.contract = "stonebreak:session", .result = "any"});
    Ui ui(doc);
    host.bind(ui);
    const auto call = invoke(ui, "stonebreak:session.refresh", {}, "a", "SCRIPT");

    CHECK(watch_count(ui) > 0);
    ui.close();
    CHECK_EQ(0, s.subscriber_count());
    host.complete(token, true);
    CHECK_EQ("CANCELLED", call->state, "the old screen never sees the late result");
}

// --- reloadRebindsAndDropsTheOldGenerationsWork ---
CASE(reload_rebinds_and_drops_the_old_generations_work) {
    const Doc doc = declare(
        screen("t:ui/pause", box("root").kids(label("a", "?").bind("prop:text", "session.user"))),
        list(), list("stonebreak:session@1"));
    Host host;
    Host::Root& s = host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    host.action("stonebreak:session.refresh", type_object(), [&](const Call&) -> std::optional<Value> {
        return std::nullopt;
    }, {.contract = "stonebreak:session", .result = "any"});
    Ui ui(doc);
    host.bind(ui);
    const auto old = invoke(ui, "stonebreak:session.refresh", {}, "a", "SCRIPT");

    ui.reload();
    CHECK_EQ("CANCELLED", old->state);
    CHECK_EQ(2, item(ui.call("scope"), 0));
    CHECK_EQ("Steve", ui.find("a").text("text"));
    s.set(obj("user", "Alex"));
    CHECK_EQ("Alex", ui.find("a").text("text"), "the rebuilt element is bound");
    CHECK_EQ(1, s.subscriber_count(), "the old elements' subscriptions are gone");
}

// --- runtimeInsertionsAndRemovalsBindAndRelease ---
CASE(runtime_insertions_and_removals_bind_and_release) {
    const Doc doc = with_data(screen("t:ui/x", box("root").data("session")), list("stonebreak:session@1"));
    Host host;
    host.cell("session", type_object("user", "string"), obj("user", "Steve"), {.contract = "stonebreak:session"});
    Ui ui(doc);
    host.bind(ui);

    const Element added = ui.root().insert_child(-1, label("dyn", "?").bind("prop:text", ".user"));
    CHECK_EQ("Steve", added.text("text"));
    CHECK_EQ(1, watch_count(ui));
    added.remove();
    CHECK_EQ(0, watch_count(ui));
}

// --- secondBinderIsRefused ---
CASE(second_binder_is_refused) {
    Host first, second;
    Ui ui(screen("t:ui/x", box("root")));
    first.bind(ui);
    CHECK_THROWS(std::logic_error, second.bind(ui));
}

static Value settings_type() { return type_object("name", "string", "fov", "int"); }

static Host::RootOptions settings_options() {
    Host::RootOptions options;
    options.contract = "stonebreak:settings";
    options.commit = "stonebreak:settings.apply";
    options.validator = [](const std::string& path, const Value& value, const Value&) -> std::string {
        if (path != "settings.name") return "";
        const std::string s = text(value);
        const bool blank = std::all_of(s.begin(), s.end(), [](char c) {
            return std::isspace(static_cast<unsigned char>(c)) != 0;
        });
        return blank ? "name cannot be empty" : "";
    };
    return options;
}

static Doc settings_document() {
    return with_data(
        screen("t:ui/settings", box("root").style("width", 400).style("height", 200)
            .data("settings").kids(
                node("name", "TextField").style("width", 200).style("height", 30)
                    .bind("prop:text", ".name", "two-way"),
                node("echo", "Label").bind("prop:text", ".name"),
                node("other", "Box").style("width", 50).style("height", 30).prop("focusable", true))),
        list("stonebreak:settings@1"));
}

struct Settings {
    Host host;
    Array saves;
    Host::Root& settings;
    Ui ui;

    Settings()
        : settings(host.cell("settings", settings_type(), obj("name", "Steve", "fov", 70), settings_options())),
          ui(settings_document(), fixed_text()) {
        host.action("stonebreak:settings.apply", type_object("value", settings_type()), [&](const Call& c) -> std::optional<Value> {
            const Value value = get(c.args, "value");
            saves.push_back(value);
            settings.set(value);
            return Value();
        }, {.contract = "stonebreak:settings"});
        ui.metrics(400, 200, 1);
        host.bind(ui);
        frame();
    }

    void frame() {
        ui.update();
        ui.sync();
        ui.update();
    }

    void type_into(const std::string& key, const std::string& text, bool commit) {
        const Element f = ui.find(key);
        const float x = f.rect().x + 5;
        const float y = f.rect().y + 5;
        ui.pointer_down(x, y, PRIMARY, 0);
        ui.pointer_up(x, y, PRIMARY, 0);
        frame();
        ui.key_down(KEY_A, MOD_CONTROL, false);
        ui.key_up(KEY_A, MOD_CONTROL);
        ui.type(text);
        frame();
        if (commit) {
            ui.key_down(KEY_ENTER, 0, false);
            ui.key_up(KEY_ENTER, 0);
            frame();
        }
    }
};

// --- keystrokesStayLocalUntilCommitAndNothingSavesBeforeApply ---
CASE(keystrokes_stay_local_until_commit_and_nothing_saves_before_apply) {
    Settings s;
    CHECK_EQ("Steve", s.ui.find("name").text("text"));
    s.type_into("name", "Alex", false);
    CHECK_EQ("Alex", s.ui.find("name").text("text"), "the field shows what is typed");
    CHECK_EQ("Steve", s.ui.find("echo").text("text"), "typing does not reach the draft");
    CHECK(!is_dirty(s.ui));

    s.ui.key_down(KEY_ENTER, 0, false);
    s.ui.key_up(KEY_ENTER, 0);
    s.frame();
    CHECK_EQ("Alex", s.ui.find("echo").text("text"), "commit staged the draft; bound elements read it");
    CHECK(is_dirty(s.ui));
    CHECK(s.saves.empty(), "nothing is saved until apply");

    const Strings calls = apply_edits(s.ui, "apply");
    CHECK_EQ("SUCCEEDED", calls.at(0));
    CHECK_EQ(arr(obj("name", "Alex", "fov", 70)), s.saves);
    CHECK(!is_dirty(s.ui));
    CHECK_EQ("Alex", s.ui.find("name").text("text"));
}

// --- invalidCommitsAreRejectedAndCancelRestoresEverything ---
CASE(invalid_commits_are_rejected_and_cancel_restores_everything) {
    Settings s;
    s.type_into("name", " ", true);
    CHECK(s.ui.find("name").has_state("invalid"), "the host validator refused it");
    CHECK_EQ(" ", s.ui.find("name").text("text"), "the input stays for the user to fix");
    CHECK(!is_dirty(s.ui));

    s.type_into("name", "Alex", true);
    CHECK(!s.ui.find("name").has_state("invalid"));
    CHECK(is_dirty(s.ui));
    revert_edits(s.ui);
    s.frame();
    CHECK_EQ("Steve", s.ui.find("name").text("text"));
    CHECK_EQ("Steve", s.ui.find("echo").text("text"));
    CHECK(!is_dirty(s.ui));
    CHECK(s.saves.empty());
}

// --- closingWithUnappliedEditsDropsThem ---
CASE(closing_with_unapplied_edits_drops_them) {
    Settings s;
    s.type_into("name", "Alex", true);
    s.ui.close();
    CHECK(s.saves.empty());
    CHECK_EQ(Value(obj("name", "Steve", "fov", 70)), s.settings.value());
}
