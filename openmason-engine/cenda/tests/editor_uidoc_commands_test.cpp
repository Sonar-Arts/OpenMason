// Commands over UI documents (apps/editor uidoc/; OpenMason #210): what each does to a document, what it refuses and why, and that one
// step takes it back. The pause menu of a game is what is worked on.

#include "assets.hpp"
#include "core/files.hpp"
#include "uidoc/animation_commands.hpp"
#include "uidoc/clipboard.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/override_commands.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(...)                                                                 \
    do {                                                                           \
        if (!(__VA_ARGS__)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            ++failures;                                                            \
        }                                                                          \
    } while (0)

struct Doc : UiDocument {
    Doc() : UiDocument(fs::path(UI_DOCUMENTS "/omui/pause_menu.omui")) {}
    explicit Doc(author::Archive a) : UiDocument(std::move(a), Origin::fresh) {}

    const author::Archive original = archive();
    bool untouched() const { return same(archive(), original); }
    const ui::Node& node(std::string_view id) const {
        static const ui::Node none;
        const ui::Node* n = find(root(), id);
        return n == nullptr ? none : *n;
    }
    bool has(std::string_view id) const { return find(root(), id) != nullptr; }
    Keys children(std::string_view id) const {
        Keys out;
        for (const NodePtr& c : node(id).children) out.push_back(c->id);
        return out;
    }
    std::size_t steps_done() const { return steps().undo_labels().size(); }
    bool undo() { return history().undo(); }
    // Refused with that message, and nothing changed.
    bool refuses(const Command& c, std::string_view why) {
        const std::uint64_t before = revision();
        const bool ok = !execute(c) && message == why && revision() == before;
        if (!ok) std::fprintf(stderr, "  \"%s\"\n", message.c_str());
        return ok;
    }
};

author::Archive blank(bool component) {
    author::Archive a;
    a.manifest = new_manifest("test:ui/blank", component, "Blank");
    a.document.root = make_node("root", "Box");
    return a;
}

bool valid(const author::Archive& a) {
    ui::Findings found;
    author::validate(a, found);
    for (const auto& f : found.list) if (f.is_error()) std::fprintf(stderr, "  %s %s\n", f.pointer.c_str(), f.message.c_str());
    return !found.has_errors();
}

bool unique_ids(const ui::Node& root) {
    const Keys all = ids(root);
    return Names(all.begin(), all.end()).size() == all.size();
}

bool declares(const author::Archive& a, std::string_view feature) { return std::ranges::find(a.manifest.features, feature) != a.manifest.features.end(); }

// --- Elements ---------------------------------------------------------------------------------------------------

void create_and_delete() {
    Doc d;
    CHECK(!d.unsaved());
    CHECK(d.execute(create_node("Label", end_of("panel"))) && d.primary() == "label" && d.has("label") && d.unsaved());
    CHECK(d.steps().undo_label() == "Add Label");

    d.select({"title", "label"});
    CHECK(d.execute(delete_nodes(d.selection())) && !d.has("title") && !d.has("label"));
    CHECK(d.selection() == Keys{"panel"} && d.steps().undo_label() == "Delete 2 elements");
    CHECK(d.undo() && d.has("title") && d.selection() == (Keys{"title", "label"}));
    CHECK(d.undo() && d.untouched() && !d.unsaved());
    CHECK(d.history().redo() && d.history().redo() && !d.has("title") && d.unsaved());

    CHECK(d.execute(create_node("Label", child_at("panel", 0), [](ui::Node& n) { n.props.emplace("text", "Hi"); })));
    CHECK(d.children("panel").front() == "label" && *d.node("label").props.at("text").string() == "Hi");
}

