#include "uidoc/op_catalog.hpp"

#include "uidoc/animation_commands.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/op_assets.hpp"
#include "uidoc/op_json.hpp"
#include "uidoc/override_commands.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

using Bad = std::invalid_argument;
using Fields = std::vector<std::pair<std::string, Shape>>;

// --- Checks -------------------------------------------------------------------------------------------------------

void check_place(const Value& o) {
    if (given(o, "before") && given(o, "after")) throw Bad("give before or after, not both");
    if ((given(o, "before") || given(o, "after")) && (given(o, "parent") || given(o, "index") || given(o, "slot"))) {
        throw Bad("before/after place next to a sibling; drop parent/index/slot");
    }
}

std::vector<std::string> widget_types(bool (*wanted)(std::string_view type)) {
    std::vector<std::string> out;
    for (const Widget& w : all_widgets()) if (wanted(w.type)) out.push_back(w.type);
    std::ranges::sort(out);
    return out;
}

void check_mode(const Value& mode) {
    if (mode.string() != nullptr && !ui::from_word<ui::BindingMode>(*mode.string())) {
        throw Bad("binding mode is one of [once, to-source, to-target, two-way]");
    }
}

void check_create(const Value& o) {
    check_place(o);
    const std::string type = text(o, "type");
    if (type == kInstance) throw Bad("component instances are placed with add_instance {component}");
    if (!type.contains(':') && find_widget(type) == nullptr) {
        throw Bad("unknown widget type '" + type + "'; built-ins: " + ui::bracketed(widget_types([](std::string_view t) { return t != kInstance; })));
    }
    if (given(o, "id") && !author::is_local_id(text(o, "id"))) {
        throw Bad("id '" + text(o, "id") + "' is not a valid element id (letter or _, then letters, digits, _ -; at most 64)");
    }
    if (const Array* bindings = o["bindings"].array()) {
        for (const Value& b : *bindings) {
            if (b["target"].string() == nullptr || b["path"].string() == nullptr) throw Bad("each binding needs target and path");
            check_mode(b["mode"]);
        }
    }
}

void check_wrap(const Value& o) {
    const std::string type = text(o, "type");
    if (!accepts_children(type)) throw Bad(type + " cannot hold children; containers: " + ui::bracketed(widget_types(accepts_children)));
}

void check_reorder(const Value& o) {
    if (given(o, "to") == given(o, "delta")) throw Bad("give delta (+1 forward, -1 backward) or to (\"front\"|\"back\")");
    if (given(o, "to") && text(o, "to") != "front" && text(o, "to") != "back") throw Bad("to is \"front\" or \"back\"");
}

void check_classes(const Value& o) {
    if (o.find("classes") == nullptr && o.find("add") == nullptr && o.find("remove") == nullptr) throw Bad("give classes (replace) and/or add / remove");
}

void check_bind(const Value& o) {
    const std::string target = text(o, "target");
    if (!target.starts_with("prop:") && !target.starts_with("style:") && !target.starts_with("class:")) {
        throw Bad("target is prop:<name>, style:<property> or class:<name>");
    }
    check_mode(o["mode"]);
}

void check_host_version(const Value& o) {
    const Value& v = o["version"];
    if (!v.is_null() && !(accepts(Shape::integer, v) && v.as_integer(0) >= 1)) throw Bad("version must be a positive integer, or null to remove the declaration");
}

// A part of the document has its id inside.
std::function<void(const Value&)> check_part(const char* field, const char* what) {
    return [field, what](const Value& o) {
        if (o[field]["id"].string() == nullptr) throw Bad(std::string(field) + ".id is required (" + what + ")");
    };
}

void check_sheet_op(const Value& o) {
    if (given(o, "id") == given(o, "texture")) throw Bad("give id (a sheet of this document) or texture (its sheet is created when missing), not both");
    for (const std::string list : {"sprites", "skins"}) {
        if (o.find(list) != nullptr && o[list].array() == nullptr) throw Bad(list + " is an array of objects");
    }
    for (const std::string side : {"width", "height"}) {
        if (given(o, side) && whole(o, side) < 1) throw Bad(side + " is the texture size in texels (1 or more)");
    }
}

// --- Values -------------------------------------------------------------------------------------------------------

