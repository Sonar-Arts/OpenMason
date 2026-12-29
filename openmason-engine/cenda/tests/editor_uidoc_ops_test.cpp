// Edits of UI documents as JSON (apps/editor uidoc/op_batch.hpp; OpenMason #210): one step a batch, or nothing; what is refused before
// anything runs; aliases, overrides, sheets, clips and the contracts of components and hosts.

#include "omui.hpp"
#include "uidoc/inspector.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/op_batch.hpp"
#include "uidoc/op_catalog.hpp"
#include "uidoc/templates.hpp"
#include "vocabulary.hpp"

#include <algorithm>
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

using Strings = std::vector<std::string>;

struct Doc {
    UiDocument d;
    ArchivePtr original = d.shared_archive();
    std::optional<OpBatch> batch = {};  // the last

    explicit Doc(const fs::path& file = fs::path(UI_DOCUMENTS) / "omui/pause_menu.omui") : d(file) {}
    explicit Doc(author::Archive a) : d(std::move(a), UiDocument::Origin::fresh) {}

    bool tries(std::string_view json) {
        batch = OpBatch::parse_text(json);
        return d.execute(batch->command({}));
    }
    void run(std::string_view json) {
        if (tries(json)) return;
        std::fprintf(stderr, "refused: %s\n", d.message.c_str());
        ++failures;
    }
    // Refused by the op of that index, because of `why`; the document is the same.
    bool refuses(std::string_view json, int op, std::string_view why) {
        const ArchivePtr before = d.shared_archive();
        if (tries(json) || !batch->failure() || d.shared_archive() != before) return false;
        if (batch->failure()->op == op && batch->failure()->message.contains(why)) return true;
        std::fprintf(stderr, "op %d: %s\n", batch->failure()->op, batch->failure()->message.c_str());
        return false;
    }
    const ui::Node& node(std::string_view id) const {
        static const ui::Node kNone;
        const ui::Node* n = find(d.root(), id);
        return n == nullptr ? kNone : *n;
    }
    bool has(std::string_view id) const { return find(d.root(), id) != nullptr; }
    const ui::Sheet& sheet(std::string_view id) const { return d.archive().styles.find(id)->second; }
    std::size_t steps() const { return d.steps().undo_labels().size(); }
};

bool same(const author::Archive& a, const author::Archive& b) { return author::value_of(a) == author::value_of(b); }
ui::Value field(const ui::ValueMap& m, std::string_view key) {
    const auto it = m.find(key);
    return it == m.end() ? ui::Value() : it->second;
}

// The batch is refused before it runs.
bool bad(std::string_view json, int op, std::string_view why) {
    try {
        OpBatch::parse_text(json);
        return false;
    } catch (const BadOps& e) {
        if (e.op == op && std::string_view(e.what()).contains(why)) return true;
        std::fprintf(stderr, "op %d: %s\n", e.op, e.what());
        return false;
    }
}

