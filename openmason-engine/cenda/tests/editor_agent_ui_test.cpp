// The ui_* tools: calls recorded from the Java editor, and what it cannot show.
#include "editor_agent_uifx.hpp"

using namespace agent_test;

#ifndef MASON_EDITOR_PAINT
int main() { return 0; }  // no document can run here
#else

namespace {

struct Uis final : HeadlessUis {
    using HeadlessUis::HeadlessUis;
    std::function<void(uidoc::UiDocument&)> typed;  // text that waits in a panel
    bool refuses = false;
    int shown = 0;

    bool unsaved(const uidoc::UiDocument& d) override { return typed || d.unsaved(); }
    void settle(uidoc::UiDocument& d) override {
        if (typed) std::exchange(typed, nullptr)(d);
    }
    bool complete(uidoc::UiDocument& d) override {
        settle(d);
        if (refuses) d.message = "Not saved: its graphs: no";
        return !refuses;
    }
    void show() override { ++shown; }
};

struct World : UiFxHome {
    OneProject projects{*this};
    Uis uis{*this};
    HeadlessFx fx{*this};
    ToolBox box;

    explicit World(const std::string& name) : UiFxHome(name) {
        const Services s{.main = main, .files = files, .projects = &projects, .uis = &uis, .fx = &fx};
        box.add(project_tools(s));
        box.add(ui_tools(s));
        box.add(fx_tools(s));
    }
    Value ask(const std::string& tool, Object args) { return call(box, tool, args); }
};

void replay(const std::string& name, WritePolicy policy = WritePolicy::never_ask) {
    World w(name);
    w.policy = policy;
    Replay(w.box, w.home).run(fixtures() / (name + ".json"));
}

// What somebody typed and did not apply comes before an agent's edit, and into the file; graphs their document refuses hold a save back.
void test_typed() {
    World w("ui-typed");
    w.open_project();
    w.ask("ui_new", {{"id", "demo:ui/a"}});
    CHECK(w.uis.shown == 1);
    const auto type = [&](const char* text) {
        w.uis.typed = [text](uidoc::UiDocument& d) { d.execute({"Edit script", [text](uidoc::Edit& e) { e.doc.scripts["main"] = text; }}); };
    };
    type("return 1");
    CHECK(w.ask("ui_ops", {{"ops", Array{Object{{"op", "set_script"}, {"id", "main"}, {"source", "return 2"}}}}})["value"]["ok"].as_bool(false));
    const auto d = w.uis.documents().active();
    CHECK(d->archive().scripts.at("main") == "return 2" && d->steps().undo_labels().size() == 2);
    type("return 3");
    w.uis.refuses = true;
    CHECK(w.ask("ui_save", {})["error"].as_string() == "Not saved: its graphs: no" && d->path().empty());
    w.uis.refuses = false;
    CHECK(w.ask("ui_save", {})["value"]["dirty"].as_bool(true) == false && d->archive().scripts.at("main") == "return 3");
    type("return 4");
    CHECK(w.ask("ui_close", {})["error"].as_string().contains("unsaved changes"));
    CHECK(w.ask("ui_close", {{"discard", true}})["value"]["recovery"].string());
    CHECK(w.uis.documents().recovery().slots().size() == 1);
}

// Asked for on a tool's thread, answered on the editor's: a "no" is an answer, and nothing is written.
void test_asked() {
    World w("ui-asked");
    w.open_project();
    w.ask("ui_new", {{"id", "demo:ui/a"}});
    std::atomic<bool> done = false;
    Value no, yes;
    std::thread agent([&] {
        no = w.ask("ui_save_as", {{"prompt", true}});
        yes = w.ask("ui_export", {{"prompt", true}});
        done = true;
    });
    int asked = 0;
    std::shared_ptr<const void> seen;
    while (!done) {
        w.main.pump();
        if (const auto p = w.sheet.pending(); p && p->id != seen) {
            seen = p->id;
            CHECK(p->question.name == "a" && !p->question.details.empty());
            if (asked++ == 0) w.sheet.answer({SaveSheetAnswer::Status::declined, {}});
            else w.sheet.answer({SaveSheetAnswer::Status::saved, w.project() / "Exports/a.sbui"});
        }
    }
    agent.join();
    CHECK(asked == 2 && no["value"]["reason"].as_string() == "user_declined" && w.uis.documents().active()->path().empty());
    CHECK(yes["value"]["promptedUser"].as_bool(false) && fs::exists(w.project() / "Exports/a.sbui") && fs::exists(w.project() / "Exports/a.report.json"));
}

// What an agent runs stands still between its calls; what somebody else runs goes on, also when an agent asks about it.
void test_held() {
    World w("ui-held");
    w.open_project();
    w.ask("ui_new", {{"id", "demo:ui/a"}});
    uidoc::Stage& stage = w.uis.stage(*w.uis.documents().active());
    stage.set_mode(uidoc::Stage::Mode::preview);
    w.ask("ui_preview", {});
    CHECK(!stage.held());
    w.ask("ui_preview", {{"mode", "preview"}});
    CHECK(stage.held());
    stage.hold(false);  // somebody clicked
    w.ask("ui_preview_input", {{"events", Array{Object{{"type", "key"}, {"key", "Tab"}}}}});
    CHECK(stage.held());
    w.ask("ui_preview", {{"mode", "design"}});
    CHECK(!stage.held());
}

}  // namespace

int main() {
    replay("ui");
    replay("ui_files");
    replay("ui_policy", WritePolicy::ask_never_in_project);
    if (kSameNumbers) replay("ui_preview");
    test_typed();
    test_held();
    test_asked();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
#endif
