// Lists bound to host collections: slot templates, identity and selection, recycling and virtualized
// grids, keyboard navigation, and the binder's recovery and recycled-row state rules.
#include "ui_doc_rig.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

using namespace doc_rig;

// --- Shared binding fixtures -----------------------------------------------------------------------

static Doc with_data(const Doc& doc, const Strings& apis = {}) {
    return declare(doc, list("ui-data", "ui-input", "ui-l10n"), apis);
}

// First Label at or below `e`, depth first.
static Element label_of(const Element& e) {
    if (e.type() == "Label") return e;
    for (const Element& child : e.children()) {
        const Element found = label_of(child);
        if (found) return found;
    }
    return {};
}

static Context pause_context() { return fixed_text().with_component(stone_button()); }

static Value slots_with_count() {
    return type_list(type_object("id", "string", "name", "string", "count", "int"), "id");
}

static Value slots() { return type_list(type_object("id", "string", "name", "string"), "id"); }

static Value slot(const std::string& id, const std::string& name, int count) {
    return obj("id", id, "name", name, "count", count);
}

static Value slot(int i) { return obj("id", "s" + std::to_string(i), "name", "item" + std::to_string(i)); }

static Strings names(const List& rows) {
    Strings out;
    for (const Element& row : rows.rows()) out.push_back(label_of(row).text("text"));
    return out;
}

static Strings row_texts(const List& rows) {
    Strings out;
    for (const Element& row : rows.rows()) out.push_back(row.text("text"));
    return out;
}

// Rows are stone buttons (a component) whose label param binds the item's name: a slot template.
static Doc inventory() {
    return with_data(screen("t:ui/inv", box("root").kids(
        node("list", "ListView").bind("prop:items", "inventory").kids(
            inst("slot", BUTTON_ID, obj()).bind("prop:label", ".name")))),
        list("stonebreak:inventory@1"));
}

// --- ListBindingTest -------------------------------------------------------------------------------

CASE(slot_templates_bind_their_item_and_follow_incremental_changes) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots_with_count(), arr(), {.contract = "stonebreak:inventory"});
    inv.set_all(arr(slot("a", "Stone", 1), slot("b", "Dirt", 2), slot("c", "Log", 3)));
    Ui ui(inventory(), pause_context());
    host.bind(ui);
    const List rows = *list_of(ui, "list");
    CHECK_EQ(list("Stone", "Dirt", "Log"), names(rows));
    const Element dirt_row = rows.rows().at(1);
    CHECK_EQ("list/r1", dirt_row.key());

    rows.select(1);
    CHECK(dirt_row.has_state("checked"));
    inv.move(1, 2);
    inv.insert(0, slot("d", "Sand", 4));
    inv.update(slot("b", "Coarse Dirt", 2));
    CHECK_EQ(list("Sand", "Stone", "Log", "Coarse Dirt"), names(rows));
    CHECK_EQ(dirt_row, rows.rows().at(3), "the row followed its item through move, insert and update");
    CHECK(dirt_row.has_state("checked"), "selection is kept by identity");
    CHECK_EQ("Coarse Dirt", text(get(rows.selected_item(), "name")));

    inv.remove("b");
    CHECK(is_null(rows.selected_item()), "removing the selected item clears the selection");
    CHECK(dirt_row.is_removed());
    CHECK_EQ(3, rows.rows().size());

    inv.set_all(arr(slot("c", "Log", 9), slot("a", "Stone", 1)));
    CHECK_EQ(list("Log", "Stone"), names(rows));
    CHECK(ui.diagnostics().empty(), show(ui.diagnostics()));
}