void checked_before_it_runs() {
    CHECK(bad(R"({"ops":[{"op":"create","type":"Label"},{"op":"set_porp","keys":"title","prop":"text","value":"x"}]})", 1, "Unknown op 'set_porp' (did you mean 'set_prop'?)"));
    CHECK(bad(R"([{"op":"create","type":"Label","colour":"red"}])", 0, "create has no field 'colour'"));
    CHECK(bad(R"([{"op":"set_prop","keys":"title","prop":"text"}])", 0, "set_prop needs 'value'"));
    CHECK(bad(R"([{"op":"reorder","key":"title","delta":"up"}])", 0, "reorder.delta must be an integer"));
    CHECK(bad(R"([{"op":"set_style","keys":"$later","style":{"width":10}},{"op":"create","type":"Box","as":"later"}])", 0, "'$later' refers to $later, which no earlier op binds"));
    CHECK(bad(R"([{"op":"create","type":"Lable"}])", 0, "create: unknown widget type 'Lable'; built-ins: ["));
    CHECK(bad(R"([{"op":"create","type":"Instance"}])", 0, "add_instance {component}"));
    CHECK(bad(R"([{"op":"create","type":"Label","as":"9"}])", 0, "\"as\" must be a name"));
    CHECK(bad(R"([{"op":"delete","keys":"title","as":"x"}])", 0, "delete creates nothing to bind"));
    CHECK(bad(R"([{"op":"move","keys":"title","before":"quit","parent":"panel"}])", 0, "drop parent/index/slot"));
    CHECK(bad(R"([{"op":"create","parent":"panel","type":"Label","index":4294967296}])", 0, "create.index must be an integer"));
    CHECK(bad(R"([{"op":"wrap","keys":"title","type":"Label"}])", 0, "Label cannot hold children; containers: ["));
    CHECK(bad(R"([{"op":"bind","key":"title","target":"text","path":"a"}])", 0, "target is prop:<name>"));
    CHECK(bad(R"([{"op":"bind","key":"title","target":"prop:text","path":"a","mode":"both"}])", 0, "[once, to-source, to-target, two-way]"));
    CHECK(bad(R"([{"op":"set_classes","keys":"title"}])", 0, "give classes (replace)"));
    CHECK(bad(R"([5])", 0, "ops[0] must be an object"));
    CHECK(bad(R"([{"type":"Label"}])", 0, "ops[0] has no \"op\""));
    CHECK(bad(R"({"ops":[]})", -1, "The batch has no ops"));
    CHECK(bad(R"({"version":2,"ops":[{"op":"create","type":"Label"}]})", -1, "Unsupported UI op batch version 2"));
    CHECK(bad(R"("create")", -1, "An op batch is an object"));
    CHECK(bad("{", -1, "Op batch is not valid JSON"));
    try {
        OpBatch::parse_text(R"([{"op":"rename","key":"title"}])");
        CHECK(false);
    } catch (const BadOps& e) {
        CHECK(e.hint == "rename {key, name}");
    }
    CHECK(op_usages().size() == 51);
    CHECK(op_usages().front() == "create {parent?, index?, slot?, before?, after?, type, id?, name?, classes?, props?, style?, data_source?, bindings?, as?}");
}

void one_step() {
    Doc t;
    t.run(R"({"label":" Agent: build ","ops":[
        {"op":"create","parent":"panel","type":"Label","id":"subtitle","name":"subtitle","props":{"text":"Paused"},"classes":["title"],"style":{"font-size":18},
         "bindings":[{"target":"prop:text","path":"session.name"}],"as":"sub"},
        {"op":"move","keys":"$sub","before":"resume"},
        {"op":"set_style","keys":["title","$sub"],"style":{"color":"#FFFFFF"}},
        {"op":"rename","key":"panel","name":"frame"},
        {"op":"set_display_name","name":"Pause by an agent"}]})");
    CHECK(t.d.steps().undo_labels() == Strings{"Agent: build"});
    const ui::Node& sub = t.node("subtitle");
    CHECK(field(sub.props, "text") == ui::Value("Paused"));
    CHECK(field(sub.style, "font-size") == ui::Value(18));
    CHECK(field(sub.style, "color") == ui::Value("#FFFFFF"));
    CHECK(binding(sub, "prop:text") != nullptr && binding(sub, "prop:text")->path == "session.name");
    CHECK(locate(t.d.root(), "subtitle")->index == 1);
    CHECK(t.node("panel").name == "frame");
    CHECK(std::ranges::any_of(t.sheet("pause").rules, [](const ui::Rule& r) { return r.selector.starts_with("#frame > "); }));

    CHECK(t.d.steps().undo());
    CHECK(same(t.d.archive(), *t.original) && !t.d.steps().dirty());
    CHECK(t.d.steps().redo() && t.has("subtitle"));

    CHECK(OpBatch::parse_text(R"([{"op":"delete","keys":"title"}])").label() == "Agent: delete");
    CHECK(OpBatch::parse_text(R"([{"op":"delete","keys":"title"},{"op":"delete","keys":"quit"}])").label() == "Agent: 2 edits");

    Doc alone;  // it does not become a part of what the user is doing
    CHECK(alone.d.execute(set_style({"panel"}, "width", ui::Value(500))));
    alone.run(R"([{"op":"set_style","keys":"panel","style":{"width":510}}])");
    CHECK(alone.steps() == 2);
}