void refusals_of_elements() {
    Doc d;
    CHECK(d.refuses(delete_nodes({"root"}), "The root element cannot be deleted"));
    CHECK(d.refuses(delete_nodes({"quit/button"}), "Nothing to delete (component internals are reset, not deleted)"));
    CHECK(d.refuses(move_nodes({"quit/button"}, end_of("panel")), "Nothing to move (component internals stay inside their component)"));
    CHECK(d.refuses(move_nodes({"root"}, end_of("panel")), "The root element cannot be moved"));
    CHECK(d.refuses(move_nodes({"panel"}, end_of("panel")), "Cannot move panel into itself"));
    CHECK(d.refuses(move_nodes({"panel"}, end_of("title")), "Label 'title' cannot hold children"));
    CHECK(d.refuses(create_node("Label", end_of("quit")), "Instance 'quit' cannot hold children"));
    CHECK(d.refuses(create_node("Label", {"title", "icon", 0}), "Label 'title' cannot hold slot content"));
    CHECK(d.refuses(create_node("Label", end_of("nobody")), "No element 'nobody' in the document"));
    CHECK(d.refuses(insert_node("Insert", make_node("title", "Label"), end_of("panel")), "Element id 'title' is already used"));
    CHECK(d.refuses(duplicate({"root"}), "Select elements to duplicate (the root cannot be)"));
    CHECK(d.refuses(wrap({"title"}, "Label"), "Label cannot hold children"));
    CHECK(d.refuses(wrap({"root"}, "Box"), "Select elements other than the root to wrap"));
    CHECK(d.refuses(wrap({"title", "quit_icon"}, "Box"), "Only siblings can be wrapped together"));
    CHECK(d.refuses(reorder("root", 1), "The root has no siblings"));
    CHECK(d.untouched() && !d.history().can_undo());
}

void several_as_one_step() {
    Doc d;
    CHECK(d.execute(compound("Wrap and style", {wrap({"resume", "statistics"}, "Box"), set_style({"box"}, "flex-direction", "row")})));
    CHECK(d.children("box") == (Keys{"resume", "statistics"}) && d.node("box").style.at("flex-direction") == ui::Value("row"));
    CHECK(d.steps().undo_labels() == std::vector<std::string>{"Wrap and style"} && d.selection() == Keys{"box"});
    CHECK(d.undo() && d.untouched());
    CHECK(d.refuses(compound("Bad", {set_style({"title"}, "color", "#FF0000"), delete_nodes({"root"})}), "The root element cannot be deleted"));
}

void moving() {
    Doc d;
    const auto bindings = d.node("resync").bindings.size();
    CHECK(d.execute(move_nodes({"quit"}, child_at("root", 0))) && d.steps().undo_label() == "Move quit");
    CHECK(locate(d.root(), "quit") == (Place{"root", "", 0}) && d.node("resync").bindings.size() == bindings);
    CHECK(list_of(d.node("quit"), "icon").front()->id == "quit_icon");
    CHECK(d.undo() && locate(d.root(), "quit")->parent == "panel");

    // The place counts as the list was, with what moves still in it.
    const Keys before = d.children("panel");
    const int quit = locate(d.root(), "quit")->index;
    CHECK(d.execute(move_nodes({"title"}, child_at("panel", quit))));
    CHECK(locate(d.root(), "title")->index == quit - 1 && locate(d.root(), "quit")->index == quit);
    CHECK(d.undo() && d.execute(move_nodes({before[1], before[0]}, end_of("panel"))));
    Keys after(before.begin() + 2, before.end());
    after.insert(after.end(), {before[0], before[1]});
    CHECK(d.children("panel") == after && d.selection() == (Keys{before[0], before[1]}));

    CHECK(d.undo() && d.execute(reorder_to_end("title", true)) && d.children("panel").back() == "title" && d.steps().undo_label() == "Bring to Front");
    CHECK(d.execute(reorder("title", -1)) && locate(d.root(), "title")->index == static_cast<int>(before.size()) - 2);
    CHECK(d.execute(reorder("title", 5)) && d.children("panel").back() == "title" && d.steps().undo_label() == "Bring Forward");
    const std::size_t done = d.steps_done();
    CHECK(d.execute(reorder("title", 1)) && d.steps_done() == done);  // it is there: no step
    CHECK(d.execute(reorder_to_end("title", false)) && d.children("panel") == before);
}

void duplicating() {
    Doc d;
    CHECK(d.execute(duplicate({"quit"})) && d.primary() == "quit_2");
    const ui::Node& copy = d.node("quit_2");
    CHECK(copy.name != d.node("quit").name && copy.instance->slots.at("icon").front()->id != "quit_icon");
    CHECK(unique_ids(d.root()) && locate(d.root(), "quit_2")->index == locate(d.root(), "quit")->index + 1);
    CHECK(copy.instance->overrides.size() == d.node("quit").instance->overrides.size());
    CHECK(valid(d.archive()));
}