CASE(plain_list_values_are_diffed_by_item_key) {
    const Doc doc = with_data(screen("t:ui/x", box("root").kids(
        node("list", "ListView").prop("itemKey", "id").bind("prop:items", "lobby.players").kids(
            label("row", "?").bind("prop:text", ".name")))), list("t:lobby@1"));
    Host host;
    Host::Root& lobby = host.cell("lobby", "any",
        obj("players", arr(obj("id", 1, "name", "A"), obj("id", 2, "name", "B"))), {.contract = "t:lobby"});
    Ui ui(doc);
    host.bind(ui);
    const List rows = *list_of(ui, "list");
    const Element row_b = rows.rows().at(1);
    lobby.set(obj("players", arr(obj("id", 2, "name", "B"), obj("id", 3, "name", "C"))));
    CHECK_EQ(list("B", "C"), row_texts(rows));
    CHECK_EQ(row_b, rows.rows().front());
}

CASE(clicking_a_row_selects_it) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots_with_count(), arr(), {.contract = "stonebreak:inventory"});
    inv.set_all(arr(slot("a", "Stone", 1), slot("b", "Dirt", 2)));
    const Doc doc = with_data(screen("t:ui/x", box("root").style("width", 200).style("height", 200).kids(
        node("list", "ListView").style("height", 100).bind("prop:items", "inventory").kids(
            label("row", "?").style("height", 20).bind("prop:text", ".name")))),
        list("stonebreak:inventory@1"));
    Ui ui(doc, fixed_text());
    ui.metrics(200, 200);
    host.bind(ui);
    ui.update();
    ui.sync();
    const List rows = *list_of(ui, "list");
    const Element second = rows.rows().at(1);
    const float x = second.rect().x + 5;
    const float y = second.rect().y + 5;
    ui.pointer_down(x, y, PRIMARY, 0);
    ui.pointer_up(x, y, PRIMARY, 0);
    CHECK(second.has_state("checked"));
}

CASE(virtualized_rows_are_recycled_and_rebound) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots_with_count(), arr(), {.contract = "stonebreak:inventory"});
    Array items;
    for (int i = 0; i < 100; i++) items.push_back(slot("s" + std::to_string(i), "item" + std::to_string(i), i));
    inv.set_all(items);
    const Doc doc = with_data(screen("t:ui/x", box("root").style("width", 200).style("height", 300).kids(
        node("list", "ListView").style("height", 100).prop("itemHeight", 20).bind("prop:items", "inventory").kids(
            box("row").kids(label("name", "?").bind("prop:text", ".name"), label("count", "?").bind("prop:text", ".name"))))),
        list("stonebreak:inventory@1"));
    Ui ui(doc, fixed_text());
    ui.metrics(200, 300);
    host.bind(ui);
    ui.update();
    sync_lists(ui);
    ui.update();
    const List rows = *list_of(ui, "list");
    CHECK_EQ(7, rows.rows().size(), "100 px view / 20 px rows + a line of overscan each side");
    CHECK_NEAR(1900, ui.find("list").max_scroll_y(), 0.5, "spacers keep the full extent");
    const std::vector<Element> before = rows.rows();
    const int listeners = local_listener_count(ui);
    const int elements = static_cast<int>(ui.elements().size());

    ui.find("list").scroll_to(0, 420);  // line 21 at the top: the window starts a line above
    ui.update();
    CHECK_EQ(20, rows.first_visible_index());
    CHECK(before == rows.rows(), "the same row elements, recycled");
    CHECK_EQ("item20", label_of(rows.rows().front()).text("text"));
    CHECK_EQ("item26", label_of(rows.rows().back()).text("text"));
    CHECK_EQ(listeners, local_listener_count(ui), "recycling rebinds without leaking listeners");
    CHECK_EQ(elements, static_cast<int>(ui.elements().size()));

    rows.select(21);
    ui.find("list").scroll_to(0, 0);
    ui.update();
    const std::vector<Element> at_top = rows.rows();
    CHECK(std::ranges::none_of(at_top, [](const Element& row) { return row.has_state("checked"); }), "item 21 is off screen");
    ui.find("list").scroll_to(0, 420);  // line 21 at the top: the window starts a line above
    CHECK(rows.rows().at(1).has_state("checked"), "selection follows the item, not the recycled row");

    inv.update(slot("s20", "renamed", 20));
    CHECK_EQ("renamed", label_of(rows.rows().front()).text("text"));
}