void all_or_nothing() {
    Doc t;
    const std::uint64_t revision = t.d.revision();
    CHECK(t.refuses(R"([{"op":"create","parent":"panel","type":"Label","as":"x"},{"op":"set_prop","keys":"$x","prop":"text","value":"ok"},{"op":"set_style","keys":"nope","style":{"width":1}},{"op":"delete","keys":"title"}])",
                    2, "No element 'nope'"));
    CHECK(t.batch->failure()->name == "set_style");
    CHECK(t.d.message.starts_with("op 2 (set_style): "));
    CHECK(t.d.shared_archive() == t.original && t.d.revision() == revision && !t.d.steps().can_undo() && !t.d.steps().dirty());
    CHECK(t.refuses(R"([{"op":"delete","keys":"quit/label"}])", 0, "reset_override"));
    CHECK(t.refuses(R"([{"op":"delete","keys":"root"}])", 0, "The root element cannot be deleted"));
    CHECK(t.refuses(R"([{"op":"delete","keys":"#nobody"}])", 0, "No element named 'nobody'; names: ["));
    CHECK(t.refuses(R"([{"op":"create","type":"Label","before":"root"}])", 0, "The root has no siblings; use parent instead of before"));

    // What the writer would refuse fails at the op that did it.
    CHECK(t.refuses(R"([{"op":"create","parent":"panel","type":"Label"},{"op":"create","parent":"panel","type":"stonebreak:Gauge"}])", 1, "the document would not save: "));
    CHECK(t.refuses(R"([{"op":"bind","key":"title","target":"prop:text","path":"a b"}])", 0, "the document would not save: "));
    CHECK(t.refuses(R"([{"op":"add_instance","component":"stonebreak:ui/pause_menu"}])", 0, "itself"));
    CHECK(t.d.shared_archive() == t.original && !t.d.steps().can_undo());
}

void copies_get_ids_of_their_own() {
    Doc t;
    t.run(R"([{"op":"duplicate","keys":"#panel","as":"copy"},{"op":"set_style","keys":"$copy","style":{"left":40,"position":"absolute"}},
        {"op":"set_prop","keys":"title_2","prop":"text","value":"Copy"}])");
    CHECK(t.batch->aliases().at("copy") == Keys{"panel_2"});
    CHECK(t.node("panel_2").name == "panel_2" && t.node("panel").name == "panel");
    CHECK(field(t.node("panel_2").style, "left") == ui::Value(40));
    CHECK(t.has("title_2") && t.has("quit_2") && t.has("quit_icon_2"));
    CHECK(t.node("quit_2").instance && t.node("quit_2").instance->overrides.size() == t.node("quit").instance->overrides.size());
}

void inside_components() {
    Doc t;
    t.run(R"([{"op":"set_prop","keys":["resume/label","quit/label"],"prop":"text","value":"Go"},{"op":"set_style","keys":"quit/label","style":{"color":"#FF0000"}},
        {"op":"set_classes","keys":"quit/button","add":["big"],"remove":["danger"]},{"op":"set_param","key":"statistics","param":"label","value":"Stats"},
        {"op":"reset_override","keys":"resume/label"}])");
    const ui::Override* label = override_of(*t.node("quit").instance, "label");
    CHECK(label != nullptr && field(label->props, "text") == ui::Value("Go") && field(label->style, "color") == ui::Value("#FF0000"));
    const ui::Override* button = override_of(*t.node("quit").instance, "button");
    CHECK(button != nullptr && button->add_classes == Strings{"big"} && button->remove_classes == Strings{"danger"});
    CHECK(override_of(*t.node("resume").instance, "label") == nullptr);
    CHECK(field(t.node("statistics").instance->params, "label") == ui::Value("Stats"));
    CHECK(t.steps() == 1);

    CHECK(t.refuses(R"([{"op":"set_classes","keys":"quit/button","classes":["x"]}])", 0, "use add/remove"));
    CHECK(t.refuses(R"([{"op":"set_prop","keys":"quit/lable","prop":"text","value":"Go"}])", 0, "has no element 'lable'; its elements: ["));
    CHECK(t.refuses(R"([{"op":"set_style","keys":"title/x","style":{"width":1}}])", 0, "'title' is not a component instance"));
    CHECK(t.refuses(R"([{"op":"set_classes","keys":"title","add":["a b"]}])", 0, "'a b' is not a valid class name (letters, digits, _ and -)"));
    CHECK(t.refuses(R"([{"op":"reset_override","keys":"title"}])", 0, "'title' is a document element"));

    t.run(R"([{"op":"set_classes","keys":"title","classes":["a","b","a"],"add":["c"],"remove":["b"]}])");
    CHECK((t.node("title").classes == Strings{"a", "c"}));
}

