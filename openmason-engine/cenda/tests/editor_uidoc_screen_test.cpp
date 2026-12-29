// UI documents that run in the editor (apps/editor uidoc/; OpenMason #210): elements, styles, scripts and graphs on their fixture, input, clips,
// and how the designer's stage follows edits and files. What they paint is in editor_uidoc_pictures. Skipped without the painting library.

#include "omui.hpp"
#include "uidoc/picture.hpp"
#include "uidoc/scrubber.hpp"
#include "uidoc/stage.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

constexpr ui::Metrics kFrame{800, 600, 1, 1};

ArchivePtr shared(author::Archive a) { return std::make_shared<const author::Archive>(std::move(a)); }
ArchivePtr sample(const char* name) { return shared(author::read_omui(read_file(fs::path(UI_DOCUMENTS) / name).value()).archive); }

NodePtr node(std::string id, std::string type, ui::ValueMap style = {}, ui::NodeList children = {}, ui::ValueMap props = {}) {
    auto n = std::make_shared<ui::Node>(*make_node(std::move(id), std::move(type)));
    n->style = std::move(style);
    n->children = std::move(children);
    n->props = std::move(props);
    return n;
}

ui::Binding bound(const char* target, const char* path) {
    ui::Binding b;
    b.target = target;
    b.path = path;
    return b;
}

author::Archive document(NodePtr root) {
    author::Archive a;
    a.manifest.document_id = "demo:ui/screen";
    a.manifest.layout_semantics = "flex-1";
    a.document.root = std::move(root);
    return a;
}

author::Archive two_boxes() {
    author::Archive a = document(node("root", "Box", {{"width", "100%"}, {"height", "100%"}}, {
        node("a", "Box", {{"width", 100}, {"height", 40}}, {node("text", "Label", {}, {}, {{"text", "Hello"}})}),
        node("b", "Button", {{"width", 50}, {"height", 30}})}));
    ui::Sheet sheet;
    sheet.id = "main";
    sheet.rules = {{"Button", {{"height", 20}, {"opacity", 0.5}}, {}}, {"Button:hover", {{"opacity", 1}}, {}}, {"#none", {{"opacity", 0}}, {}}};
    a.styles["main"] = sheet;
    a.document.style_sheets = {"main"};
    return a;
}

bool same(const ui::Rect& r, float x, float y, float w, float h) { return r == ui::Rect{x, y, w, h}; }

// --- A screen ----------------------------------------------------------------------------------------------------------

void elements() {
    const ArchivePtr doc = shared(two_boxes());
    Screen s(doc, {});
    s.layout({400, 300, 2, 1});
    CHECK(s.elements().size() == 4 && s.root().key() == "root" && !s.root().parent() && !s.find("nobody"));
    const Element a = s.find("a"), b = s.find("b");
    CHECK(same(a.rect(), 0, 0, 200, 80) && same(b.rect(), 0, 80, 100, 60));
    CHECK(a.parent() == s.root() && a == s.find("a") && s.root().children() == (std::vector<Element>{a, b}));
    CHECK(s.node(b) == doc->document.root->children[1].get() && s.widget(b) != nullptr && s.find("text").text("text") == "Hello");
    CHECK(b.style().number("opacity", 0) == 0.5 && b.visible() && !b.collapsed() && b.enabled() && !s.scripted());

    const StyleTrace t = s.trace(b);
    CHECK(t.rules.size() == 1 && t.rules[0].selector == "Button" && t.rules[0].sheet == "demo:ui/screen#main");
    CHECK(t.winners.at("height").layer == StyleTrace::Layer::inline_style && t.winners.at("opacity").rule == 0 && t.contributes(0));
    CHECK(t.overridden(0, "height") && !t.overridden(0, "opacity"));
    b.set_state("hover", true);
    s.update();
    CHECK(b.has_state("hover") && b.style().number("opacity", 0) == 1 && s.trace(b).rules.size() == 2);

    CHECK(s.hit(10, 90) == b);
    CHECK(s.hit_design(10, 10, [](const Element& e) { return e.type() == "Box"; }) == a);
    CHECK(s.select("Button") == std::vector<Element>{b});
    try {
        s.select("##");
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }

    CHECK(b.write_style("opacity", 0.25) && b.layer_style("local", "opacity") == ui::Value(0.25));
    b.clear_style("opacity");
    CHECK(b.layer_style("local", "opacity").is_null());

    // Another state of the document: who is still there goes on.
    author::Archive next = *doc;
    next.document.root = insert(remove(next.document.root, "a"), {"root", "", 0}, make_node("c", "Box"));
    const ui::ReloadReport r = s.reload(shared(next));
    CHECK(r.dropped == (std::vector<std::string>{"text", "a"}) && r.added == std::vector<std::string>{"c"});
    const Element again = s.find("b");
    CHECK(!a.alive() && !b.alive() && again != b && again.has_state("hover") && s.node(again)->type == "Button");
}