void fields() {
    Doc d;
    for (const int width : {500, 510, 520}) CHECK(d.execute(set_style({"panel"}, "width", width)));
    CHECK(d.steps_done() == 1 && d.steps().undo_label() == "Set width");
    d.end_interaction();
    CHECK(d.execute(set_style({"panel"}, "width", 530)) && d.steps_done() == 2);
    CHECK(d.undo() && d.node("panel").style.at("width") == ui::Value(520) && d.undo() && d.untouched());

    CHECK(d.execute(set_style({"panel", "title"}, {{"width", 10}, {"height", ui::Value()}}, "Size")) && d.node("title").style.at("width") == ui::Value(10));
    CHECK(!d.node("panel").style.contains("height") && d.steps().undo_label() == "Size");
    CHECK(d.execute(set_style({"title"}, "width", std::nullopt)) && !d.node("title").style.contains("width") && d.steps().undo_label() == "Reset width");

    CHECK(d.execute(set_classes("title", {"b", "a", "b"})) && d.node("title").classes == (std::vector<std::string>{"a", "b"}));
    CHECK(d.refuses(set_classes("title", {"1x"}), "'1x' is not a valid class name"));
    CHECK(d.execute(set_data_source("title", "session")) && d.node("title").data_source == "session");
    CHECK(d.execute(set_binding("title", "style:color", ui::Binding{"style:color", ".color", {}, {}})));
    CHECK(d.execute(set_binding("title", "prop:text", ui::Binding{"prop:text", ".name", {}, {}})) && d.steps().undo_label() == "Bind prop:text");
    CHECK(d.node("title").bindings.front().target == "prop:text" && d.node("title").bindings.size() == 2);  // sorted, as a file has them
    CHECK(d.execute(set_binding("title", "prop:text", std::nullopt)) && d.node("title").bindings.size() == 1 && d.steps().undo_label() == "Unbind prop:text");
}

void saving() {
    Doc d;
    CHECK(d.execute(set_prop({"title"}, "text", "Paused")));
    d.history().mark_saved();
    CHECK(!d.unsaved() && d.execute(set_prop({"title"}, "text", "Paused!")) && d.unsaved() && d.steps_done() == 2);  // never into a saved step
    CHECK(d.undo() && !d.unsaved() && d.undo() && d.unsaved() && d.history().redo() && !d.unsaved());

    Doc many;
    for (std::size_t i = 0; i <= UiHistory::kMost; i++) {
        many.execute(set_prop({"title"}, "text", "v" + std::to_string(i)));
        many.end_interaction();
    }
    while (many.undo()) {
    }
    CHECK(many.unsaved());  // the first change can no longer be undone
    many.history().mark_saved();
    CHECK(!many.unsaved());
}

void features() {
    Doc d;
    CHECK(!declares(d.archive(), author::feature::kScroll));
    CHECK(d.execute(create_node("ScrollView", end_of("panel"))) && declares(d.archive(), author::feature::kScroll));
    CHECK(d.execute(set_prop({"title"}, "tooltip", "hi")) && declares(d.archive(), author::feature::kInput));
    CHECK(d.undo() && d.undo() && d.archive().manifest.features == d.original.manifest.features);
}

void renaming() {
    Doc d;
    CHECK(d.execute(rename_node("panel", " main_panel ")) && d.node("panel").name == "main_panel");
    CHECK(d.archive().styles.at("pause").rules[1].selector.contains("#main_panel"));
    CHECK(d.refuses(rename_node("title", "main_panel"), "Another element is already named 'main_panel'"));
    CHECK(d.refuses(rename_node("title", "bad name"), "'bad name' is not a valid name (letters, digits, _ and -)"));
    CHECK(d.undo() && d.untouched());
    CHECK(d.execute(rename_node("panel", "  ")) && d.node("panel").name.empty() && d.archive().styles.at("pause").rules[1].selector.contains("#panel"));
}

// --- Components --------------------------------------------------------------------------------------------------