void instances() {
    Doc t;
    t.run(R"([{"op":"add_instance","parent":"panel","component":"stonebreak:ui/components/stone_button","name":"extra","params":{"label":"More"},"as":"btn"},
        {"op":"set_prop","keys":"$btn/label","prop":"text","value":"x"}])");
    const ui::Node& button = t.node(t.batch->aliases().at("btn").front());
    CHECK(button.name == "extra" && button.instance && button.instance->component == "stonebreak:ui/components/stone_button");
    CHECK(field(button.instance->params, "label") == ui::Value("More"));
    CHECK(override_of(*button.instance, "label") != nullptr);
    CHECK(t.refuses(R"([{"op":"add_instance","component":"test:ui/none"}])", 0, "No component 'test:ui/none'"));
}

void rules_take_transitions() {
    Doc t;
    t.run(R"([{"op":"add_sheet","id":"hud"},
        {"op":"add_rule","sheet":"hud","selector":".title","style":{"opacity":0.6},"transitions":{"opacity":{"duration":0.14,"easing":"ease-out"},
         "color":{"duration":0.2,"delay":0.05,"bezier":[0.2,0,0.4,1]}}},
        {"op":"add_rule","sheet":"hud","selector":"#panel","transitions":[{"property":"all","duration":0.3}]},
        {"op":"set_rule","sheet":"hud","rule":".title","transitions":{"color":null,"translate-x":{"duration":0.1,"easing":"ease-in"}}}])");
    const std::vector<ui::Transition>& title = t.sheet("hud").rules.at(0).transitions;
    using Curve = ui::Easing::Curve;
    CHECK(title.size() == 2 && title[0].property == "opacity" && title[1].property == "translate-x");
    CHECK(title[0].duration == 0.14 && title[0].easing.curve == Curve::kOut && title[1].easing.curve == Curve::kIn);
    const ui::Transition& all = t.sheet("hud").rules.at(1).transitions.at(0);
    CHECK(all.property == "all" && all.easing.curve == Curve::kLinear);
    CHECK(t.steps() == 1);
    CHECK(same(author::read_omui(author::write_omui(t.d.archive())).archive, t.d.archive()));

    const Value seen = inspect_sheets(t.d.archive(), nullptr, "");
    const Value& hud = seen["sheets"].array()->front();
    CHECK(hud["id"].as_string() == "hud" && hud["attached"].as_bool(false));
    CHECK(hud.at_pointer("/rules/0/transitions/1/property").as_string() == "translate-x");
    CHECK(hud.at_pointer("/rules/0/transitions/0/duration").as_number(0) == 0.14);
    CHECK(hud.at_pointer("/rules/1/selector").as_string() == "#panel");
    CHECK(hud.at_pointer("/rules/1/specificity").as_integer(0) > hud.at_pointer("/rules/0/specificity").as_integer(0));

    CHECK(bad(R"([{"op":"add_rule","sheet":"pause","selector":".x","transitions":{"opacity":{"easing":"ease-out"}}}])", 0, "transition 'opacity' needs duration"));
    CHECK(bad(R"([{"op":"set_rule","sheet":"pause","rule":0,"transitions":{"opacity":{"duration":0.1,"easing":"bounce"}}}])", 0, "ease-in-out or step"));
    CHECK(bad(R"([{"op":"set_rule","sheet":"pause","rule":0,"transitions":{"opacity":{"duration":0.1,"bezier":[2,0,1,1]}}}])", 0, "bezier x values must lie in [0, 1]"));
    CHECK(bad(R"([{"op":"set_rule","sheet":"pause","rule":0,"transitions":"fast"}])", 0, "transitions is {"));
}