void frame(Screen& s, double seconds) {
    s.frame(seconds);
    s.update();
    s.sync_input();
    s.update();
}
void click(Screen& s, const char* key) {
    const ui::Rect r = s.find(key).rect();
    s.pointer_down(r.x + r.width / 2, r.y + r.height / 2);
    s.pointer_up(r.x + r.width / 2, r.y + r.height / 2);
    s.update();
}

std::unique_ptr<Screen> run(const ArchivePtr& doc, bool debug, std::vector<std::string>* requests = nullptr) {
    ScreenOptions o{.fixtures = Fixtures::of(*doc), .graph_debug = debug};
    if (requests != nullptr) o.request = [requests](const std::string& what) { requests->push_back(what); };
    auto s = std::make_unique<Screen>(doc, std::move(o));
    s->set_metrics(kFrame);
    s->update();
    return s;
}

// The same screen with handwritten Lua and as a graph (engine-ui's ScriptSampleTest and the tool's ScriptedPreviewTest, GraphPreviewTest).
void scripts(const char* name, bool graph) {
    const auto s = run(sample(name), graph);
    for (const uidoc::ScriptDiagnostic& d : s->script_diagnostics()) std::fprintf(stderr, "%s\n", d.text().c_str());
    CHECK(s->scripted() && s->script_state().scripted && s->script_diagnostics().empty() && s->script_state().memory > 0);
    CHECK(s->find("panel").style().number("opacity", 1) == 0);
    frame(*s, 0.5);
    CHECK(std::abs(s->find("panel").style().number("opacity", 0) - 1) < 1e-6 && s->find("online").style().is("display", "flex"));
    CHECK(!graph || s->focused().key() == "resume");
    click(*s, "resync");
    CHECK(s->find("status").text("text") == "Resyncing...");
    s->fixtures()->drain();
    frame(*s, 0.016);
    CHECK(s->find("status").text("text") == "Audited 12 chunks (1)" && s->fixtures()->calls().front().action == "stonebreak:network.resync");
    CHECK(s->has_debugger() == graph);
    if (graph) {
        CHECK(s->script_state().modules == std::vector<std::string>{"pause.graph.lua"} && s->graph_lua().contains("pause"));
        const Screen::GraphDebug d = s->graph_debug();
        CHECK(d.hits.at("pause#show_ok").count == 1 && d.values.at("pause#report.text") == ui::Value("Audited 12 chunks (1)") && !d.trace.empty());
        s->set_breakpoint("pause#show_ok", true);
        CHECK(s->graph_debug().breakpoints.contains("pause#show_ok"));
        click(*s, "resync");
        frame(*s, 0.016);
        const auto paused = s->graph_debug().paused;
        CHECK(paused.size() == 1 && paused[0].graph == "pause" && paused[0].node == "show_ok" && s->find("status").text("text") == "Resyncing...");
        if (!paused.empty()) CHECK(s->resume(paused[0].token));
        frame(*s, 0.016);
        CHECK(s->find("status").text("text") == "Audited 12 chunks (2)");
        s->clear_graph_history();
        CHECK(s->graph_debug().hits.empty());
    }
    click(*s, "resume");
    frame(*s, 0.25);
    frame(*s, 0.016);
    CHECK(s->fixtures()->calls().back().action == "stonebreak:screen.pause.resume");
}