ui::ValueType value_type(const std::string& name) {
    const auto type = ui::from_word<ui::ValueType>(name);
    if (!type) throw Bad("type is bool, int, number, string, color, asset, list or object");
    return *type;
}

std::vector<ui::Param> event_arguments(const Value& v) {
    std::vector<ui::Param> out;
    if (v.is_null()) return out;
    if (v.array() == nullptr) throw Bad("args is an array of {name, type}");
    for (const Value& a : *v.array()) {
        if (a["name"].string() == nullptr || a["type"].string() == nullptr) throw Bad("each event argument is {name, type}");
        out.push_back({text(a, "name"), value_type(text(a, "type"))});
    }
    return out;
}

ui::Binding binding_of(const Value& b) {
    const auto mode = ui::from_word<ui::BindingMode>(b["mode"].as_string());
    return {text(b, "target"), text(b, "path"), mode.value_or(ui::BindingMode::kToTarget), b["converter"].as_string()};
}

ui::Transition transition(const std::string& property, const Value& t) {
    const std::string which = "transition '" + property + "'";
    if (!t["duration"].is_number() || t["duration"].as_number(0) < 0) throw Bad(which + " needs duration (seconds, 0 or more)");
    static const Names kFields{"property", "duration", "easing", "delay", "bezier"};
    for (const auto& [field, value] : *t.object()) {
        if (!kFields.contains(field)) throw Bad(which + " has no field '" + field + "' (duration, easing, delay, bezier)");
    }
    ui::Transition out{property, t["duration"].as_number(0)};
    if (given(t, "easing")) {
        const auto curve = ui::from_word<ui::Easing::Curve>(text(t, "easing"));
        if (!curve) throw Bad(which + ": easing is linear, ease-in, ease-out, ease-in-out or step");
        out.easing.curve = *curve;
    }
    if (given(t, "delay")) {
        if (!t["delay"].is_number() || t["delay"].as_number(0) < 0) throw Bad(which + ": delay is seconds, 0 or more");
        out.delay = t["delay"].as_number(0);
    }
    if (given(t, "bezier")) {
        const Array* points = t["bezier"].array();
        if (points == nullptr || points->size() != 4 || !std::ranges::all_of(*points, [](const Value& p) { return p.is_number(); })) {
            throw Bad(which + ": bezier is [x1, y1, x2, y2]");
        }
        Bezier curve{};
        std::ranges::transform(*points, curve.begin(), [](const Value& p) { return p.as_number(0); });
        if (const std::string problem = ui::bezier_problem({out.easing.curve, curve}); !problem.empty()) throw Bad(which + ": " + problem);
        out.easing.bezier = curve;
    }
    return out;
}

// {"<property>": {duration, easing?, delay?, bezier?} | null}, where null removes it, or a list of {property, duration, ...}.
std::vector<std::pair<std::string, std::optional<ui::Transition>>> transitions(const Value& v) {
    std::vector<std::pair<std::string, std::optional<ui::Transition>>> out;
    const auto put = [&](const std::string& property, std::optional<ui::Transition> t) {
        const auto same = std::ranges::find(out, property, [](const auto& e) { return e.first; });
        if (same == out.end()) out.emplace_back(property, std::move(t));
        else same->second = std::move(t);
    };
    if (const Array* list = v.array()) {
        for (const Value& t : *list) {
            if (t["property"].string() == nullptr || blank(text(t, "property"))) throw Bad("each transition is {property, duration, easing?, delay?, bezier?}");
            put(text(t, "property"), transition(text(t, "property"), t));
        }
    } else if (const Object* fields = v.object()) {
        for (const auto& [property, t] : *fields) put(property, t.is_null() ? std::nullopt : std::optional(transition(property, t)));
    } else {
        throw Bad("transitions is {\"<property>\": {duration, easing?, delay?} | null} or an array of {property, duration, easing?, delay?}");
    }
    return out;
}

void check_transitions(const Value& o) {
    if (given(o, "transitions")) transitions(o["transitions"]);
}

void check_class_names(const std::vector<std::string>& classes) {
    for (const std::string& c : classes) if (!ui::is_identifier(c)) throw Refused("'" + c + "' is not a valid class name (letters, digits, _ and -)");
}

// --- Elements -----------------------------------------------------------------------------------------------------