void sheets_scripts_and_clips() {
    Doc t;
    t.run(R"([{"op":"add_sheet","id":"hud"},
        {"op":"add_rule","sheet":"hud","selector":"#panel","style":{"background-color":"#203040"}},
        {"op":"add_rule","sheet":"hud","selector":".title:hover","style":{"color":"red"}},
        {"op":"set_rule","sheet":"hud","rule":".title:hover","style":{"color":null,"opacity":0.5}},
        {"op":"move_rule","sheet":"hud","rule":1,"delta":-1},
        {"op":"set_token","sheet":"pause","name":"--accent","value":"#FFFFFF"},
        {"op":"set_script","id":"extra","source":"return {}"},
        {"op":"put_clip","clip":{"id":"pulse","duration":0.5,"loop":"loop","tracks":[{"target":"title","property":"opacity","keys":[{"time":0,"value":1},{"time":0.5,"value":0.4}]}]}},
        {"op":"remove_clip","id":"pulse"},
        {"op":"put_clip","clip":{"id":"pulse2","duration":1,"tracks":[]}}])");
    const ui::Sheet& hud = t.sheet("hud");
    CHECK(hud.rules.size() == 2 && hud.rules[0].selector == ".title:hover" && hud.rules[1].selector == "#panel");
    CHECK((hud.rules[0].style == ui::ValueMap{{"opacity", ui::Value(0.5)}}));
    CHECK(t.d.archive().document.style_sheets.back() == "hud");
    CHECK(field(t.sheet("pause").variables, "--accent") == ui::Value("#FFFFFF"));
    CHECK(t.d.archive().scripts.find("extra")->second == "return {}");
    CHECK(!t.d.archive().animations.contains("pulse") && t.d.archive().animations.contains("pulse2"));

    CHECK(t.refuses(R"([{"op":"add_rule","sheet":"hud","selector":"#a >> b"}])", 0, "Selector: "));
    CHECK(t.refuses(R"([{"op":"put_clip","clip":{"id":"c"}}])", 0, "Clip 'c': "));
    CHECK(t.refuses(R"([{"op":"put_clip","clip":{"id":"C C","duration":1}}])", 0, "'C C' is not a valid clip id"));
    CHECK(t.refuses(R"([{"op":"remove_rule","sheet":"hud","rule":".none"}])", 0, "Sheet 'hud' has no rule '.none'; rules: [.title:hover, #panel]"));
    CHECK(t.refuses(R"([{"op":"remove_rule","sheet":"none","rule":0}])", 0, "in-archive sheets: [hud, "));
    CHECK(bad(R"([{"op":"set_token","sheet":"pause","name":"accent","value":1}])", 0, "token names start with --"));
    CHECK(bad(R"([{"op":"put_clip","clip":{}}])", 0, "clip.id is required (the clip's id, e.g. \"open\")"));
}

void features_are_declared() {
    Doc t;
    t.run(R"([{"op":"create","parent":"panel","type":"ScrollView","as":"s"},{"op":"create","parent":"$s","type":"Label","props":{"text":"row"}}])");
    CHECK(std::ranges::find(t.d.archive().manifest.features, "ui-scroll") != t.d.archive().manifest.features.end());
    CHECK(same(author::read_omui(author::write_omui(t.d.archive())).archive, t.d.archive()));
}

void a_run_can_be_taken_back() {
    Doc t;
    CHECK(t.d.execute(set_style({"panel"}, "width", ui::Value(500))));
    CHECK(t.d.steps().undo());
    const UiHistory::Checkpoint before = t.d.checkpoint();
    t.run(R"([{"op":"create","parent":"panel","type":"Label"}])");
    CHECK(!t.d.steps().can_redo());
    CHECK(t.d.roll_back(before));
    CHECK(same(t.d.archive(), *t.original) && !t.d.steps().can_undo() && !t.d.steps().dirty());
    CHECK(t.d.steps().redo_label() == "Set width");
    CHECK(!t.d.roll_back(before));
}

// `host` with `component` embedded, and a use of it below its root.
author::Archive with_component(author::Archive host, const author::Archive& component, const std::string& instance) {
    const std::string& id = component.manifest.document_id;
    const std::string entry = "assets/components/" + id.substr(id.rfind('/') + 1) + ".omui";
    const author::Bytes bytes(author::write_omui(component));
    author::Dependency row;
    row.id = id;
    row.kind = ui::DependencyKind::kComponent;
    row.sha256 = bytes.sha256();
    row.size = static_cast<std::int64_t>(bytes.size());
    row.mode = ui::DependencyMode::kEmbedded;
    row.entry = entry;
    host.dependencies.rows.push_back(row);
    host.assets.insert_or_assign(entry, bytes);
    ui::Node use = *make_node(instance, std::string(kInstance));
    use.instance = ui::ComponentUse{};
    use.instance->component = id;
    host.document.root = insert(host.document.root, end_of("root"), std::make_shared<const ui::Node>(std::move(use)));
    author::infer_features(host);
    return host;
}

void through_nested_components() {
    const author::Archive button = make_document(Template::button_component, "test:ui/components/btn", "Btn");
    const author::Archive card = with_component(make_document(Template::blank_component, "test:ui/components/card", "Card"), button, "btn");
    Doc t(with_component(make_document(Template::blank_screen, "test:ui/screens/s", "S"), card, "card"));
    t.run(R"([{"op":"set_prop","keys":"card/btn/label","prop":"text","value":"Deep"},{"op":"set_style","keys":"card/btn/button","style":{"width":222}}])");
    const ui::Override* label = override_of(*t.node("card").instance, "btn/label");
    CHECK(label != nullptr && field(label->props, "text") == ui::Value("Deep"));
    CHECK(t.refuses(R"([{"op":"set_prop","keys":"card/btn/lable","prop":"text","value":1}])", 0, "test:ui/components/btn has no element 'lable'"));
    CHECK(t.refuses(R"([{"op":"set_prop","keys":"card/btm/label","prop":"text","value":1}])", 0, "test:ui/components/card has no element 'btm'"));
    CHECK(t.refuses(R"([{"op":"set_prop","keys":"card/root/label","prop":"text","value":1}])", 0, "'card/root' is a Box, not a nested component instance"));
}

// --- Contracts ----------------------------------------------------------------------------------------------------

Strings parameters(const Doc& t) {
    Strings out;
    for (const ui::Param& p : t.d.archive().document.component->params) out.push_back(p.name);
    return out;
}

Doc component() {
    author::Archive a = make_document(Template::blank_component, "test:ui/components/toggle", "Toggle");
    author::infer_features(a);
    return Doc(std::move(a));
}

void contracts_of_components() {
    Doc t = component();
    t.run(R"([{"op":"create","type":"Box","id":"body"},
        {"op":"create","parent":"body","type":"Label","id":"label","bindings":[{"target":"prop:text","path":".label"}]},
        {"op":"set_component_param","name":"label","type":"string","default":"Toggle"},
        {"op":"set_component_param","name":"on","type":"bool","default":false},
        {"op":"set_component_param","name":"fraction","type":"number"},
        {"op":"set_component_event","name":"chosen","args":[{"name":"index","type":"int"}]},
        {"op":"set_component_slot","name":"content","host":"body"}])");
    const ui::Component& c = *t.d.archive().document.component;
    CHECK((parameters(t) == Strings{"label", "on", "fraction"}));
    CHECK(c.params[1].type == ui::ValueType::kBool && c.params[1].default_value == ui::Value(false) && !c.params[2].default_value);
    CHECK(c.signals.front().args.front().name == "index" && c.slots.front().host == "body");
    CHECK(t.steps() == 1);
    CHECK(same(author::read_omui(author::write_omui(t.d.archive())).archive, t.d.archive()));
    const Value tree = inspect_tree(t.d.archive(), nullptr, false);
    CHECK(tree.at_pointer("/contract/params/1/name").as_string() == "on" && tree.at_pointer("/contract/params/1/type").as_string() == "bool");
    CHECK(tree.at_pointer("/contract/events/0/args/0/type").as_string() == "int" && tree.at_pointer("/contract/slots/0/name").as_string() == "content");
    CHECK(tree.at_pointer("/children/0/children/0/key").as_string() == "label");
}