CASE(a_list_view_without_template_is_reported) {
    const Doc doc = with_data(screen("t:ui/x", box("root").kids(node("list", "ListView").bind("prop:items", "inventory"))));
    Host host;
    host.cell("inventory", slots_with_count(), arr(), {.contract = "stonebreak:inventory"});
    Ui ui(doc);
    host.bind(ui);
    CHECK(ui.has("LIST_TEMPLATE"));
}

// --- GridNavigationTest ----------------------------------------------------------------------------

static constexpr int COLUMNS = 9;
static constexpr int ITEMS = 200;
static constexpr float WIDTH = 360;  // 40 px cells
static constexpr float HEIGHT = 400;

static Doc grid_document(int item_height, int columns) {
    N view = node("list", "ListView").style("height", 100).prop("columns", columns)
                 .bind("prop:items", "inventory").kids(
                     box("slot").prop("focusable", true).kids(label("name", "?").bind("prop:text", ".name")));
    if (item_height > 0) view.prop("itemHeight", item_height);
    return with_data(screen("t:ui/x", box("root").style("width", WIDTH).style("height", HEIGHT).kids(view)),
        list("stonebreak:inventory@1"));
}

// A host frame like the game's: layout (input sync, binder sync) after every input.
struct Grid {
    Host host;
    Ui ui;

    Grid(int item_height, int columns) : ui(grid_document(item_height, columns), fixed_text()) {
        Host::Root& inv = host.cell("inventory", slots(), arr(), {.contract = "stonebreak:inventory"});
        Array items;
        for (int i = 0; i < ITEMS; i++) items.push_back(obj("id", "s" + std::to_string(i), "name", "item" + std::to_string(i)));
        inv.set_all(items);
        host.bind(ui);
        frame();
    }

    void frame() {
        ui.metrics(360, 400);
        ui.update();
        ui.sync();
        sync_lists(ui);
        ui.update();
    }

    List list() { return *list_of(ui, "list"); }

    void press(int key) {
        ui.key_down(key, 0, false);
        ui.key_up(key, 0);
        frame();
    }

    Element focused() { return ui.focused(); }

    // The item the focused slot shows.
    std::string focused_item() { return label_of(focused()).text("text"); }

    // The list's slot showing `item`.
    Element slot_showing(int item) {
        const List rows = list();
        for (const Element& row : rows.rows()) {
            if (("item" + std::to_string(item)) == label_of(row).text("text")) return row;
        }
        throw std::runtime_error("item" + std::to_string(item) + " is not realized");
    }
};

static void assert_in_view(Grid& r, const std::string& why) {
    const Rect focused = r.focused().rect();
    const Rect view = r.ui.find("list").rect();
    CHECK(focused.y >= view.y - 0.5f && focused.bottom() <= view.bottom() + 0.5f,
        why + ": the focused slot " + show(focused) + " is scrolled into the list " + show(view));
}