void overrides() {
    Doc d;
    CHECK(d.execute(override_style("resume/button", {{"width", 300}}, "w")) && d.steps().undo_label() == "w");
    const auto of = [&](std::string_view id) -> const std::vector<ui::Override>& { return d.node(id).instance->overrides; };
    CHECK(of("resume").front().target == "button" && of("resume").front().style.at("width") == ui::Value(300));
    CHECK(d.execute(override_prop("resume/button/a", "text", "x")) && d.steps().undo_label() == "Override text");
    CHECK(d.execute(override_classes("resume/aside", {"b", "a"}, {}))  && of("resume").front().target == "aside");  // sorted
    CHECK(overrides_under(*d.node("resume").instance, "button").size() == 2 && overrides_under(*d.node("resume").instance, "").size() == 3);
    CHECK(d.execute(override_prop("resume/button/a", "text", std::nullopt)) && of("resume").size() == 2);  // nothing left of it
    CHECK(d.execute(reset_override("resume/aside")) && d.execute(reset_override("resume/button")) && of("resume").empty());
    CHECK(d.steps().undo_label() == "Reset resume/button to source");
    CHECK(d.execute(set_param("resume", "label", "Continue")) && *d.node("resume").instance->params.at("label").string() == "Continue");
    CHECK(d.refuses(reset_override("title/inner"), "title is not a component instance"));
    CHECK(d.refuses(reset_override("title"), "title is not inside a component instance"));
    const auto t = override_target("a/b/c");
    CHECK(t && t->instance == "a" && t->target == "b/c" && !override_target("a"));
}

void component_contract() {
    Doc screen;
    CHECK(screen.refuses(set_component_slot("s", "root"), "Only a component document has parameters, events and slots; '" + screen.id() + "' is a screen"));

    Doc d(blank(true));
    const auto params = [&] {
        Keys out;
        for (const ui::Param& p : d.archive().document.component->params) out.push_back(p.name);
        return out;
    };
    CHECK(d.execute(set_component_param("a", ui::ValueType::kString, "x")) && d.execute(set_component_param("b", ui::ValueType::kInt, 2)));
    CHECK(d.execute(set_component_param("c", ui::ValueType::kBool, std::nullopt, 0)) && params() == (Keys{"c", "a", "b"}));
    CHECK(d.execute(set_component_param("a", ui::ValueType::kNumber, 1.5)) && params() == (Keys{"c", "a", "b"}));  // keeps its place
    CHECK(d.execute(set_component_param("a", ui::ValueType::kNumber, 1.5, 9)) && params() == (Keys{"c", "b", "a"}));
    CHECK(d.refuses(set_component_param("b", ui::ValueType::kInt, "x"), "The default of parameter 'b' is not a int"));
    CHECK(d.refuses(set_component_param("1b", ui::ValueType::kInt, 1), "'1b' is not a valid parameter name (letter or _, then letters, digits, _ -; at most 64)"));
    CHECK(d.execute(remove_component_param("c")) && d.refuses(remove_component_param("c"), "This component has no parameter 'c'"));

    CHECK(d.execute(set_component_event("pressed", {{"at", ui::ValueType::kInt}})));
    CHECK(d.execute(set_component_event("pressed", {})));
    CHECK(d.archive().document.component->signals.size() == 1 && d.archive().document.component->signals[0].args.empty());
    CHECK(d.refuses(set_component_event("x", {{"a"}, {"a"}}), "Event 'x' lists argument 'a' twice"));
    CHECK(d.execute(remove_component_event("pressed")) && d.refuses(remove_component_event("pressed"), "This component has no event 'pressed'"));

    CHECK(d.execute(set_component_slot("icon", "root")) && d.archive().document.component->slots[0].host == "root");
    CHECK(d.refuses(set_component_slot("icon", "x"), "Slot 'icon' needs an element of this component as its host; there is no 'x'"));
    CHECK(d.execute(remove_component_slot("icon")) && d.refuses(remove_component_slot("icon"), "This component has no slot 'icon'"));
    CHECK(d.refuses(set_component_slot("", "root"), "'' is not a valid slot name (letter or _, then letters, digits, _ -; at most 64)"));
}

void instances() {
    Doc d;
    const std::string button = "stonebreak:ui/components/stone_button";
    CHECK(d.execute(add_instance(button, {}, end_of("panel"))) && d.primary() == "stone_button" && d.steps().undo_label() == "Add stone_button");
    CHECK(d.node("stone_button").instance->component == button && d.node("stone_button").type == "Instance");
    CHECK(d.refuses(add_instance("a:b", {}, end_of("panel")), "Component a:b is not a dependency of this document"));

    author::Dependency row;
    row.id = "a:b";
    row.kind = ui::DependencyKind::kComponent;
    CHECK(d.execute(add_instance("a:b", {row}, end_of("panel"))) && d.archive().dependencies.rows.front().id == "a:b" && d.primary() == "b");
    const std::size_t rows = d.archive().dependencies.rows.size();
    CHECK(d.execute(ensure_dependency(row)) && d.archive().dependencies.rows.size() == rows);
}