// Data, held calls, what a script prints and asks for, and one that fails.
void fixtures() {
    author::Archive a = document(node("root", "Box", {{"width", "100%"}, {"height", "100%"}}, {node("name", "Label"), node("go", "Button", {{"width", 80}, {"height", 20}}), node("field", "TextField", {{"width", 80}, {"height", 20}})}));
    auto with = [&](const char* id, auto&& change) { a.document.root = replace(a.document.root, id, change); };
    with("name", [](ui::Node& n) { n.bindings = {bound("prop:text", "player.name")}; });
    a.manifest.host_apis = {{"demo:player", 1}, {"demo:missing", 2}};
    a.scripts["main"] = R"(
local M = {}
function M.on_open()
  print("open")
  ui.get("go"):on("click", function()
    ui.sound("demo:click")
    local ok, r = pcall(function() return ui.await(ui.action("demo:player.rename", { to = "Kim" })) end)
    print(ok, r)
    ui.close()
  end)
end
return M
)";
    a.document.code_behind = "main";
    a.editor[std::string(kFixtureEntry)] = author::Bytes(std::string(R"({"player": {"name": "Alex"}, "nobody": 1,
        "actions": {"demo:player.rename": {"params": {"to": "string"}, "pending": true}, "demo:player.fail": {"error": "no"}}})"));
    const ArchivePtr doc = shared(a);
    std::vector<std::string> requests;
    const auto s = run(doc, false, &requests);
    for (const uidoc::ScriptDiagnostic& d : s->script_diagnostics()) std::fprintf(stderr, "%s\n", d.text().c_str());
    frame(*s, 0.016);
    CHECK(s->find("name").text("text") == "Alex" && s->find("name").bound("prop:text"));
    CHECK(s->find("name").binding("prop:text")->state == ui::BindingStatus::State::kActive);
    CHECK(s->fixtures()->set("player", ui::Object{{"name", "Robin"}}) && !s->fixtures()->set("other", 1));
    s->update();
    CHECK(s->find("name").text("text") == "Robin");
    s->fixtures()->set("player", ui::DataState::failed("gone"));
    s->update();
    CHECK(s->find("name").text("text").empty() && s->find("name").binding("prop:text")->state == ui::BindingStatus::State::kFailed);
    try {
        s->fixtures()->set("player", ui::Value(3));
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }

    click(*s, "go");
    CHECK(requests == std::vector<std::string>{"ui.sound(demo:click)"} && s->fixtures()->held("demo:player.rename") == 1);
    CHECK(s->fixtures()->calls().back().args == ui::Value(ui::Object{{"to", "Kim"}}) && s->fixtures()->calls().back().site.element == "go");
    CHECK(s->fixtures()->release("demo:player.rename", "done") && !s->fixtures()->release("demo:player.rename", "done"));
    CHECK(s->fixtures()->drain() == 1);
    frame(*s, 0.016);
    CHECK(requests.back() == "ui.close()");
    const auto console = s->console();
    CHECK(console.size() == 2 && console[0].message == "open" && console[1].message.contains("done") && s->script_state().console_revision > 0);
    s->clear_console();
    CHECK(s->console().empty());

    // The gate: contracts it needs and roots nobody may see.
    author::Archive needy = a;
    needy.document.root = replace(needy.document.root, "go", [](ui::Node& n) { n.bindings = {bound("prop:tooltip", "nobody"), bound("prop:role", "unknown.x"), bound("prop:status", ".relative")}; });
    AssetsInUse assets(shared(needy), {});
    const auto lacks = s->fixtures()->activation(needy, assets);
    CHECK(lacks.size() == 2 && lacks[0].code == "UNDECLARED_HOST_API" && lacks[0].pointer == "/root/children/1/bindings/0/path" && lacks[1].code == "UNKNOWN_DATA_SOURCE");

    // Typing, and the clipboard documents share.
    s->focus(s->find("field"));
    CHECK(s->focused().key() == "field" && s->type("abc") && s->type(U'd') && s->find("field").text("text") == "abcd");
    CHECK(s->key_down('A', 2) && s->key_down('X', 2) && s->find("field").text("text").empty() && s->key_down('V', 2) && s->find("field").text("text") == "abcd");

    // A script that does not compile is a finding; the document still shows.
    author::Archive broken = a;
    broken.scripts["main"] = "local = 1";
    const auto shown = run(shared(broken), false);
    CHECK(shown->script_diagnostics().size() == 1 && shown->script_diagnostics()[0].code == "SYNTAX" && shown->find("name"));
    CHECK(script_limits(a).memory_limit == std::size_t{4} << 20 && script_limits(*sample("script/minigame.omui")).memory_limit == std::size_t{32} << 20);
}