void create(OpScope& s, const Value& o) {
    const std::string type = text(o, "type");
    const Place at = s.place(o);
    const Keys there = ids(*s.edit.root());
    const Names taken(there.begin(), there.end());
    const std::string id = given(o, "id") ? text(o, "id") : fresh_id(type, taken);
    if (given(o, "id") && taken.contains(id)) throw Refused("Element id '" + id + "' is already used");
    s.run(insert_node("Add " + type, make_node(id, type), at));

    if (given(o, "name")) s.run(rename_node(id, text(o, "name")));
    if (o.find("classes") != nullptr) {
        check_class_names(texts(o, "classes"));
        s.run(set_classes(id, texts(o, "classes")));
    }
    for (const auto& [prop, value] : clearing_fields(o["props"])) if (value) s.run(set_prop({id}, prop, value));
    Declarations style = clearing_fields(o["style"]);
    std::erase_if(style, [](const auto& d) { return !d.second; });
    if (!style.empty()) s.run(set_style({id}, style, "Style " + id));
    if (given(o, "data_source")) s.run(set_data_source(id, text(o, "data_source")));
    if (const Array* bindings = o["bindings"].array()) for (const Value& b : *bindings) s.run(set_binding(id, text(b, "target"), binding_of(b)));
    s.edit.selection = {id};
}

void add_component(OpScope& s, const Value& o) {
    const std::string component = text(o, "component");
    if (component == s.edit.doc.manifest.document_id) throw Refused("A document cannot contain an instance of itself");
    const author::Dependency* listed = s.edit.doc.dependencies.find(component);
    const std::vector<author::Dependency> rows = s.sources.rows ? s.sources.rows(component) : std::vector<author::Dependency>();
    if (listed == nullptr && rows.empty()) {
        throw Refused("No component '" + component + "': it is neither a dependency of this document nor a component in the open project (save the component first;" +
                      " ui_documents lists open ones)");
    }
    if (listed != nullptr && listed->kind != ui::DependencyKind::kComponent) {
        throw Refused(component + " is a " + std::string(ui::word(listed->kind)) + " dependency, not a component");
    }
    s.run(add_instance(component, rows, s.place(o)));
    const std::string id = s.edit.selection.front();
    if (given(o, "name")) s.run(rename_node(id, text(o, "name")));
    for (const auto& [param, value] : clearing_fields(o["params"])) s.run(set_param(id, param, value));
    s.edit.selection = {id};
}

// Runs `inside` for each key inside a component; those of the document itself are what it returns.
Keys own_nodes(OpScope& s, const Keys& keys, const std::function<Command(const std::string& key)>& inside) {
    Keys own;
    for (const std::string& k : keys) {
        if (is_inner(k)) {
            s.require_inner(k);
            s.run(inside(k));
        } else {
            s.edit.require(k);
            own.push_back(k);
        }
    }
    return own;
}

void prop(OpScope& s, const Value& o, const std::optional<ui::Value>& value) {
    const std::string name = text(o, "prop");
    const Keys own = own_nodes(s, s.keys(o, "keys"), [&](const std::string& k) { return override_prop(k, name, value); });
    if (!own.empty()) s.run(set_prop(own, name, value));
}

void style(OpScope& s, const Value& o, const Declarations& declarations) {
    const Keys own = own_nodes(s, s.keys(o, "keys"), [&](const std::string& k) { return override_style(k, declarations, "Override style"); });
    if (!own.empty()) s.run(set_style(own, declarations, "Set style"));
}

// What `from` becomes with `more` behind it and without `less`; each once.
std::vector<std::string> changed(std::vector<std::string> from, const std::vector<std::string>& more, const std::vector<std::string>& less) {
    from.insert(from.end(), more.begin(), more.end());
    std::vector<std::string> out;
    for (std::string& c : from) if (std::ranges::find(less, c) == less.end() && std::ranges::find(out, c) == out.end()) out.push_back(std::move(c));
    return out;
}