// --- Sheets, scripts, graphs, hosts -----------------------------------------------------------------------------

void sheets() {
    Doc d;
    const auto rules = [&]() -> const std::vector<ui::Rule>& { return d.archive().styles.at("pause").rules; };
    const std::size_t first = rules().size();
    CHECK(d.execute(add_rule("pause", "Button.primary:hover")) && rules().size() == first + 1);
    const int last = static_cast<int>(first);
    CHECK(d.execute(set_rule_declaration("pause", last, "opacity", 0.5)) && rules().back().style.at("opacity") == ui::Value(0.5));
    CHECK(!d.execute(add_rule("pause", "Button..x")) && d.message.starts_with("Selector: "));
    CHECK(d.refuses(set_rule_declaration("shared-sheet", 0, "opacity", 1),
                    "Style sheet 'shared-sheet' is not part of this document (shared sheets are edited in their own file)"));
    CHECK(d.refuses(remove_rule("pause", 99), "No rule #99"));
    CHECK(d.execute(move_rule("pause", last, -1)) && rules()[first - 1].selector == "Button.primary:hover");
    CHECK(d.execute(set_rule_selector("pause", last - 1, ".x")) && rules()[first - 1].selector == ".x" && rules()[first - 1].style.size() == 1);
    CHECK(d.execute(remove_rule("pause", last - 1)) && rules().size() == first);
    CHECK(d.execute(set_variable("pause", "--accent", "#FF0000")) && d.archive().styles.at("pause").variables.contains("--accent"));

    CHECK(d.execute(set_rule_transition("pause", 0, "opacity", ui::Transition{"opacity", 0.2})) && d.steps().undo_label() == "Set opacity transition");
    CHECK(d.refuses(set_rule_transition("pause", 0, "opacity", ui::Transition{"opacity", -1}), "A transition needs a duration and delay of 0 s or more"));
    CHECK(d.refuses(set_rule_transition("pause", 0, "opacity", ui::Transition{"opacity", 1, 0, {{}, std::array{2.0, 0.0, 1.0, 1.0}}}),
                    "A transition needs a duration and delay of 0 s or more and bezier x values must lie in [0, 1]"));

    CHECK(d.execute(add_style_sheet("extra")) && d.archive().document.style_sheets.back() == "extra");
    CHECK(d.refuses(add_style_sheet("extra"), "A sheet named 'extra' already exists"));
    CHECK(d.refuses(add_style_sheet("Extra"), "'Extra' is not a valid sheet id (lowercase, digits, _ - /)"));
    CHECK(d.execute(move_style_sheet("extra", -1)) && d.archive().document.style_sheets.back() != "extra");
    CHECK(d.execute(attach_style_sheet("extra", false)) && std::ranges::find(d.archive().document.style_sheets, "extra") == d.archive().document.style_sheets.end());
}

void hosts() {
    Doc d(blank(false));
    CHECK(d.execute(set_host_requirement(false, "b:x", 2, true)) && d.execute(set_host_requirement(false, "a:x", 1, false)));
    CHECK(d.archive().manifest.host_apis[0].id == "a:x" && d.archive().manifest.host_apis[1].optional && d.steps().undo_label() == "Declare host API a:x");
    CHECK(d.execute(set_host_requirement(false, "a:x", 3, false)) && d.archive().manifest.host_apis.size() == 2 && d.archive().manifest.host_apis[0].version == 3);
    CHECK(d.execute(set_host_requirement(true, "a:x", 1, false)) && d.archive().manifest.providers.size() == 1);
    CHECK(d.execute(set_host_requirement(true, "a:x", std::nullopt, false)) && d.archive().manifest.providers.empty());
    CHECK(d.refuses(set_host_requirement(true, "a:x", std::nullopt, false), "The document declares no provider a:x"));
    CHECK(d.refuses(set_host_requirement(true, "A", 1, false), "'A' is not a host contract id (namespace:name, lowercase)"));
    CHECK(d.refuses(set_host_requirement(false, "a:x", 0, false), "host API version must be 1 or more, not 0"));
    CHECK(d.execute(set_display_name("New")) && d.title() == "New");
}