void clips() {
    Screen s(shared(two_boxes()), {});
    s.layout(kFrame);
    ui::Clip c;
    c.id = "fade";
    c.duration = 2;
    c.tracks = {{"a", "style:opacity", {{0, 0, {}}, {2, 1, {}}}}};
    c.events = {{1, "middle"}};
    const auto opacity = [&] {
        s.update();
        return s.find("a").style().number("opacity", 1);
    };
    Scrubber t;
    t.attach(&s);
    t.show(c, 0.5);
    CHECK(opacity() == 0.25 && t.time() == 0.5 && !t.playing());
    t.play(c, false);
    s.advance_clock(0.5);
    CHECK(opacity() == 0.5 && t.time() == 1 && t.playing());
    t.pause();
    s.advance_clock(0.5);
    t.show(c, t.time());  // as the Timeline does every frame
    CHECK(opacity() == 0.5 && !t.playing());
    t.play(c, true);
    s.advance_clock(1.5);
    CHECK(std::abs(t.time() - 0.5) < 1e-9 && t.playing());
    t.play(c, false);
    s.advance_clock(5);
    CHECK(t.time() == 2 && !t.playing() && opacity() == 1);
    t.show(c, 1);
    t.release();
    CHECK(opacity() == 1 && s.find("a").layer_style("animation", "opacity").is_null());
}

// --- The stage ------------------------------------------------------------------------------------------------------------

