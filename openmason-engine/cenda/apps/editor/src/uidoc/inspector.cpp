#include "uidoc/inspector.hpp"

#include "uidoc/images.hpp"
#include "uidoc/op_json.hpp"
#include "uidoc/override_commands.hpp"
#include "uidoc/screen.hpp"

#include <algorithm>
#include <charconv>

namespace mason::editor::uidoc {

namespace {

using Missing = std::invalid_argument;

// The number a float is written as, not the digits a double has of it: 0.1, not 0.10000000149.
double plain(float f) {
    char digits[64];
    const auto end = std::to_chars(digits, digits + sizeof digits, f).ptr;
    double d = f;
    std::from_chars(digits, end, d);
    return d;
}

template <typename Strings>
void put_strings(Value& o, std::string_view field, const Strings& strings) {
    if (!strings.empty()) o.set(field, tool_strings(strings));
}

void put_text(Value& o, std::string_view field, const std::string& text) {
    if (!text.empty()) o.set(field, text);
}

void put_map(Value& o, std::string_view field, const ui::ValueMap& m) {
    if (!m.empty()) o.set(field, tool_value(m));
}

template <typename List, typename Fn>
Value list_of(const List& items, Fn&& value) {
    Array out;
    for (const auto& i : items) out.push_back(value(i));
    return out;
}

template <typename Map>
Keys names_of(const Map& m) {
    Keys out;
    for (const auto& [name, unused] : m) out.push_back(name);
    return out;
}

// --- The tree -----------------------------------------------------------------------------------------------------

Value inner(const Element& e) {
    Value o = Object{{"key", e.key()}, {"type", e.type()}};
    put_text(o, "name", e.name());
    if (const std::vector<Element> children = e.children(); !children.empty()) o.set("children", list_of(children, inner));
    return o;
}

Value node_value(const ui::Node& n, Screen* screen, bool internals) {
    const auto nodes = [&](const ui::NodeList& list) { return list_of(list, [&](const NodePtr& c) { return node_value(*c, screen, internals); }); };
    Value o = Object{{"key", n.id}, {"type", n.type}};
    put_text(o, "name", n.name);
    put_strings(o, "classes", n.classes);
    if (n.instance) {
        o.set("component", n.instance->component);
        if (!n.instance->overrides.empty()) o.set("overrides", static_cast<std::int64_t>(n.instance->overrides.size()));
        if (!n.instance->slots.empty()) {
            Object slots;
            for (const auto& [slot, list] : n.instance->slots) slots.emplace_back(slot, nodes(list));
            o.set("slots", std::move(slots));
        }
        const Element e = internals && screen != nullptr ? screen->find(n.id) : Element();
        if (e) if (const std::vector<Element> children = e.children(); !children.empty()) o.set("internals", list_of(children, inner));
    }
    if (!n.children.empty()) o.set("children", nodes(n.children));
    return o;
}

// --- One element --------------------------------------------------------------------------------------------------

void put_authored(Value& o, const ui::Node& n) {
    o.set("type", n.type);
    put_text(o, "name", n.name);
    put_strings(o, "classes", n.classes);
    put_map(o, "props", n.props);
    put_map(o, "style", n.style);
    put_text(o, "dataSource", n.data_source);
    if (!n.bindings.empty()) {
        o.set("bindings", list_of(n.bindings, [](const ui::Binding& b) {
            Value out = Object{{"target", b.target}, {"path", b.path}};
            if (b.mode != ui::BindingMode::kToTarget) out.set("mode", ui::word(b.mode));
            put_text(out, "converter", b.converter);
            return out;
        }));
    }
    if (n.instance) {
        Value use = Object{{"component", n.instance->component}};
        put_map(use, "params", n.instance->params);
        Keys targets;
        for (const ui::Override& v : n.instance->overrides) targets.push_back(v.target);
        put_strings(use, "overrides", targets);
        put_strings(use, "slots", names_of(n.instance->slots));
        o.set("instanceOf", std::move(use));
    }
    Keys children;
    for (const NodePtr& c : n.children) children.push_back(c->id);
    put_strings(o, "children", children);
}

std::string rule_text(const StyleTrace::Rule& r) { return r.sheet + "#" + std::to_string(r.index) + " " + r.selector; }

std::string origin(const StyleTrace& trace, const StyleTrace::Winner& w) {
    static constexpr std::string_view kLayers[] = {"rule", "inline", "override", "binding", "local", "animation"};
    const std::string layer(kLayers[static_cast<std::size_t>(w.layer)]);
    return w.rule < 0 ? layer : layer + " " + rule_text(trace.rules[static_cast<std::size_t>(w.rule)]);
}

void put_computed(Value& o, Screen& screen, const Element& e) {
    const StyleTrace trace = screen.trace(e);
    Object values;
    for (const auto& [property, value] : e.style().values) {
        const auto winner = trace.winners.find(property);
        if (winner == trace.winners.end()) values.emplace_back(property, tool_value(value));
        else values.emplace_back(property, Object{{"value", tool_value(value)}, {"from", origin(trace, winner->second)}});
    }
    o.set("computed", std::move(values));
    o.set("matchedRules", list_of(trace.rules, [](const StyleTrace::Rule& r) { return Value(rule_text(r) + " (spec " + std::to_string(r.specificity) + ")"); }));
    put_strings(o, "runtimeClasses", e.classes());
}

std::string what_there_is(const ui::Node& root) {
    const Keys all = ids(root);
    return all.size() <= 20 ? ". Elements: " + ui::bracketed(all) : ". " + std::to_string(all.size()) + " elements (ui_tree lists them)";
}

void put_own(Value& o, const ui::Node& root, const std::string& key) {
    const ui::Node* n = find(root, key);
    if (n == nullptr) throw Missing("No element '" + key + "'" + what_there_is(root));
    put_authored(o, *n);
    if (const std::optional<Place> at = locate(root, key)) {
        Value place = Object{{"parent", at->parent}};
        put_text(place, "slot", at->slot);
        place.set("index", at->index);
        o.set("location", std::move(place));
    }
}

void put_inner(Value& o, const ui::Node& root, Screen* screen, const Element& e, const std::string& key) {
    const OverrideTarget t = *override_target(key);
    const ui::Node* instance = find(root, t.instance);
    if (instance == nullptr || !instance->instance) {
        throw Missing("'" + t.instance + "' is not a component instance in this document (internal keys are <instance>/<node>)");
    }
    const std::string& component = instance->instance->component;
    if (!e && screen != nullptr) throw Missing("Component " + component + " has no element '" + t.target + "' (ui_tree with internals lists them)");
    o.set("instance", t.instance);
    o.set("component", component);
    if (e) {
        o.set("type", e.type());
        put_text(o, "name", e.name());
        Value source = Object{};
        if (const ui::Node* n = screen->node(e)) put_authored(source, *n);
        o.set("source", std::move(source));
    }
    if (const ui::Override* v = override_of(*instance->instance, t.target)) {
        Value out = Object{};
        put_map(out, "props", v->props);
        put_map(out, "style", v->style);
        put_strings(out, "addClasses", v->add_classes);
        put_strings(out, "removeClasses", v->remove_classes);
        o.set("override", std::move(out));
    }
}

// --- Style sheets -------------------------------------------------------------------------------------------------

int specificity(const ui::Rule& r, const ui::States& custom) {
    try {
        int most = 0;
        for (const ui::Selector& s : ui::parse_selectors(r.selector, custom)) most = std::max(most, s.specificity);
        return most;
    } catch (const std::exception&) {
        return -1;
    }
}

Value transition_value(const ui::Transition& t) {
    Value o = Object{{"property", t.property}, {"duration", t.duration}, {"easing", ui::word(t.easing.curve)}};
    if (t.delay != 0) o.set("delay", t.delay);
    if (t.easing.bezier) o.set("bezier", Array(t.easing.bezier->begin(), t.easing.bezier->end()));
    return o;
}

Value rules_of(const ui::Sheet& sheet) {
    const ui::States custom(sheet.custom_states.begin(), sheet.custom_states.end());
    Array out;
    for (const ui::Rule& r : sheet.rules) {
        Value o = Object{{"index", static_cast<std::int64_t>(out.size())}, {"selector", r.selector}, {"specificity", specificity(r, custom)}, {"style", tool_value(r.style)}};
        if (!r.transitions.empty()) o.set("transitions", list_of(r.transitions, transition_value));
        out.push_back(std::move(o));
    }
    return out;
}

// --- Sprite sheets ------------------------------------------------------------------------------------------------

Value sprites_of(const author::Dependency& row, const author::Resolver& resolver, const Containers& containers) {
    Value o = Object{{"id", row.id}, {"mode", ui::word(row.mode)}};
    const std::optional<author::SpriteSheet> sheet = find_sheet(resolver, row.id);
    if (!sheet) {
        o.set("problem", "the sheet does not resolve to a readable .sprites.json");
        return o;
    }
    const std::string texture = row.requires_ids.empty() ? sheet->texture : row.requires_ids.front();
    o.set("texture", texture);
    o.set("width", sheet->width);
    o.set("height", sheet->height);
    const Value written = tool_value(author::write_sprites(*sheet));
    for (const char* list : {"sprites", "skins"}) o.set(list, written[list].array() != nullptr ? written[list] : Value(Array{}));

    ui::Findings unused;
    const std::optional<author::Asset> picture = resolver.resolve_one(texture, unused);
    const std::optional<author::Size> size = picture ? author::texture_size(picture->bytes.text(), texture_sizes(containers)) : std::nullopt;
    if (!size) {
        o.set("problem", "texture '" + texture + "' does not resolve to a readable texture");
        return o;
    }
    if (size->width != sheet->width || size->height != sheet->height) o.set("sizeChanged", std::to_string(size->width) + "x" + std::to_string(size->height));
    const author::SheetCheck check = author::check_sprites(*sheet, size->width, size->height, row.id);
    put_strings(o, "regionInvalid", check.regions);
    put_strings(o, "sliceInvalid", check.slices);
    return o;
}

}  // namespace

std::string resolve_key(const ui::Node& root, const std::string& key) {
    if (!key.starts_with('#')) return key;
    const std::size_t slash = std::min(key.find('/'), key.size());
    const std::string name = key.substr(1, slash - 1);
    const ui::Node* found = nullptr;
    author::each_node(root, [&](const ui::Node& n) { if (found == nullptr && !n.name.empty() && n.name == name) found = &n; });
    if (found == nullptr) throw Missing("No element named '" + name + "'; names: " + ui::bracketed(names(root)));
    return found->id + key.substr(slash);
}

Value inspect_contract(const ui::Component& c) {
    const auto param = [](const ui::Param& p) {
        Value o = Object{{"name", p.name}, {"type", ui::word(p.type)}};
        if (p.default_value) o.set("default", tool_value(*p.default_value));
        return o;
    };
    const auto argument = [](const ui::Param& p) { return Value(Object{{"name", p.name}, {"type", ui::word(p.type)}}); };
    return Object{{"params", list_of(c.params, param)},
                  {"events", list_of(c.signals, [&](const ui::SignalDef& s) { return Value(Object{{"name", s.name}, {"args", list_of(s.args, argument)}}); })},
                  {"slots", list_of(c.slots, [](const ui::Slot& s) { return Value(Object{{"name", s.name}, {"host", s.host}}); })}};
}

Value inspect_tree(const author::Archive& doc, Screen* screen, bool internals) {
    Value root = node_value(*doc.document.root, screen, internals);
    if (doc.document.component && doc.manifest.is_component) root.set("contract", inspect_contract(*doc.document.component));
    return root;
}

Value inspect_element(const author::Archive& doc, Screen* screen, const std::string& wanted, bool computed) {
    const ui::Node& root = *doc.document.root;
    const std::string key = resolve_key(root, wanted);
    Value o = Object{{"key", key}};
    const Element e = screen == nullptr ? Element() : screen->find(key);
    if (is_inner(key)) put_inner(o, root, screen, e, key);
    else put_own(o, root, key);
    if (!e) return o;
    const ui::Rect r = e.rect();
    o.set("rect", Object{{"x", plain(r.x)}, {"y", plain(r.y)}, {"w", plain(r.width)}, {"h", plain(r.height)}});
    if (computed) put_computed(o, *screen, e);
    return o;
}

Value inspect_sheets(const author::Archive& doc, Screen* screen, const std::string& wanted) {
    const std::vector<std::string>& attached = doc.document.style_sheets;
    Value o = Object{{"attached", tool_strings(attached)}};
    Array sheets;
    for (const auto& [id, sheet] : doc.styles) {
        Value s = Object{{"id", id}, {"attached", std::ranges::find(attached, id) != attached.end()}};
        put_map(s, "tokens", sheet.variables);
        put_strings(s, "customStates", sheet.custom_states);
        s.set("rules", rules_of(sheet));
        sheets.push_back(std::move(s));
    }
    o.set("sheets", std::move(sheets));
    if (wanted.empty()) return o;

    const std::string key = resolve_key(*doc.document.root, wanted);
    const Element e = screen == nullptr ? Element() : screen->find(key);
    if (!e) throw Missing("No laid-out element '" + key + "' to match rules against");
    const StyleTrace trace = screen->trace(e);
    Array matching;
    for (const StyleTrace::Rule& r : trace.rules) {
        matching.push_back(Object{{"sheet", r.sheet}, {"index", r.index}, {"selector", r.selector}, {"specificity", r.specificity},
                                  {"contributes", trace.contributes(static_cast<int>(matching.size()))}});
    }
    o.set("matching", std::move(matching));
    return o;
}

Value inspect_sprites(const author::Archive& doc, const author::Sources& sources, const Containers& containers) {
    const author::Resolver resolver(doc, sources);
    Array sheets;
    for (const author::Dependency& row : doc.dependencies.rows) {
        if (row.kind == ui::DependencyKind::kSprites) sheets.push_back(sprites_of(row, resolver, containers));
    }
    return Object{{"sheets", std::move(sheets)}};
}

}  // namespace mason::editor::uidoc