void graphs_and_scripts() {
    Doc d(blank(false));
    CHECK(d.execute(create_code_behind("main", "return {}")) && d.archive().document.code_behind == "main" && d.steps().undo_label() == "Add code-behind main");
    CHECK(d.refuses(set_script("Main", ""), "'Main' is not a valid script id"));

    const ArchivePtr base = d.shared_archive();
    author::Archive edited = *base;
    author::Graph g;
    g.id = "behaviors";
    edited.graphs.emplace("behaviors", g);
    edited.scripts["from_graph"] = "-- made";
    edited.editor.insert_or_assign("editor/graphs/behaviors.json", author::Bytes("{}"));

    // What changed in the document meanwhile stays.
    CHECK(d.execute(set_script("other", "x")) && d.execute(set_script("main", "return 1")) && d.execute(replace_graphs(edited, base)));
    CHECK(d.archive().graphs.contains("behaviors") && d.archive().scripts.at("main") == "return 1" && d.archive().scripts.size() == 3);
    CHECK(d.archive().editor.contains("editor/graphs/behaviors.json"));

    // The same script changed on both sides.
    edited.scripts["main"] = "return 2";
    edited.document.code_behind = "from_graph";
    CHECK(d.execute(set_code_behind("other")));
    CHECK(d.refuses(replace_graphs(edited, base),
                    "Not saved: main, code-behind changed both here and in the document since the graph editor opened it; apply or undo the other change, "
                    "then save again (the graph edits are kept)"));
    CHECK(d.execute(replace_graphs(edited)) && d.archive().scripts.at("main") == "return 2" && d.archive().document.code_behind == "from_graph");
}

// --- Animations --------------------------------------------------------------------------------------------------

void animations() {
    Doc d;
    CHECK(d.execute(add_clip("intro", 0.5)) && d.refuses(add_clip("intro", 1), "An animation named 'intro' already exists"));
    CHECK(d.refuses(add_clip("Intro", 1), "'Intro' is not a valid clip id (lowercase, digits, _ - /)"));
    CHECK(d.refuses(add_clip("long", 0), "a clip lasts more than 0 and at most 3600 s"));
    CHECK(d.refuses(edit_clip("Edit", "nobody", "", [](const ui::Clip& c) { return c; }), "No animation 'nobody'"));
    CHECK(d.refuses(edit_clip("Edit", "intro", "", [](const ui::Clip& c) { return renamed(c, "x"); }), "Use rename to change a clip's id"));
    CHECK(d.refuses(edit_clip("Edit", "intro", "", [](const ui::Clip& c) { return remove_event(c, 3); }), "Edit failed: Index 3 out of bounds for length 0"));

    CHECK(d.execute(add_state_machine("screen", false, "")) && !d.archive().state_machines.at("screen").element);
    CHECK(d.refuses(add_state_machine("hover", true, ""), "Select the element whose hover/pressed/disabled states drive it"));
    ui::StateMachine m = d.archive().state_machines.at("screen");
    m.states = {{"open", "intro"}, {"normal", "intro"}};
    m.transitions.push_back({"*", "open", std::nullopt, "intro"});
    CHECK(d.execute(put_state_machine(m, "")) && d.archive().state_machines.at("screen").states.front().name == "normal");
    CHECK(declares(d.archive(), author::feature::kStates));
    CHECK(d.execute({"graph", [](Edit& e) {
                         author::Graph g;
                         g.id = "anim";
                         g.nodes.push_back({"p", "ui:anim.play", 1, 0, 0, {}, {{"clip", "intro"}}});
                         g.nodes.push_back({"q", "ui:other", 1, 0, 0, {}, {{"clip", "intro"}}});
                         e.doc.graphs.emplace("anim", std::move(g));
                     }}));

    CHECK(d.refuses(remove_clip("intro"), "'intro' is played by state machine screen"));
    CHECK(d.refuses(rename_clip("intro", "open"), "An animation named 'open' already exists"));
    CHECK(d.execute(rename_clip("intro", "intro_v2")) && !d.archive().animations.contains("intro") && d.archive().animations.at("intro_v2").id == "intro_v2");
    CHECK(d.archive().state_machines.at("screen").states[0].clip == "intro_v2" && d.archive().state_machines.at("screen").transitions[0].reduced == "intro_v2");
    const std::vector<author::GraphNode>& nodes = d.archive().graphs.at("anim").nodes;
    CHECK(nodes[0].props.at("clip") == ui::Value("intro_v2") && nodes[1].props.at("clip") == ui::Value("intro"));
    CHECK(d.execute(remove_state_machine("screen")) && d.execute(remove_clip("intro_v2")));
    CHECK(d.refuses(remove_state_machine("screen"), "No state machine 'screen'"));
}