struct Folder {
    fs::path path = fs::temp_directory_path() / ("editor_uidoc_screen_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Folder() { fs::create_directories(path / "UI/demo/ui"); }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

int painted(Stage& s, double seconds, bool force = false) {
    int times = 0;
    const bool shown = s.paint(80, 60, 1, 1, seconds, force, [&](int w, int h, const auto& draw) {
        const RasterSurface surface(w, h);
        draw(surface.get());
        ++times;
    });
    return shown ? times : -1;
}

void write_sheet(const Folder& folder, const char* width) {
    std::string error;
    const bool ok = write_file(folder.path / "UI/demo/ui/look.uss.json", std::string(R"({"id": "look", "rules": [{"selector": "Button", "style": {"min-width": )") + width + "}}]}", &error);
    CHECK(ok);
}

void stage() {
    const Folder folder;
    const ProjectContext project([&] { return folder.path; });
    author::Archive a = two_boxes();
    a.document.style_sheets.push_back("demo:ui/look");
    author::Dependency row;
    row.id = "demo:ui/look";
    row.kind = ui::DependencyKind::kStylesheet;
    a.dependencies.rows = {row};
    UiDocument doc(a, UiDocument::Origin::fresh);
    Stage s(doc, project);

    CHECK(painted(s, 0) == 1);
    painted(s, 0.01);  // the first layout marked everything
    CHECK(painted(s, 0.01) == 0 && painted(s, 0.01, true) == 1 && painted(s, 0.6) == 1);
    CHECK(s.mode() == Stage::Mode::design && s.error().empty() && s.fixtures() == nullptr);

    // A clip the Timeline poses shows at once, moving or not; one that stands still is not painted again and again.
    {
        const ui::Clip fade{.id = "fade", .duration = 1, .tracks = {{"a", "style:opacity", {{0, 1.0}, {1, 0.0}}}}, .events = {}};
        const auto opacity = [&] { return s.screen()->find("a").style().number("opacity", 1); };
        Scrubber t;
        t.attach(s.screen());
        for (const double time : {0.25, 0.5}) {
            t.show(fade, time);
            CHECK(painted(s, 0.01) == 1 && std::abs(opacity() - (1 - time)) < 1e-6);
        }
        painted(s, 0.01);  // what that layout marked
        for (int i = 0; i < 3; i++) {
            t.show(fade, 0.5);
            CHECK(painted(s, 0.01) == 0);
        }
        t.play(fade, false);
        for (int i = 0; i < 3; i++) CHECK(painted(s, 0.01) == 1);
        CHECK(std::abs(opacity() - 0.47) < 1e-6);
        t.release();
        CHECK(painted(s, 0.01) == 1 && opacity() == 1);
        painted(s, 0.01);
        CHECK(painted(s, 0.01) == 0);
    }

    // An edit goes into the screen that is there; other rows need another one.
    const std::uint64_t first = s.screen()->serial();
    CHECK(doc.execute({"Wider", [](Edit& e) { e.change("a", [](ui::Node& n) { n.style["width"] = 60; }); }}));
    CHECK(painted(s, 0.01) == 1 && s.screen()->serial() == first && s.screen()->find("a").rect().width == 60);

    // Forced and hidden only here, also through edits.
    s.force_state("b", "hover", true);
    s.hide({"a"});
    CHECK(painted(s, 0.01) == 1 && s.screen()->find("b").has_state("hover") && !s.screen()->find("a").visible() && s.forced_states("b").contains("hover"));
    s.clear_forced_states();
    s.hide({});
    CHECK(painted(s, 0.01) == 1 && !s.screen()->find("b").has_state("hover") && s.screen()->find("a").visible() && s.all_forced_states().empty());
    CHECK(doc.archive().document.root->children[1]->style.size() == 2);

    // A sheet that was nowhere appears in the project, then changes.
    std::vector<fs::path> changed;
    s.on_files_changed = [&](const std::vector<fs::path>& files) {
        changed = files;
        s.assets_changed();
    };
    CHECK(painted(s, 1) == 1 && changed.empty());
    write_sheet(folder, "70");
    painted(s, 1);
    CHECK(changed == std::vector<fs::path>{folder.path / "UI/demo/ui/look.uss.json"});
    painted(s, 0.01);
    CHECK(s.screen()->serial() != first && s.screen()->find("b").rect().width == 70);
    painted(s, 1);
    changed.clear();
    write_sheet(folder, "75.5");
    painted(s, 1);
    painted(s, 0.01);
    CHECK(changed.size() == 1 && s.screen()->find("b").rect().width == 75.5f + 0.5f);

    // Preview: time and scripts run, and nothing of it stays.
    s.set_mode(Stage::Mode::preview);
    CHECK(s.screen() != nullptr && s.fixtures() != nullptr && s.activation().empty() && painted(s, 0.01) == 1 && painted(s, 0.01) == 1);
    const PreviewInput input{*s.screen(), 100, 50, 2};
    CHECK(input.pointer_move(110, 140, true) && !input.wants_keyboard());
    CHECK(s.screen()->find("b").has_state("hover") && !input.pointer_move(0, 0, false) && !s.screen()->find("b").has_state("hover"));
    CHECK(!input.pointer_button(110, 140, false, 0, true, 0) && input.pointer_button(110, 140, true, 0, true, 0));
    s.screen()->find("a").write_style("width", 5);
    s.set_mode(Stage::Mode::design);
    painted(s, 0.01);
    CHECK(s.screen()->find("a").rect().width == 60 && doc.revision() == 1);

    CHECK(layout_key('Y', "z") == 'Z' && layout_key(265, nullptr) == 265 && layout_key('A', "\xC3\xA4") == 'A' && layout_key(';', ";") == ';');
}

// Which data a preview gets: the file beside the document, the one in it, the game's.
void stage_fixtures() {
    const Folder folder;
    const ProjectContext project([&] { return folder.path; });
    author::Archive a = document(node("root", "Box", {{"width", "100%"}, {"height", "100%"}}));
    a.manifest.host_apis = {{"demo:player", 1}};
    const fs::path file = folder.path / "UI/demo/ui/screen.omui";
    const auto name_of = [&](author::Archive now) {
        std::string error;
        CHECK(write_file(file, author::write_omui(now), &error));
        UiDocument doc(file);
        Stage s(doc, project, {.fixture = [](const author::Archive&) { return std::optional(StageGame::Fixture{R"({"player": {"name": "game"}})", "demo"}); }});
        s.set_mode(Stage::Mode::preview);
        if (!s.error().empty()) return s.error();
        const auto state = s.fixtures()->state("player");
        return state ? *state->value.field("name")->string() : std::string("none");
    };
    CHECK(name_of(a) == "game");
    a.editor[std::string(kFixtureEntry)] = author::Bytes(std::string(R"({"player": {"name": "own"}})"));
    CHECK(name_of(a) == "own");
    std::string error;
    CHECK(write_file(folder.path / "UI/demo/ui/screen.omui.fixture.json", R"({"player": {"name": "beside"}})", &error));
    CHECK(name_of(a) == "beside");
    CHECK(write_file(folder.path / "UI/demo/ui/screen.omui.fixture.json", "{", &error));
    CHECK(name_of(a).starts_with("fixture screen.omui.fixture.json: "));
}

void look() {
    author::Archive a = document(node("root", "Box", {{"width", "100%"}, {"height", "100%"}, {"-sb-surface", "demo:wood"}},
                                      {node("p", "DrawProvider", {{"width", 20}, {"height", 20}}, {}, {{"provider", "demo:item"}}), node("q", "DrawProvider", {{"width", 20}, {"height", 20}}, {}, {{"provider", "demo:none"}})}));
    std::vector<std::string> drawn;
    ScreenOptions o;
    o.look.draw = [&](const HostDrawing& d) {
        drawn.push_back(d.element.key() + " " + d.name);
        if (d.name == "demo:item") throw std::runtime_error("no such item");
        if (d.name == "demo:wood") clear(d.surface, 0xFF806040);
        return d.name == "demo:wood";
    };
    Screen s(shared(a), std::move(o));
    const auto picture = picture_of(s, {40, 60, 1, 1});
    CHECK(drawn == (std::vector<std::string>{"root demo:wood", "p demo:item", "q demo:none"}) && picture.pixels[0] == 0x80 && picture.pixels[2] == 0x40);
    CHECK(s.diagnostics().size() == 2 && s.diagnostics()[0].message.contains("no such item"));
    CHECK(thumbnail_of(author::write_omui(two_boxes()), {}).width == 640);
}

}  // namespace

int main() {
    if (!paint_problem().empty()) {
        std::printf("skipped: %s\n", paint_problem().c_str());
        return 0;
    }
    try {
        elements();
        scripts("script/scripted_pause.omui", false);
        scripts("script/graph_pause.omui", true);
        fixtures();
        clips();
        stage();
        stage_fixtures();
        look();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return failures == 0 ? 0 : 1;
}