void classes(OpScope& s, const Value& o) {
    const std::vector<std::string> add = texts(o, "add"), remove = texts(o, "remove");
    const bool replaces = o.find("classes") != nullptr;
    check_class_names(add);
    check_class_names(remove);
    for (const std::string& k : s.keys(o, "keys")) {
        if (!is_inner(k)) {
            const ui::Node& n = s.edit.require(k);
            const std::vector<std::string> base = replaces ? texts(o, "classes") : n.classes;
            check_class_names(base);
            s.run(set_classes(k, changed(base, add, remove)));
            continue;
        }
        if (replaces) throw Refused("'" + k + "' is inside a component: use add/remove (an override adds or removes classes on top of the component's own)");
        s.require_inner(k);
        const OverrideTarget target = *override_target(k);
        const ui::Override* now = override_of(*s.edit.require(target.instance).instance, target.target);
        const ui::Override old = now == nullptr ? ui::Override{} : *now;
        s.run(override_classes(k, changed(old.add_classes, add, remove), changed(old.remove_classes, remove, add)));
    }
}

void reset(OpScope& s, const Value& o) {
    for (const std::string& k : s.keys(o, "keys")) {
        if (!is_inner(k)) throw Refused("'" + k + "' is a document element, not an instance internal (reset_override takes keys like quit/label)");
        s.run(reset_override(k));
    }
}

// --- Style sheets -------------------------------------------------------------------------------------------------

int rule_index(const OpScope& s, const Value& o) {
    const std::string id = text(o, "sheet");
    const auto sheet = s.edit.doc.styles.find(id);
    if (sheet == s.edit.doc.styles.end()) {
        Keys all;
        for (const auto& [name, unused] : s.edit.doc.styles) all.push_back(name);
        throw Refused("Style sheet '" + id + "' is not part of this document; in-archive sheets: " + ui::bracketed(all));
    }
    if (o["rule"].is_integer()) return whole(o, "rule");
    std::vector<std::string> selectors;
    for (const ui::Rule& r : sheet->second.rules) {
        if (r.selector == text(o, "rule")) return static_cast<int>(selectors.size());
        selectors.push_back(r.selector);
    }
    throw Refused("Sheet '" + id + "' has no rule '" + text(o, "rule") + "'; rules: " + ui::bracketed(selectors));
}

void set_transitions(OpScope& s, const std::string& sheet, int index, const Value& o) {
    if (!given(o, "transitions")) return;
    for (const auto& [property, t] : transitions(o["transitions"])) s.run(set_rule_transition(sheet, index, property, t));
}

void new_rule(OpScope& s, const Value& o) {
    const std::string sheet = text(o, "sheet");
    ui::ValueMap declared;
    for (const auto& [property, value] : clearing_fields(o["style"])) if (value) declared.insert_or_assign(property, *value);
    s.run(add_rule(sheet, text(o, "selector"), declared));
    set_transitions(s, sheet, static_cast<int>(s.edit.doc.styles.find(sheet)->second.rules.size()) - 1, o);
}

void change_rule(OpScope& s, const Value& o) {
    const std::string sheet = text(o, "sheet");
    const int index = rule_index(s, o);
    if (given(o, "selector")) s.run(set_rule_selector(sheet, index, text(o, "selector")));
    for (const auto& [property, value] : clearing_fields(o["style"])) s.run(set_rule_declaration(sheet, index, property, value));
    set_transitions(s, sheet, index, o);
}

Command host_requirement(bool provider, const Value& o) {
    return set_host_requirement(provider, text(o, "id"), given(o, "version") ? std::optional(whole(o, "version")) : std::nullopt, o["optional"].as_bool(false));
}

void clip(OpScope& s, const Value& o) {
    const std::string id = text(o["clip"], "id");
    if (!author::is_part_id(id)) throw Refused("'" + id + "' is not a valid clip id (lowercase, digits, _ - /)");
    ui::Findings findings;
    const ui::Value value = document_value(o["clip"]);
    const std::string entry = author::animation_entry(id);
    ui::RecordReader r(&value, entry, &findings);
    const ui::Clip c = ui::read_clip(r, &id);
    if (findings.has_errors()) throw Refused("Clip '" + id + "': " + findings.list.front().message);
    s.run(put_clip(c));
}

// --- The table ----------------------------------------------------------------------------------------------------