// --- Clipboard ---------------------------------------------------------------------------------------------------

void copy_and_paste() {
    Doc d;
    const std::string button = "stonebreak:ui/components/stone_button";
    const auto payload = copy_elements(d.archive(), {"quit", "title"});
    CHECK(payload && payload->dependencies.find(button) != nullptr && !copy_elements(d.archive(), {"root", "quit/button"}));
    if (!payload) return;
    const std::string text = to_text(*payload);
    const auto back = elements_from_text(text);
    CHECK(text.starts_with("OPENMASON-UI-ELEMENTS/1:UEsD") && back && same(*back, *payload));
    if (!back) return;
    CHECK(elements_from_text(text + "\n") && !elements_from_text("OPENMASON-UI-ELEMENTS/1:!!") && !elements_from_text("OPENMASON-UI-ELEMENTS/1:") && !elements_from_text("quit"));

    Doc target(blank(false));
    CHECK(target.execute(paste(*back, end_of("root"))) && target.root().children.size() == 2 && target.steps().undo_label() == "Paste 2 elements");
    CHECK(target.selection() == target.children("root"));
    const author::Dependency* row = target.archive().dependencies.find(button);
    CHECK(row != nullptr && target.archive().assets.contains(row->entry.value_or("")) && valid(target.archive()));

    CHECK(d.execute(paste(*back, child_at("panel", 1))) && unique_ids(d.root()));
    CHECK(locate(d.root(), d.selection()[0])->index == 1 && locate(d.root(), d.selection()[1])->index == 2);
}

// --- Widgets ----------------------------------------------------------------------------------------------------

void widgets() {
    CHECK(all_widgets().size() == 10 && accepts_children("Box") && !accepts_children("Label") && !accepts_children("Instance") && !accepts_children("Nothing"));
    const Widget& label = *find_widget("Label");
    CHECK(label.properties.front().name == "text" && label.properties[4].name == "focusable" && label.properties.size() == 4 + common_properties().size());
    CHECK(label.problem("text", 3) == "text expects string, got number");
    CHECK(find_widget("ListView")->problem("selectionMode", "many") == "selectionMode expects one of [none, single]");

    set_game_widgets({{"game:Slot", 1, true, false, "A slot", {{"slot", ui::ValueType::kInt}, {"tooltip", ui::ValueType::kString, "own"}}}}, {{"Slot", "game:Slot"}});
    CHECK(find_widget("Slot") == find_widget("game:Slot") && accepts_children("Slot") && all_widgets().size() == 11);
    CHECK(*find_widget("Slot")->property("tooltip")->default_value.string() == "own" && find_widget("Slot")->properties.size() == 1 + common_properties().size());
    CHECK(widget_table().field("widgets")->array()->size() == 11 && author::is_widget_alias("Slot"));
    const auto refused = [](std::vector<Widget> all, const WidgetAliases& aliases) {
        try {
            set_game_widgets(std::move(all), aliases);
        } catch (const std::invalid_argument&) {
            return all_widgets().size() == 11;  // still those from before
        }
        return false;
    };
    CHECK(refused({{"Slot"}}, {}));
    CHECK(refused({{"game:A", 1, false, false, "", {{"x", ui::ValueType::kInt, "no"}}}}, {}));
    CHECK(refused({}, {{"Box", "game:Slot"}}));
    set_game_widgets({});
    CHECK(all_widgets().size() == 10 && find_widget("Slot") == nullptr && !author::is_widget_alias("Slot"));
}

}  // namespace

int main() {
    create_and_delete();
    refusals_of_elements();
    several_as_one_step();
    moving();
    duplicating();
    fields();
    saving();
    features();
    renaming();
    overrides();
    component_contract();
    instances();
    sheets();
    hosts();
    graphs_and_scripts();
    animations();
    copy_and_paste();
    widgets();
    return failures == 0 ? 0 : 1;
}