void parameters_keep_their_place() {
    Doc t = component();
    t.run(R"([{"op":"set_component_param","name":"a","type":"string"},{"op":"set_component_param","name":"b","type":"int","default":1},
        {"op":"set_component_param","name":"c","type":"bool"}])");
    t.run(R"([{"op":"set_component_param","name":"b","type":"number","default":0.5}])");
    CHECK((parameters(t) == Strings{"a", "b", "c"}) && t.d.archive().document.component->params[1].type == ui::ValueType::kNumber);
    t.run(R"([{"op":"set_component_param","name":"c","type":"bool","index":0}])");
    CHECK((parameters(t) == Strings{"c", "a", "b"}));
    t.run(R"([{"op":"remove_component_param","name":"a"}])");
    CHECK((parameters(t) == Strings{"c", "b"}));
    CHECK(t.d.steps().undo() && (parameters(t) == Strings{"c", "a", "b"}));

    CHECK(bad(R"([{"op":"set_component_param","name":"on","type":"boolean"}])", 0, "type is bool, int, number"));
    CHECK(bad(R"([{"op":"set_component_event","name":"on","args":[{"name":"x"}]}])", 0, "each event argument is {name, type}"));
    CHECK(t.refuses(R"([{"op":"set_component_param","name":"on","type":"bool","default":"yes"}])", 0, "is not a bool"));
    CHECK(t.refuses(R"([{"op":"set_component_param","name":"9lives","type":"int"}])", 0, "not a valid parameter name"));
    CHECK(t.refuses(R"([{"op":"remove_component_param","name":"ghost"}])", 0, "no parameter 'ghost'"));
    CHECK(t.refuses(R"([{"op":"set_component_slot","name":"content","host":"nowhere"}])", 0, "No element 'nowhere'"));

    Doc screen(make_document(Template::blank_screen, "test:ui/screens/s", "S"));
    CHECK(screen.refuses(R"([{"op":"set_component_param","name":"label","type":"string"}])", 0, "Only a component document"));
}