std::vector<Op> make_ops() {
    using enum Shape;
    std::vector<Op> ops;
    const auto op = [&](const char* name, Fields fields, std::vector<std::string> required, std::function<void(OpScope&, const Value&)> apply,
                        std::function<void(const Value&)> check = {}, bool binds = false) {
        ops.push_back({name, std::move(fields), std::move(required), binds, std::move(check), std::move(apply)});
    };
    // One that is a command of its fields alone.
    const auto edit = [&](const char* name, Fields fields, std::vector<std::string> required, std::function<Command(const Value&)> command,
                          std::function<void(const Value&)> check = {}) {
        op(name, std::move(fields), std::move(required), [command = std::move(command)](OpScope& s, const Value& o) { s.run(command(o)); }, std::move(check));
    };
    const auto placed = [](Fields more) {
        Fields out{{"parent", key}, {"index", integer}, {"slot", string}, {"before", key}, {"after", key}};
        out.insert(out.end(), more.begin(), more.end());
        return out;
    };

    // The tree.
    op("create", placed({{"type", string}, {"id", string}, {"name", string}, {"classes", strings}, {"props", object}, {"style", object}, {"data_source", string},
                         {"bindings", bindings}}), {"type"}, create, check_create, true);
    op("add_instance", placed({{"component", string}, {"name", string}, {"params", object}}), {"component"}, add_component, check_place, true);
    op("delete", {{"keys", keys}}, {"keys"}, [](OpScope& s, const Value& o) { s.run(delete_nodes(s.document_nodes(s.keys(o, "keys"), "delete"))); });
    op("move", placed({{"keys", keys}}), {"keys"}, [](OpScope& s, const Value& o) {
        const Keys moved = s.document_nodes(s.keys(o, "keys"), "move");
        s.run(move_nodes(moved, s.place(o)));
    }, check_place);
    op("duplicate", {{"keys", keys}}, {"keys"}, [](OpScope& s, const Value& o) { s.run(duplicate(s.document_nodes(s.keys(o, "keys"), "duplicate"))); }, {}, true);
    op("wrap", {{"keys", keys}, {"type", string}}, {"keys", "type"},
       [](OpScope& s, const Value& o) { s.run(wrap(s.document_nodes(s.keys(o, "keys"), "wrap"), text(o, "type"))); }, check_wrap, true);
    op("reorder", {{"key", key}, {"delta", integer}, {"to", string}}, {"key"}, [](OpScope& s, const Value& o) {
        const std::string id = s.document_node(s.key(o, "key"), "reorder").id;
        s.run(given(o, "to") ? reorder_to_end(id, text(o, "to") == "front") : reorder(id, whole(o, "delta")));
    }, check_reorder);
    op("rename", {{"key", key}, {"name", nullable_string}}, {"key", "name"},
       [](OpScope& s, const Value& o) { s.run(rename_node(s.document_node(s.key(o, "key"), "rename").id, text_or_none(o, "name"))); });

    // The fields of an element; inside a component they become overrides.
    op("set_prop", {{"keys", keys}, {"prop", string}, {"value", any}}, {"keys", "prop", "value"}, [](OpScope& s, const Value& o) { prop(s, o, value_or_none(o, "value")); });
    op("clear_prop", {{"keys", keys}, {"prop", string}}, {"keys", "prop"}, [](OpScope& s, const Value& o) { prop(s, o, std::nullopt); });
    op("set_style", {{"keys", keys}, {"style", object}}, {"keys", "style"}, [](OpScope& s, const Value& o) { style(s, o, clearing_fields(o["style"])); });
    op("clear_style", {{"keys", keys}, {"properties", strings}}, {"keys", "properties"}, [](OpScope& s, const Value& o) {
        Declarations none;
        for (const std::string& p : changed(texts(o, "properties"), {}, {})) none.emplace_back(p, std::nullopt);
        style(s, o, none);
    });
    op("set_classes", {{"keys", keys}, {"classes", strings}, {"add", strings}, {"remove", strings}}, {"keys"}, classes, check_classes);
    op("set_data_source", {{"key", key}, {"path", nullable_string}}, {"key", "path"},
       [](OpScope& s, const Value& o) { s.run(set_data_source(s.document_node(s.key(o, "key"), "set_data_source").id, text_or_none(o, "path"))); });
    op("bind", {{"key", key}, {"target", string}, {"path", string}, {"mode", string}, {"converter", string}}, {"key", "target", "path"},
       [](OpScope& s, const Value& o) { s.run(set_binding(s.document_node(s.key(o, "key"), "bind").id, text(o, "target"), binding_of(o))); }, check_bind);
    op("unbind", {{"key", key}, {"target", string}}, {"key", "target"},
       [](OpScope& s, const Value& o) { s.run(set_binding(s.document_node(s.key(o, "key"), "unbind").id, text(o, "target"), std::nullopt)); });
    op("set_param", {{"key", key}, {"param", string}, {"value", any}}, {"key", "param", "value"},
       [](OpScope& s, const Value& o) { s.run(set_param(s.document_node(s.key(o, "key"), "set_param").id, text(o, "param"), value_or_none(o, "value"))); });
    op("reset_override", {{"keys", keys}}, {"keys"}, reset);

    // The document.
    edit("set_display_name", {{"name", string}}, {"name"}, [](const Value& o) { return set_display_name(text(o, "name")); });
    const Fields host{{"id", string}, {"version", any}, {"optional", boolean}};
    edit("set_host_api", host, {"id", "version"}, [](const Value& o) { return host_requirement(false, o); }, check_host_version);
    edit("set_provider", host, {"id", "version"}, [](const Value& o) { return host_requirement(true, o); }, check_host_version);
    edit("add_sheet", {{"id", string}}, {"id"}, [](const Value& o) { return add_style_sheet(text(o, "id")); });
    edit("attach_sheet", {{"id", string}, {"attached", boolean}}, {"id"}, [](const Value& o) { return attach_style_sheet(text(o, "id"), o["attached"].as_bool(true)); });
    edit("move_sheet", {{"id", string}, {"delta", integer}}, {"id", "delta"}, [](const Value& o) { return move_style_sheet(text(o, "id"), whole(o, "delta")); });
    op("add_rule", {{"sheet", string}, {"selector", string}, {"style", object}, {"transitions", any}}, {"sheet", "selector"}, new_rule, check_transitions);
    op("set_rule", {{"sheet", string}, {"rule", rule}, {"selector", string}, {"style", object}, {"transitions", any}}, {"sheet", "rule"}, change_rule, check_transitions);
    op("remove_rule", {{"sheet", string}, {"rule", rule}}, {"sheet", "rule"}, [](OpScope& s, const Value& o) { s.run(remove_rule(text(o, "sheet"), rule_index(s, o))); });
    op("move_rule", {{"sheet", string}, {"rule", rule}, {"delta", integer}}, {"sheet", "rule", "delta"},
       [](OpScope& s, const Value& o) { s.run(move_rule(text(o, "sheet"), rule_index(s, o), whole(o, "delta"))); });
    edit("set_token", {{"sheet", string}, {"name", string}, {"value", any}}, {"sheet", "name", "value"},
         [](const Value& o) { return set_variable(text(o, "sheet"), text(o, "name"), value_or_none(o, "value")); },
         [](const Value& o) { if (!text(o, "name").starts_with("--")) throw Bad("token names start with -- (\"--accent\")"); });
    edit("set_script", {{"id", string}, {"source", string}}, {"id", "source"}, [](const Value& o) { return set_script(text(o, "id"), text(o, "source")); });
    edit("set_code_behind", {{"module", nullable_string}}, {"module"}, [](const Value& o) { return set_code_behind(text_or_none(o, "module")); });
    op("put_clip", {{"clip", object}}, {"clip"}, clip, check_part("clip", "the clip's id, e.g. \"open\""));
    edit("remove_clip", {{"id", string}}, {"id"}, [](const Value& o) { return remove_clip(text(o, "id")); });
    op("put_state_machine", {{"machine", object}}, {"machine"}, put_state_machine_op, check_part("machine", "the state machine's id"));
    edit("remove_state_machine", {{"id", string}}, {"id"}, [](const Value& o) { return remove_state_machine(text(o, "id")); });

    // The contract of a component.
    edit("set_component_param", {{"name", string}, {"type", string}, {"default", any}, {"index", integer}}, {"name", "type"}, [](const Value& o) {
        return set_component_param(text(o, "name"), value_type(text(o, "type")), value_or_none(o, "default"), given(o, "index") ? std::max(0, whole(o, "index")) : -1);
    }, [](const Value& o) { value_type(text(o, "type")); });
    edit("remove_component_param", {{"name", string}}, {"name"}, [](const Value& o) { return remove_component_param(text(o, "name")); });
    edit("set_component_event", {{"name", string}, {"args", any}}, {"name"}, [](const Value& o) { return set_component_event(text(o, "name"), event_arguments(o["args"])); },
         [](const Value& o) { event_arguments(o["args"]); });
    edit("remove_component_event", {{"name", string}}, {"name"}, [](const Value& o) { return remove_component_event(text(o, "name")); });
    op("set_component_slot", {{"name", string}, {"host", key}}, {"name", "host"},
       [](OpScope& s, const Value& o) { s.run(set_component_slot(text(o, "name"), s.document_node(s.key(o, "host"), "set_component_slot").id)); });
    edit("remove_component_slot", {{"name", string}}, {"name"}, [](const Value& o) { return remove_component_slot(text(o, "name")); });

    op("put_graph", {{"graph", object}}, {"graph"}, put_graph, check_part("graph", "the graph's id, e.g. \"behaviors\""));
    op("remove_graph", {{"id", string}}, {"id"}, remove_graph);

    // What it depends on.
    op("add_dependency", {{"path", string}, {"id", string}, {"kind", string}, {"embed", boolean}, {"optional", boolean}, {"fallback", nullable_string}, {"requires", strings},
                          {"license", nullable_string}}, {}, add_dependency,
       [](const Value& o) { if (!given(o, "path") && !given(o, "id")) throw Bad("give path (a project file) or id + kind"); });
    op("set_dependency", {{"id", string}, {"optional", boolean}, {"fallback", nullable_string}, {"requires", strings}, {"license", nullable_string}}, {"id"}, set_dependency);
    op("remove_dependency", {{"id", string}, {"force", boolean}}, {"id"}, remove_dependency);
    op("embed_dependency", {{"id", string}}, {"id"}, [](OpScope& s, const Value& o) { embed_dependency(s, text(o, "id")); });
    op("refresh_dependency", {{"id", string}}, {"id"}, refresh_dependency);
    op("extract_dependency", {{"id", string}, {"collision", string}}, {"id"}, extract_dependency, [](const Value& o) {
        if (given(o, "collision") && !Names{"fail", "keep_project", "replace"}.contains(text(o, "collision"))) throw Bad("collision is fail, keep_project or replace");
    });
    op("relink_dependency", {{"id", string}, {"path", string}}, {"id", "path"}, relink_dependency);
    op("put_sprite_sheet", {{"id", string}, {"texture", string}, {"sprites", any}, {"skins", any}, {"width", integer}, {"height", integer}}, {}, put_sprite_sheet,
       check_sheet_op);
    return ops;
}