CASE(down_and_up_walk_the_whole_grid_in_one_column) {
    Grid r(40, COLUMNS);
    CHECK(r.list().rows().size() < static_cast<std::size_t>(ITEMS), "the grid is virtualized");
    r.ui.focus(r.slot_showing(1), "KEYBOARD");
    const int lines = (ITEMS + COLUMNS - 1) / COLUMNS;
    for (int line = 1; line < lines; line++) {
        r.press(KEY_DOWN);
        CHECK_EQ("item" + std::to_string(1 + line * COLUMNS), r.focused_item(),
            "down keeps column 1 (line " + std::to_string(line) + ")");
        assert_in_view(r, "down to line " + std::to_string(line));
        CHECK(r.focused().has_state("focus-visible"), "still keyboard focus after recycling");
        CHECK_EQ(r.slot_showing(1 + line * COLUMNS), r.focused(), "focus is on the slot showing its item");
    }
    const float bottom = r.ui.find("list").scroll_y();
    CHECK_NEAR(r.ui.find("list").max_scroll_y(), bottom, 0.5, "the last line scrolled fully into view");
    r.press(KEY_DOWN);
    CHECK_EQ("item199", r.focused_item(), "at the last line, focus stays");

    for (int line = lines - 2; line >= 0; line--) {
        r.press(KEY_UP);
        CHECK_EQ("item" + std::to_string(1 + line * COLUMNS), r.focused_item(),
            "up keeps column 1 (line " + std::to_string(line) + ")");
        assert_in_view(r, "up to line " + std::to_string(line));
    }
    CHECK_NEAR(0, r.ui.find("list").scroll_y(), 0.5, "back at the top");
    CHECK_EQ(0, r.list().first_visible_index());
    r.press(KEY_UP);
    CHECK_EQ("item1", r.focused_item(), "at the first line, focus stays");
}

CASE(left_and_right_stay_on_a_scrolled_line) {
    Grid r(40, COLUMNS);
    r.ui.focus(r.slot_showing(4), "KEYBOARD");
    for (int i = 0; i < 10; i++) r.press(KEY_DOWN);
    CHECK_EQ("item94", r.focused_item(), "line 10, column 4");
    CHECK(r.list().first_visible_index() > 0, "the window moved");
    for (int col = 5; col < COLUMNS; col++) {
        r.press(KEY_RIGHT);
        CHECK_EQ("item" + std::to_string(90 + col), r.focused_item());
    }
    r.press(KEY_RIGHT);
    CHECK_EQ("item98", r.focused_item(), "the line's end: no wrap");
    for (int col = COLUMNS - 2; col >= 0; col--) {
        r.press(KEY_LEFT);
        CHECK_EQ("item" + std::to_string(90 + col), r.focused_item());
        assert_in_view(r, "left to column " + std::to_string(col));
    }
    r.press(KEY_LEFT);
    CHECK_EQ("item90", r.focused_item(), "the line's start: no wrap");
}

CASE(down_in_a_plain_grid_keeps_the_column_of_cells_whose_edges_touch) {
    Grid r(0, 3);
    r.ui.focus(r.list().rows().at(1), "KEYBOARD");
    r.press(KEY_DOWN);
    CHECK_EQ("item4", r.focused_item(), "straight down, not the touching neighbour to the left");
    r.press(KEY_DOWN);
    CHECK_EQ("item7", r.focused_item());
    r.press(KEY_UP);
    CHECK_EQ("item4", r.focused_item());
}

// --- BindingHardeningTest --------------------------------------------------------------------------

static void settings_host(Host& host) {
    const Value type = type_object("name", "string");
    host.cell("settings", type, obj("name", "Steve"),
        {.contract = "stonebreak:settings", .commit = "stonebreak:settings.apply"});
    host.action("stonebreak:settings.apply", type_object("value", type),
        [](const Call&) -> std::optional<Value> { return Value(); }, {.contract = "stonebreak:settings"});
}

static Doc name_editor(const std::string& mode, const std::string& converter = {}) {
    return with_data(screen("t:ui/settings", box("root").data("settings").kids(
        label("name", "authored").bind("prop:text", ".name", mode, converter))), list("stonebreak:settings@1"));
}

static Doc list_document(int height, int item_height, int columns) {
    N view = node("list", "ListView").style("height", height).prop("itemHeight", item_height)
                 .bind("prop:items", "inventory").kids(box("row").kids(label("name", "?").bind("prop:text", ".name")));
    if (columns > 1) view.prop("columns", columns);
    return with_data(screen("t:ui/x", box("root").style("width", 200).style("height", 400).kids(view)),
        list("stonebreak:inventory@1"));
}