void contracts_of_hosts() {
    Doc t;
    const auto api = [&](std::string_view id) -> const author::HostRequirement* {
        const auto& all = t.d.archive().manifest.host_apis;
        const auto it = std::ranges::find(all, id, &author::HostRequirement::id);
        return it == all.end() ? nullptr : &*it;
    };
    t.run(R"({"ops":[{"op":"set_host_api","id":"stonebreak:network.resync","version":1},{"op":"set_host_api","id":"stonebreak:session","version":2,"optional":true},
        {"op":"set_provider","id":"stonebreak:item-icon","version":1}]})");
    CHECK(api("stonebreak:network.resync") != nullptr);
    CHECK(api("stonebreak:session") != nullptr && api("stonebreak:session")->version == 2 && api("stonebreak:session")->optional);
    CHECK(std::ranges::find(t.d.archive().manifest.providers, "stonebreak:item-icon", &author::HostRequirement::id) != t.d.archive().manifest.providers.end());
    t.run(R"({"ops":[{"op":"set_host_api","id":"stonebreak:network.resync","version":null}]})");
    CHECK(api("stonebreak:network.resync") == nullptr);
    CHECK(t.d.steps().undo() && t.d.steps().undo() && same(t.d.archive(), *t.original));

    CHECK(bad(R"([{"op":"set_host_api","id":"stonebreak:session","version":0}])", 0, "version must be a positive integer"));
    CHECK(bad(R"([{"op":"set_host_api","id":"stonebreak:session","version":"1"}])", 0, "version must be a positive integer"));
    CHECK(t.refuses(R"([{"op":"set_host_api","id":"Not An Id","version":1}])", 0, "not a host contract id"));
    CHECK(t.refuses(R"([{"op":"set_host_api","id":"stonebreak:nothing","version":null}])", 0, "declares no host API"));
}

void one_element() {
    Doc t;
    const Value title = inspect_element(t.d.archive(), nullptr, "#title", false);
    CHECK(title["key"].as_string() == "title" && title["type"].as_string() == "Label" && title.at_pointer("/location/parent").as_string() == "panel");
    const Value quit = inspect_element(t.d.archive(), nullptr, "quit/button", false);
    CHECK(quit["instance"].as_string() == "quit" && quit["component"].as_string() == "stonebreak:ui/components/stone_button");
    CHECK(quit.at_pointer("/override/addClasses/0").as_string() == "danger");
    const auto missing = [&](const std::string& key, std::string_view why) {
        try {
            inspect_element(t.d.archive(), nullptr, key, false);
            return false;
        } catch (const std::invalid_argument& e) {
            return std::string_view(e.what()).contains(why);
        }
    };
    CHECK(missing("nope", "No element 'nope'. Elements: [root, ") && missing("title/x", "'title' is not a component instance in this document"));
}

}  // namespace

int main() {
    checked_before_it_runs();
    one_step();
    all_or_nothing();
    copies_get_ids_of_their_own();
    inside_components();
    instances();
    rules_take_transitions();
    sheets_scripts_and_clips();
    features_are_declared();
    a_run_can_be_taken_back();
    through_nested_components();
    contracts_of_components();
    parameters_keep_their_place();
    contracts_of_hosts();
    one_element();
    if (failures == 0) std::puts("ok");
    return failures == 0 ? 0 : 1;
}