std::size_t distance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> previous(b.size() + 1), current(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); j++) previous[j] = j;
    for (std::size_t i = 1; i <= a.size(); i++) {
        current[0] = i;
        for (std::size_t j = 1; j <= b.size(); j++) {
            current[j] = std::min({current[j - 1] + 1, previous[j] + 1, previous[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        }
        std::swap(previous, current);
    }
    return previous[b.size()];
}

}  // namespace

std::optional<Shape> Op::shape(std::string_view field) const {
    for (const auto& [name_, shape_] : fields) if (name_ == field) return shape_;
    return std::nullopt;
}

std::string Op::usage() const {
    std::string out;
    for (const auto& [field, unused] : fields) out += (out.empty() ? "" : ", ") + field + (std::ranges::find(required, field) == required.end() ? "?" : "");
    if (binds) out += out.empty() ? "as?" : ", as?";
    return name + " {" + out + "}";
}

const std::vector<Op>& all_ops() {
    static const std::vector<Op> kOps = make_ops();
    return kOps;
}

const Op* find_op(std::string_view name) {
    const auto found = std::ranges::find(all_ops(), name, &Op::name);
    return found == all_ops().end() ? nullptr : &*found;
}

std::string_view closest_op(std::string_view name) {
    const auto nearest = std::ranges::min_element(all_ops(), {}, [&](const Op& o) { return distance(name, o.name); });
    return distance(name, nearest->name) <= std::max<std::size_t>(1, name.size() / 3) ? std::string_view(nearest->name) : std::string_view();
}

std::vector<std::string> op_usages() {
    std::vector<std::string> out;
    for (const Op& o : all_ops()) out.push_back(o.usage());
    return out;
}

std::string op_names() {
    std::string out;
    for (const Op& o : all_ops()) out += (out.empty() ? "" : ", ") + o.name;
    return out;
}

}  // namespace mason::editor::uidoc