static Ui layout(const Doc& doc) {
    Ui ui(doc, fixed_text());
    ui.metrics(200, 400);
    return ui;
}

static void frame(Ui& ui) {
    ui.update();
    sync_lists(ui);
    ui.update();
}

CASE(to_source_edits_are_rolled_back_on_cancel) {
    Host host;
    settings_host(host);
    Ui ui(name_editor("to-source"));
    host.bind(ui);
    const Element name = ui.find("name");
    name.set_prop("text", "Alex");
    CHECK(is_dirty(ui));
    revert_edits(ui);
    CHECK(!is_dirty(ui));
    CHECK_EQ("authored", name.text("text"), "the local edit went with the draft");
    CHECK(!name.has_state("invalid"));
}

CASE(a_back_converter_that_throws_is_reported_and_marks_the_field_invalid) {
    Host host;
    settings_host(host);
    host.converter("upper", "string", [](const Value& v) -> Value { return v; },
        [](const Value&) -> Value { throw std::logic_error("cannot parse"); });
    Ui ui(name_editor("two-way", "upper"));
    host.bind(ui);
    const Element name = ui.find("name");
    name.set_prop("text", "Alex");
    CHECK(name.has_state("invalid"));
    CHECK(ui.has("CONVERTER_FAILED"));
    CHECK(!is_dirty(ui));
}

CASE(a_row_a_script_removed_is_rebuilt_instead_of_breaking_the_list) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots(), arr(), {.contract = "stonebreak:inventory"});
    inv.set_all(arr(slot(0), slot(1), slot(2)));
    Ui ui = layout(list_document(100, 0, 1));
    host.bind(ui);
    const List rows = *list_of(ui, "list");
    rows.rows().at(1).remove();  // a script's el:remove()
    inv.move(2, 0);
    CHECK_EQ(3, rows.rows().size());
    const std::vector<Element> current = rows.rows();
    CHECK(std::ranges::none_of(current, [](const Element& row) { return row.is_removed(); }));
    CHECK_EQ(list("item2", "item0", "item1"), names(rows));
}

CASE(a_virtual_row_a_script_removed_is_rebuilt_on_the_next_window) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots(), arr(), {.contract = "stonebreak:inventory"});
    Array items;
    for (int i = 0; i < 50; i++) items.push_back(slot(i));
    inv.set_all(items);
    Ui ui = layout(list_document(100, 20, 1));
    host.bind(ui);
    frame(ui);
    const List rows = *list_of(ui, "list");
    rows.rows().front().remove();
    ui.find("list").scroll_to(0, 200);
    frame(ui);
    CHECK_EQ(9, rows.first_visible_index(), "a line of overscan above the view");
    const std::vector<Element> current = rows.rows();
    CHECK(std::ranges::none_of(current, [](const Element& row) { return row.is_removed(); }));
    CHECK_EQ("item9", label_of(current.front()).text("text"));
}

CASE(a_recycled_row_drops_the_last_items_local_edits) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots(), arr(), {.contract = "stonebreak:inventory"});
    Array items;
    for (int i = 0; i < 50; i++) items.push_back(slot(i));
    inv.set_all(items);
    Ui ui = layout(list_document(100, 20, 1));
    host.bind(ui);
    frame(ui);
    const List rows = *list_of(ui, "list");
    const Element first = rows.rows().front();
    first.set_style("background-color", "#ff0000");  // a script highlighted item0
    first.add_class("picked");

    ui.find("list").scroll_to(0, 40);  // past the overscan line: item1 is now shown by the first row
    frame(ui);
    CHECK_EQ("item1", label_of(first).text("text"));
    CHECK(is_null(first.local_style("background-color")), "the highlight belonged to item0");
    CHECK(!first.has_class("picked"));
    CHECK_EQ(20.0, first.local_style("height"), "the list's own row sizing stays");
}

