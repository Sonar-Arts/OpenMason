// Scripted components inside the rows of a list bound to host data: their code-behind starts with the row, stops when the row goes, and starts
// over when a virtualized row is recycled for another item, so that the next item never sees the last one's module state, handlers or tasks.
#include "ui_doc_rig.hpp"

#include <algorithm>

using namespace doc_rig;

static const std::string CARD = "t:ui/card";

// A card that remembers being picked in a module global, and whose on_open waits on a long sleep: a recycled card must neither remember the
// pick nor ever wake.
static Doc card() {
    return component(CARD, box("frame").style("width", 100).style("height", 20).kids(label("title", "")), contract({})).with_code(R"(
        function on_open(ui)
          ui.log("open " .. ui.root.key .. " picked=" .. tostring(picked))
          ui.root:on("click", function()
            picked = true
            ui.log("picked " .. ui.root.key)
          end)
          ui.await(ui.sleep(5))
          ui.log("woke " .. ui.root.key)
        end
        function on_close(ui)
          ui.log("close " .. ui.root.key .. " picked=" .. tostring(picked))
        end
    )", "card");
}

// item_height 0 = every item gets a row; else a 100 px virtualized window.
static Doc list_screen(int item_height) {
    const N view = node("list", "ListView").style("height", 100).prop("itemHeight", item_height).bind("prop:items", "inventory")
                       .kids(box("row").kids(inst("card", CARD), label("name", "?").bind("prop:text", ".name")));
    return declare(screen("t:ui/list", box("root").style("width", 400).style("height", 300)
                              .kids(node("trim", "Button").name("trim").style("width", 100).style("height", 30), view)),
                   list("ui-data", "ui-input", "ui-l10n"), list("stonebreak:inventory@1"));
}

struct Inventory {
    Host host;
    Host::Root& inv = host.cell("inventory", type_list(type_object("id", "string", "name", "string"), "id"), arr(), {.contract = "stonebreak:inventory"});

    explicit Inventory(int items) {
        fill(items);
        // Trims the list at once, from inside the script's call (a host that answers synchronously).
        host.action("stonebreak:inventory.trim", type_object(), [this](const Call&) -> std::optional<Value> {
            fill(1);
            return Value();
        }, {.contract = "stonebreak:inventory"});
    }
    void fill(int n) {
        Array items;
        for (int i = 0; i < n; i++) items.push_back(obj("id", "s" + std::to_string(i), "name", "item" + std::to_string(i)));
        inv.set_all(items);
    }
};

static Context with_card() { return fixed_text().with_component(card()); }

static Element row(ScriptRig& rig, std::size_t i) {
    std::vector<Element> rows;
    for (const Element& c : rig.el("list").children()) if (!c.children().empty()) rows.push_back(c);
    return rows.at(i);
}
static std::string card_key(ScriptRig& rig, std::size_t i) { return row(rig, i).children().at(0).key(); }
static int modules(ScriptRig& rig) { return static_cast<int>(texts(rig.about("modules")).size()); }
static int count(ScriptRig& rig, const std::string& prefix) {
    const Strings log = rig.log();
    return static_cast<int>(std::ranges::count_if(log, [&](const std::string& l) { return l.starts_with(prefix); }));
}
static bool logged(ScriptRig& rig, const std::string& line) {
    const Strings log = rig.log();
    return std::ranges::find(log, line) != log.end();
}

CASE(component_scripts_in_rows_start_with_their_rows_and_stop_when_they_go) {
    Inventory h(3);
    ScriptRig rig(list_screen(0), with_card(), &h.host);
    CHECK_EQ(3, modules(rig));
    CHECK_EQ(3, count(rig, "open "), show(rig.log()));
    CHECK(logged(rig, "open " + card_key(rig, 0) + " picked=nil"));
    const std::string last = card_key(rig, 2);

    h.fill(5);  // two more items: two more rows
    rig.frame(0.016);
    CHECK_EQ(5, modules(rig));
    CHECK_EQ(5, count(rig, "open "));

    h.fill(2);  // three rows go
    rig.frame(0.016);
    CHECK_EQ(2, modules(rig));
    CHECK_EQ(3, count(rig, "close "), show(rig.log()));
    CHECK(logged(rig, "close " + last + " picked=nil"));
    CHECK_EQ(2, rig.about("pending"), "only the two remaining cards' sleeps are pending");
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
}

CASE(a_recycled_rows_script_starts_over_for_its_new_item) {
    Inventory h(50);
    ScriptRig rig(list_screen(20), with_card(), &h.host);
    rig.frame(0.016);
    const int realized = modules(rig);
    CHECK(realized > 1 && realized < 50, "only the window's rows run scripts: " + show(realized));
    // The second row: after a one-line scroll the first row sits in the overscan line above
    // the view, where no click reaches it.
    const std::string first = card_key(rig, 1);
    CHECK_EQ("item1", rig.text(row(rig, 1).children().at(1).key()));
    rig.click(first + "/frame");
    CHECK(logged(rig, "picked " + first), show(rig.log()));

    rig.el("list").scroll_to(0, 40);  // past the overscan line: the second row now shows item2
    rig.frame(0.016);
    CHECK_EQ("item2", rig.text(row(rig, 1).children().at(1).key()));
    CHECK_EQ(card_key(rig, 1), first, "the row and its card element were recycled, not rebuilt");
    CHECK(logged(rig, "close " + first + " picked=true"), "item1's script closed: " + show(rig.log()));
    CHECK_EQ(2, count(rig, "open " + first + " "), show(rig.log()));
    // Scrolling one row recycles every row of the window; the card's new context
    // opened after its old one closed, with fresh module state.
    const Strings log = rig.log();
    const auto closed = std::ranges::find(log, "close " + first + " picked=true");
    CHECK(std::find(closed, log.end(), "open " + first + " picked=nil") != log.end(), "item2's script starts with fresh module state: " + show(log));
    CHECK_EQ(realized, modules(rig), "one context per realized row, still");

    rig.click(first + "/frame");  // the old click handler is gone: one pick, from the new context
    CHECK_EQ(2, count(rig, "picked " + first), show(rig.log()));
    rig.frame(6);  // every sleep that is still pending wakes; item1's was cancelled with its context
    CHECK_EQ(realized, count(rig, "woke "), show(rig.log()));
    CHECK(rig.diagnostics().empty(), show(rig.diagnostics()));
}

CASE(rows_a_scripts_call_removes_close_when_that_call_returns) {
    Inventory h(3);
    const Doc doc = list_screen(0).with_code(R"(
        function on_open(ui)
          ui.get("trim"):on("click", function()
            ui.await(ui.action("stonebreak:inventory.trim"))
          end)
        end
    )");
    ScriptRig rig(doc, with_card(), &h.host);
    CHECK_EQ(4, modules(rig), "the screen + three cards");
    const Rect trim = rig.el("trim").rect();
    rig.ui.pointer_down(trim.x + 5, trim.y + 5);
    rig.ui.pointer_up(trim.x + 5, trim.y + 5);  // no layout: no other settle point
    CHECK_EQ(2, count(rig, "close "), "closed as the handler's call returned: " + show(rig.log()));
    CHECK_EQ(2, modules(rig));
    for (const ScriptDiagnostic& d : rig.diagnostics()) CHECK(d.severity != "ERROR", show(d));
}