// --- #325: recycled rows drop the previous item's animation state -----------------------------------

static const std::string CARD = "t:ui/card";

static Host::Root& cards(Host& host) {
    Host::Root& inv = host.cell("inventory",
        type_list(type_object("id", "string", "name", "string", "rare", "bool"), "id"), arr(),
        {.contract = "stonebreak:inventory"});
    Array items;
    for (int i = 0; i < 50; i++) {
        items.push_back(obj("id", "s" + std::to_string(i), "name", "item" + std::to_string(i), "rare", i % 2 == 1));
    }
    inv.set_all(items);
    return inv;
}

template <typename... Style>
static Rule animated(const std::string& selector, const Style&... style) {
    return rule(selector, {tr("scale", 1), tr("opacity", 1)}, style...);
}

// Rows grow on hover and fade when their item is rare, both through 1 s transitions.
static Doc animated_list() {
    N view = node("list", "ListView").style("height", 100).prop("itemHeight", 20)
                 .bind("prop:items", "inventory").kids(
                     box("row").cls("row").bind("class:rare", ".rare").kids(
                         inst("card", CARD, obj()), label("name", "?").bind("prop:text", ".name")));
    return with_data(screen("t:ui/x", box("root").style("width", 200).style("height", 400).kids(view),
        sheet("s", animated(".row", "scale", 1, "opacity", 1), animated(".row:hover", "scale", 2),
            animated(".row.rare", "opacity", 0.5))),
        list("stonebreak:inventory@1"));
}

// A card whose manual machine dims it while "picked".
static Doc card() {
    const Machine look = machine("look", "manual", "", "idle", {state("idle"), state("picked", "dim")});
    const Clip dim = clip("dim", 0.1, "once", track("frame", "style:opacity", key(0, 0.3)));
    return component(CARD, box("frame"), contract({})).with_animation(dim).with_state_machine(look);
}

static Context with_card() { return fixed_text().with_component(card()); }

static Ui animated_layout() {
    Ui ui(animated_list(), with_card());
    ui.metrics(200, 400);
    return ui;
}

static double num(const Element& el, const std::string& property) { return el.number(property); }

CASE(a_recycled_row_drops_the_last_items_transitions_tweens_and_held_values) {
    Host host;
    cards(host);
    Lines tween;
    Ui ui = animated_layout();
    host.bind(ui);
    frame(ui);
    const List rows = *list_of(ui, "list");
    const Element first = rows.rows().front();
    const Element name = label_of(first);
    CHECK_NEAR(1, num(first, "opacity"), 1e-9, "item0 is not rare");

    first.set_state("hover", true);  // the pointer rests on the first row
    ui.resolve_styles();
    ui.advance_clock(0.5);
    ui.resolve_styles();
    CHECK_NEAR(1.5, num(first, "scale"), 1e-6, "item0's hover transition is under way");
    ui.tween(name.key(), obj("opacity", 0.0), 10, "linear", {}, &tween);
    ui.tween(first.key(), obj("translate-x", 10.0), 0, "linear");
    ui.resolve_styles();
    CHECK_EQ(10.0, first.animated_style("translate-x"), "a finished tween holds its value");

    ui.find("list").scroll_to(0, 40);  // the first row now shows item1 (rare)
    frame(ui);
    CHECK_EQ("item1", name.text("text"));
    CHECK_EQ(list("stopped"), tween, "the tween on item0's label was interrupted");
    CHECK(is_null(name.animated_style("opacity")));
    CHECK(is_null(first.animated_style("translate-x")), "item0's held value is gone");
    CHECK_NEAR(2, num(first, "scale"), 1e-9, "still hovered: the cascade, not item0's mid-transition");
    CHECK_NEAR(0.5, num(first, "opacity"), 1e-9, "item1's look settles at once: no fade from item0's");
    CHECK_EQ(0, ui.active());
    CHECK_EQ(0, ui.active_transitions());
    CHECK_EQ(0, ui.channel_count());

    first.set_state("hover", false);  // later changes still transition
    ui.resolve_styles();
    ui.advance_clock(0.5);
    ui.resolve_styles();
    CHECK_NEAR(1.5, num(first, "scale"), 1e-6);
}

CASE(a_recycled_rows_component_state_machines_start_over) {
    Host host;
    cards(host);
    Ui ui = animated_layout();
    host.bind(ui);
    frame(ui);
    const List rows = *list_of(ui, "list");
    const Element card_el = rows.rows().front().children().front();
    const Element frame_el = card_el.children().front();
    CHECK_EQ("idle", ui.machine_state(card_el.key(), "look"));
    ui.machine_set(card_el.key(), "look", "picked", nullptr);  // a script picked item0
    ui.advance_clock(0.2);
    ui.resolve_styles();
    CHECK_NEAR(0.3, num(frame_el, "opacity"), 1e-6);

    ui.find("list").scroll_to(0, 40);
    frame(ui);
    CHECK_EQ("idle", ui.machine_state(card_el.key(), "look"), "item1 was never picked");
    CHECK(is_null(frame_el.animated_style("opacity")));
    CHECK(std::isnan(num(frame_el, "opacity")) || num(frame_el, "opacity") == 1);
}

CASE(a_grid_virtualizes_by_lines_of_columns) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots(), arr(), {.contract = "stonebreak:inventory"});
    Array items;
    for (int i = 0; i < 90; i++) items.push_back(slot(i));
    inv.set_all(items);
    Ui ui = layout(list_document(100, 20, 9));
    host.bind(ui);
    frame(ui);
    const List rows = *list_of(ui, "list");
    CHECK_EQ(9, rows.columns());
    CHECK_EQ(7 * 9, rows.rows().size(), "(100 px / 20 px + 2 overscan) lines of 9");
    CHECK_NEAR(10 * 20 - 100, ui.find("list").max_scroll_y(), 0.5, "10 lines of 20 px");
    const Element a = rows.rows().at(0);
    const Element b1 = rows.rows().at(1);
    const Element next_line = rows.rows().at(9);
    CHECK_NEAR(a.rect().y, b1.rect().y, 0.5, "items of one line sit side by side");
    CHECK(b1.rect().x > a.rect().x);
    CHECK_NEAR(a.rect().y + 20, next_line.rect().y, 0.5, "the tenth item starts the next line");
    CHECK_NEAR(200 / 9.0f, a.rect().width, 0.5);

    ui.find("list").scroll_to(0, 60);
    frame(ui);
    CHECK_EQ(18, rows.first_visible_index(), "three lines down, less a line of overscan");
    CHECK_EQ("item18", label_of(rows.rows().front()).text("text"));
    CHECK_EQ(7 * 9, rows.rows().size());

    ui.find("list").scroll_to(0, 100);  // the end
    frame(ui);
    CHECK_EQ(27, rows.first_visible_index(), "the window is clamped so its 7 lines end at the last line");
    CHECK_EQ("item89", label_of(rows.rows().back()).text("text"));
}

CASE(a_small_grid_is_not_virtualized_but_still_wraps) {
    Host host;
    Host::Root& inv = host.cell("inventory", slots(), arr(), {.contract = "stonebreak:inventory"});
    inv.set_all(arr(slot(0), slot(1), slot(2), slot(3)));
    Ui ui = layout(list_document(100, 0, 2));
    host.bind(ui);
    frame(ui);
    const List list_rows = *list_of(ui, "list");
    const std::vector<Element> rows = list_rows.rows();
    CHECK_NEAR(rows.at(0).rect().y, rows.at(1).rect().y, 0.5);
    CHECK(rows.at(2).rect().y > rows.at(0).rect().y);
    CHECK_NEAR(100, rows.at(0).rect().width, 0.5);
}
