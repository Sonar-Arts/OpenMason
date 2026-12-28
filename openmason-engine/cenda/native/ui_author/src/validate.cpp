#include "validate.hpp"

#include "style.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace mason::ui::author {

namespace {

constexpr double kMaxCoordinate = 1e7;
constexpr std::size_t kMaxDependencies = 4096, kMaxCycleReports = 16, kMaxCyclePath = 8;
constexpr int kSchemaMajor = 1;

using Names = std::set<std::string, std::less<>>;

std::string at(const std::string& pointer, std::size_t i) { return pointer + "/" + std::to_string(i); }
bool seconds(double s) { return s >= 0 && s <= kMaxSeconds; }
std::string span() { return "[0, " + java_text(kMaxSeconds) + "] s"; }

std::string bezier_problem(const Easing& e) {
    if (!e.bezier) return {};
    const auto [x1, y1, x2, y2] = *e.bezier;
    if (!(x1 >= 0 && x1 <= 1 && x2 >= 0 && x2 <= 1)) return "bezier x values must lie in [0, 1]";
    if (!(y1 >= -10 && y1 <= 10 && y2 >= -10 && y2 <= 10)) return "bezier y values must lie in [-10, 10]";
    return {};
}

class Validator {
public:
    Validator(const Archive& a, Findings& d) : a_(a), d_(d) {}

    void run() {
        manifest();
        document();
        for (const auto& [id, s] : a_.styles) sheet(s);
        for (const auto& [id, g] : a_.graphs) graph(g);
        for (const auto& [id, c] : a_.animations) clip(c);
        for (const auto& [id, m] : a_.state_machines) machine(m);
        for (const auto& [id, source] : a_.scripts) part_id(id, script_entry(id));
        features();
        dependencies();
        for (const auto& [name, bytes] : a_.extra) d_.info("UNKNOWN_ENTRY", name, "", "Unrecognized entry preserved verbatim");
        entry_names();
    }

private:
    // --- Manifest and entries ---

    void manifest() {
        const Manifest& m = a_.manifest;
        if (!is_logical_id(m.document_id)) d_.error("INVALID_ID", kManifest, "/documentId", "Invalid document id '" + m.document_id + "'");
        if (m.schema.major != kSchemaMajor) d_.error("UNSUPPORTED_SCHEMA_VERSION", kManifest, "/schemaVersion", "Schema " + m.schema.text() + " cannot be written as major " + std::to_string(kSchemaMajor));
        if (m.ui_api < 0 || m.ui_api > kMaxVersion) d_.error("INVALID_VALUE", kManifest, "/uiApi", "uiApi must be in [0, " + std::to_string(kMaxVersion) + "]");
        check_features(m.features, d_);
        hosts(m.host_apis, "/hostApis");
        hosts(m.providers, "/providers");
    }

    void hosts(const std::vector<HostRequirement>& list, const std::string& pointer) {
        Names seen;
        for (std::size_t i = 0; i < list.size(); i++) {
            const HostRequirement& h = list[i];
            if (!is_logical_id(h.id) && !is_widget_type(h.id)) d_.error("INVALID_ID", kManifest, at(pointer, i) + "/id", "Invalid host id '" + h.id + "'");
            if (h.version < 1 || h.version > kMaxVersion) d_.error("INVALID_VALUE", kManifest, at(pointer, i) + "/version", "Version must be >= 1");
            if (!seen.insert(h.id).second) d_.error("DUPLICATE_ID", kManifest, at(pointer, i) + "/id", "'" + h.id + "' listed twice");
        }
    }

    void entry_names() {
        std::vector<std::string> names{std::string(kManifest), std::string(kDocument), std::string(kDependencies)};
        const auto parts = [&](const auto& map, auto&& entry) { for (const auto& [id, part] : map) names.push_back(entry(id)); };
        parts(a_.styles, style_entry);
        parts(a_.graphs, graph_entry);
        parts(a_.animations, animation_entry);
        parts(a_.state_machines, state_machine_entry);
        parts(a_.scripts, script_entry);
        for (const ByteMap* m : {&a_.assets, &a_.editor, &a_.extra}) for (const auto& [name, bytes] : *m) names.push_back(name);
        check_paths(names, d_);
    }

    void part_id(const std::string& id, const std::string& entry) {
        if (!is_part_id(id)) d_.error("INVALID_ID", entry, "", "Invalid part id '" + id + "'");
    }

    // --- The element tree ---

    void doc_error(std::string_view code, const std::string& pointer, std::string message) { d_.error(code, kDocument, pointer, std::move(message)); }

    void document() {
        const Content& doc = a_.document;
        node(*doc.root, "/root");
        for (std::size_t i = 0; i < doc.style_sheets.size(); i++) {
            const std::string& ref = doc.style_sheets[i];
            if (is_dependency_ref(ref)) dependency_ref(ref, DependencyKind::kStylesheet, at("/styleSheets", i));
            else if (!a_.styles.contains(ref)) doc_error("UNRESOLVED_REFERENCE", at("/styleSheets", i), "No style sheet '" + ref + "' in the archive");
        }
        if (const std::string& code = doc.code_behind; !code.empty()) {
            if (is_dependency_ref(code)) dependency_ref(code, DependencyKind::kScript, "/codeBehind");
            else if (!a_.scripts.contains(code)) doc_error("UNRESOLVED_REFERENCE", "/codeBehind", "No script '" + code + "' in the archive");
        }
        if (a_.manifest.is_component && !doc.component) doc_error("INCONSISTENT_MANIFEST", "/component", "A component document must declare its contract");
        if (!a_.manifest.is_component && doc.component) doc_error("INCONSISTENT_MANIFEST", "/component", "Only component documents declare a contract");
        if (doc.component) component(*doc.component);
    }

    void node(const Node& n, const std::string& p) {
        if (!is_local_id(n.id)) doc_error("INVALID_ID", p + "/id", "Invalid node id '" + n.id + "'");
        else if (!node_ids_.insert(n.id).second) doc_error("DUPLICATE_ID", p + "/id", "Node id '" + n.id + "' is used more than once");
        if (!n.name.empty() && !is_identifier(n.name)) doc_error("INVALID_ID", p + "/name", "Invalid node name '" + n.name + "'");
        widget(n, p);
        for (std::size_t i = 0; i < n.classes.size(); i++) if (!is_identifier(n.classes[i])) doc_error("INVALID_ID", at(p + "/classes", i), "Invalid class name '" + n.classes[i] + "'");
        style(n.style, kDocument, p + "/style");
        if (!n.data_source.empty() && !is_data_path(n.data_source)) doc_error("INVALID_VALUE", p + "/dataSource", "Invalid data path '" + n.data_source + "'");
        Names targets;
        for (std::size_t i = 0; i < n.bindings.size(); i++) binding(n.bindings[i], at(p + "/bindings", i), targets);
        if (n.instance) instance(*n.instance, p + "/instance");
        for (std::size_t i = 0; i < n.children.size(); i++) node(*n.children[i], at(p + "/children", i));
    }

    void widget(const Node& n, const std::string& p) {
        if (!is_widget_type(n.type)) return doc_error("INVALID_VALUE", p + "/type", "Invalid widget type '" + n.type + "'");
        if (n.type_version < 1 || n.type_version > kMaxVersion) doc_error("INVALID_VALUE", p + "/typeVersion", "typeVersion must be >= 1");
        if (is_dependency_ref(n.type)) {
            if (std::ranges::find(a_.manifest.providers, n.type, &HostRequirement::id) == a_.manifest.providers.end()) {
                doc_error("UNRESOLVED_REFERENCE", p + "/type", "Provider widget '" + n.type + "' is not declared in manifest providers");
            }
        } else if (!is_widget_alias(n.type)) {  // a game's old bare name: its registry knows the version
            const int supported = supported_widget_version(n.type);
            if (supported == 0) doc_error("UNSUPPORTED_WIDGET_VERSION", p + "/type", "Unknown widget type '" + n.type + "'");
            else if (n.type_version > supported) {
                doc_error("UNSUPPORTED_WIDGET_VERSION", p + "/typeVersion", n.type + " v" + std::to_string(n.type_version) + " is newer than supported v" + std::to_string(supported));
            }
        }
        const bool is_instance = n.type == "Instance";
        if (is_instance && !n.instance) doc_error("MISSING_FIELD", p + "/instance", "Instance node has no instance data");
        if (!is_instance && n.instance) doc_error("INVALID_VALUE", p + "/instance", "Only Instance nodes carry instance data");
        if (is_instance && !n.children.empty()) doc_error("INVALID_VALUE", p + "/children", "Instance content goes in named slots, not children");
    }

    void binding(const Binding& b, const std::string& p, Names& targets) {
        if (const std::string problem = target_problem(b.target); !problem.empty()) {
            doc_error("INVALID_VALUE", p + "/target", problem);
        } else if (b.target.starts_with("style:") && !known_property(b.target.substr(6))) {
            d_.warning("UNKNOWN_FIELD_PRESERVED", kDocument, p + "/target", "Unknown style property in '" + b.target + "'");
        }
        if (!targets.insert(b.target).second) doc_error("DUPLICATE_ID", p + "/target", "Target '" + b.target + "' is bound twice");
        if (!is_data_path(b.path)) doc_error("INVALID_VALUE", p + "/path", "Invalid data path '" + b.path + "'");
        if (!b.converter.empty() && !is_local_id(b.converter)) doc_error("INVALID_ID", p + "/converter", "Invalid converter name '" + b.converter + "'");
    }

    void instance(const ComponentUse& use, const std::string& p) {
        if (use.component == a_.manifest.document_id) doc_error("RECURSIVE_COMPONENT", p + "/component", "A component cannot instantiate itself");
        else dependency_ref(use.component, DependencyKind::kComponent, p + "/component");
        for (const auto& [name, value] : use.params) if (!is_identifier(name)) doc_error("INVALID_ID", p + "/params", "Invalid parameter name '" + name + "'");
        for (std::size_t i = 0; i < use.overrides.size(); i++) {
            const Override& o = use.overrides[i];
            const std::string op = at(p + "/overrides", i);
            if (!is_override_target(o.target)) doc_error("INVALID_ID", op + "/target", "Invalid override target '" + o.target + "'");
            style(o.style, kDocument, op + "/style");
            if (i > 0 && use.overrides[i - 1].target == o.target) doc_error("DUPLICATE_ID", op + "/target", "Two overrides target '" + o.target + "'");
        }
        for (const auto& [slot, content] : use.slots) {
            if (!is_identifier(slot)) doc_error("INVALID_ID", p + "/slots", "Invalid slot name '" + slot + "'");
            for (std::size_t i = 0; i < content.size(); i++) node(*content[i], at(p + "/slots/" + slot, i));
        }
    }

    void component(const Component& c) {
        params(c.params, "/component/params");
        Names names;
        for (std::size_t i = 0; i < c.signals.size(); i++) {
            const std::string& name = c.signals[i].name;
            const std::string p = at("/component/events", i);
            if (!is_identifier(name) || !names.insert(name).second) doc_error("DUPLICATE_ID", p, "Invalid or duplicate event '" + name + "'");
            params(c.signals[i].args, p + "/args");
        }
        names.clear();
        for (std::size_t i = 0; i < c.slots.size(); i++) {
            const Slot& s = c.slots[i];
            const std::string p = at("/component/slots", i);
            if (!is_identifier(s.name) || !names.insert(s.name).second) doc_error("DUPLICATE_ID", p, "Invalid or duplicate slot '" + s.name + "'");
            if (!node_ids_.contains(s.host)) doc_error("UNRESOLVED_REFERENCE", p + "/host", "No node '" + s.host + "'");
        }
    }

    void params(const std::vector<Param>& list, const std::string& pointer) {
        Names names;
        for (std::size_t i = 0; i < list.size(); i++) {
            const Param& p = list[i];
            if (!is_identifier(p.name) || !names.insert(p.name).second) doc_error("DUPLICATE_ID", at(pointer, i) + "/name", "Invalid or duplicate parameter '" + p.name + "'");
            if (p.default_value && !accepts(p.type, *p.default_value)) doc_error("WRONG_TYPE", at(pointer, i) + "/default", "Default does not fit type " + std::string(word(p.type)));
        }
    }

    void dependency_ref(const std::string& id, DependencyKind kind, const std::string& pointer) {
        const Dependency* dep = a_.dependencies.find(id);
        if (dep == nullptr) doc_error("UNRESOLVED_REFERENCE", pointer, "'" + id + "' is not in dependencies.json");
        else if (dep->kind != kind) doc_error("UNRESOLVED_REFERENCE", pointer, "'" + id + "' is a " + std::string(word(dep->kind)) + ", not a " + std::string(word(kind)));
    }

    static bool known_property(std::string_view name) { return property_kind(name).has_value() || is_custom_property(name); }

    void style(const ValueMap& declared, std::string_view entry, const std::string& pointer) {
        for (const auto& [key, value] : declared) {
            const std::string p = pointer + "/" + pointer_escaped(key);
            if (!known_property(key)) {
                d_.warning("UNKNOWN_FIELD_PRESERVED", entry, p, "Unknown style property '" + key + "' preserved");
                continue;
            }
            if (const std::string problem = style_problem(key, value); !problem.empty()) {
                d_.error("INVALID_VALUE", entry, p, key + ": " + problem);
            } else if (const std::string* s = value.string(); s != nullptr && property_kind(key) == PropertyKind::kString && *s != "none" && !s->starts_with("var(")) {
                asset_ref(*s, entry, p);
            }
        }
    }

    void asset_ref(const std::string& value, std::string_view entry, const std::string& pointer) {
        const auto ref = parse_sprite_ref(value);
        const std::string& id = ref ? ref->sheet : value;
        const Dependency* dep = a_.dependencies.find(id);
        if (dep == nullptr) {
            d_.error("UNRESOLVED_REFERENCE", entry, pointer, "'" + id + "' is not in dependencies.json");
        } else if (ref && dep->kind != DependencyKind::kSprites) {
            d_.error("UNRESOLVED_REFERENCE", entry, pointer, "'" + value + "' names a sprite, but '" + id + "' is a " + std::string(word(dep->kind)) + ", not a sprites sheet");
        } else if (!ref && dep->kind == DependencyKind::kSprites) {
            d_.error("UNRESOLVED_REFERENCE", entry, pointer, "'" + value + "' is a sprite sheet; reference one of its sprites as '" + value + "#<name>'");
        }
    }

    // --- Sheets, graphs, clips, machines ---

    void sheet(const Sheet& s) {
        const std::string e = style_entry(s.id);
        part_id(s.id, e);
        for (const std::string& state : s.custom_states) if (!is_identifier(state) || is_built_in_state(state)) d_.error("INVALID_ID", e, "/customStates", "Invalid or built-in custom state '" + state + "'");
        for (const auto& [name, value] : s.variables) if (!is_custom_property(name)) d_.error("INVALID_ID", e, "/variables", "Variable '" + name + "' must look like --name");
        const States states(s.custom_states.begin(), s.custom_states.end());
        for (std::size_t i = 0; i < s.rules.size(); i++) {
            const Rule& rule = s.rules[i];
            const std::string p = at("/rules", i);
            if (const std::string problem = selector_problem(rule.selector, states); !problem.empty()) d_.error("INVALID_VALUE", e, p + "/selector", problem);
            style(rule.style, e, p + "/style");
            for (std::size_t t = 0; t < rule.transitions.size(); t++) {
                const Transition& tr = rule.transitions[t];
                const std::string tp = at(p + "/transitions", t);
                if (!known_property(tr.property) && tr.property != "all") d_.warning("UNKNOWN_FIELD_PRESERVED", e, tp + "/property", "Unknown transition property '" + tr.property + "'");
                if (!seconds(tr.duration) || !seconds(tr.delay)) d_.error("INVALID_VALUE", e, tp, "Duration and delay must be in " + span());
                if (const std::string problem = bezier_problem(tr.easing); !problem.empty()) d_.error("INVALID_VALUE", e, tp + "/bezier", problem);
                if (t > 0 && rule.transitions[t - 1].property == tr.property) d_.error("DUPLICATE_ID", e, tp, "Property transitions twice");
            }
        }
    }

    void graph(const Graph& g) {
        const std::string e = graph_entry(g.id);
        part_id(g.id, e);
        Names names;
        for (std::size_t i = 0; i < g.variables.size(); i++) {
            const Param& v = g.variables[i];
            const std::string p = at("/variables", i);
            if (!is_local_id(v.name) || !names.insert(v.name).second) d_.error("DUPLICATE_ID", e, p, "Invalid or duplicate variable '" + v.name + "'");
            if (v.default_value && !accepts(v.type, *v.default_value)) d_.error("WRONG_TYPE", e, p + "/default", "Default does not fit " + std::string(word(v.type)));
        }
        graph_body(g.nodes, g.edges, e, "");
        names.clear();
        for (std::size_t i = 0; i < g.functions.size(); i++) {
            const GraphFunction& f = g.functions[i];
            const std::string p = at("/functions", i);
            if (!is_local_id(f.id) || !names.insert(f.id).second) d_.error("DUPLICATE_ID", e, p + "/id", "Invalid or duplicate function '" + f.id + "'");
            graph_body(f.nodes, f.edges, e, p);
        }
    }

    void graph_body(const std::vector<GraphNode>& nodes, const std::vector<GraphEdge>& edges, const std::string& e, const std::string& pointer) {
        Names ids;
        for (std::size_t i = 0; i < nodes.size(); i++) {
            const GraphNode& n = nodes[i];
            const std::string p = at(pointer + "/nodes", i);
            if (!is_local_id(n.id) || !ids.insert(n.id).second) d_.error("DUPLICATE_ID", e, p + "/id", "Invalid or duplicate node '" + n.id + "'");
            if (n.kind_version < 1 || n.kind_version > kMaxVersion || !(std::abs(n.x) <= kMaxCoordinate) || !(std::abs(n.y) <= kMaxCoordinate)) {
                d_.error("INVALID_VALUE", e, p, "kindVersion >= 1 and |x|, |y| <= " + java_text(kMaxCoordinate) + " required");
            }
            if (!is_node_kind(n.kind)) d_.error("INVALID_VALUE", e, p + "/kind", "Invalid node kind '" + n.kind + "'");
        }
        for (std::size_t i = 0; i < edges.size(); i++) {
            const GraphEdge& edge = edges[i];
            const std::string p = at(pointer + "/edges", i);
            if (!ids.contains(edge.from_node) || !ids.contains(edge.to_node)) d_.error("UNRESOLVED_REFERENCE", e, p, "Edge connects a missing node");
            if (!is_identifier(edge.from_port) || !is_identifier(edge.to_port)) d_.error("INVALID_ID", e, p, "Invalid port name");
            if (i > 0 && edges[i - 1] == edge) d_.error("DUPLICATE_ID", e, p, "Duplicate edge");
        }
    }

    void clip(const Clip& c) {
        const std::string e = animation_entry(c.id);
        part_id(c.id, e);
        if (!seconds(c.duration)) d_.error("INVALID_VALUE", e, "/duration", "Duration must be in " + span());
        for (std::size_t i = 0; i < c.tracks.size(); i++) {
            const AnimTrack& t = c.tracks[i];
            const std::string p = at("/tracks", i);
            if (!node_ids_.contains(t.target)) d_.error("UNRESOLVED_REFERENCE", e, p + "/target", "No node with id '" + t.target + "'");
            if (const std::string problem = target_problem(t.property); !problem.empty()) d_.error("INVALID_VALUE", e, p + "/property", problem);
            else if (t.property.starts_with("style:")) track_values(t, e, p);
            if (i > 0 && c.tracks[i - 1].target == t.target && c.tracks[i - 1].property == t.property) d_.error("DUPLICATE_ID", e, p, "Two tracks animate " + t.target + " " + t.property);
            double previous = -1;
            for (std::size_t k = 0; k < t.keys.size(); k++) {
                const AnimKey& key = t.keys[k];
                if (const std::string problem = bezier_problem(key.easing); !problem.empty()) d_.error("INVALID_VALUE", e, at(p + "/keys", k) + "/bezier", problem);
                if (!(key.time >= 0) || !(key.time > previous) || !(key.time <= c.duration)) {
                    d_.error("INVALID_VALUE", e, at(p + "/keys", k) + "/time", "Key times must increase strictly and stay within the duration");
                }
                previous = key.time;
            }
        }
        for (std::size_t i = 0; i < c.events.size(); i++) {
            if (!(c.events[i].time >= 0) || !(c.events[i].time <= c.duration)) d_.error("INVALID_VALUE", e, at("/events", i) + "/time", "Event after the end of the clip");
        }
    }

    void track_values(const AnimTrack& t, const std::string& e, const std::string& p) {
        const std::string property = t.property.substr(6);
        if (!known_property(property)) return d_.warning("UNKNOWN_FIELD_PRESERVED", e, p + "/property", "Unknown style property '" + property + "'");
        for (std::size_t k = 0; k < t.keys.size(); k++) {
            const std::string* s = t.keys[k].value.string();
            if (s != nullptr && s->starts_with("var(--")) continue;
            if (const std::string problem = style_problem(property, t.keys[k].value); !problem.empty()) d_.error("INVALID_VALUE", e, at(p + "/keys", k) + "/value", problem);
        }
    }

    void machine(const StateMachine& m) {
        static constexpr std::string_view kInteraction[] = {"disabled", "pressed", "hover", "focused", "normal"};
        const std::string e = state_machine_entry(m.id);
        part_id(m.id, e);
        const auto clip_ref = [&](const std::optional<std::string>& clip, const std::string& p) {
            if (clip && !a_.animations.contains(*clip)) d_.error("UNRESOLVED_REFERENCE", e, p, "No clip '" + *clip + "'");
        };
        Names names;
        for (std::size_t i = 0; i < m.states.size(); i++) {
            const StateMachine::State& s = m.states[i];
            const std::string p = at("/states", i);
            if (!is_identifier(s.name) || !names.insert(s.name).second) d_.error("INVALID_ID", e, p + "/name", "Invalid or duplicate state '" + s.name + "'");
            if (m.interaction && std::ranges::find(kInteraction, s.name) == std::end(kInteraction)) d_.error("INVALID_VALUE", e, p + "/name", "Interaction states are " + bracketed(kInteraction));
            clip_ref(s.clip, p + "/clip");
        }
        if (!names.contains(m.initial)) d_.error("UNRESOLVED_REFERENCE", e, "/initial", "No state '" + m.initial + "'");
        if (m.interaction && (!m.element || !node_ids_.contains(*m.element))) {
            d_.error("UNRESOLVED_REFERENCE", e, "/element", "An interaction machine needs the id of the node whose states drive it");
        } else if (!m.interaction && m.element) {
            d_.warning("UNKNOWN_FIELD_PRESERVED", e, "/element", "Only interaction machines read 'element'");
        }
        for (std::size_t i = 0; i < m.transitions.size(); i++) {
            const StateMachine::Change& t = m.transitions[i];
            const std::string p = at("/transitions", i);
            if (t.from != "*" && !names.contains(t.from)) d_.error("UNRESOLVED_REFERENCE", e, p + "/from", "No state '" + t.from + "'");
            if (!names.contains(t.to)) d_.error("UNRESOLVED_REFERENCE", e, p + "/to", "No state '" + t.to + "'");
            if (!seconds(t.blend)) d_.error("INVALID_VALUE", e, p + "/blend", "Blend must be in " + span());
            if (i > 0 && m.transitions[i - 1].from == t.from && m.transitions[i - 1].to == t.to) d_.error("DUPLICATE_ID", e, p, "Two transitions from " + t.from + " to " + t.to);
            clip_ref(t.clip, p + "/clip");
            clip_ref(t.reduced, p + "/reduced");
        }
    }

    // --- Features ---

    void need(std::string_view f, std::string_view entry, const std::string& pointer, const std::string& what) {
        if (f.empty() || std::ranges::binary_search(a_.manifest.features, f)) return;
        d_.error("UNDECLARED_FEATURE", entry, pointer, what + " needs \"" + std::string(f) + "\" in the manifest's requires");
    }

    void features() {
        feature_node(*a_.document.root, "/root");
        if (!std::ranges::binary_search(a_.manifest.features, feature::kSprites)) {
            if (const std::string ref = first_sprite_ref(a_); !ref.empty()) need(feature::kSprites, kManifest, "/requires", "sprite reference '" + ref + "'");
        }
        if (!a_.state_machines.empty() && !std::ranges::binary_search(a_.manifest.features, feature::kStates)) {
            d_.error("UNDECLARED_FEATURE", kManifest, "/requires", "state machines need \"" + std::string(feature::kStates) + "\" in the manifest's requires");
        }
        for (const auto& [id, sheet] : a_.styles) {
            const std::string entry = style_entry(id);
            for (std::size_t i = 0; i < sheet.rules.size(); i++) {
                const Rule& r = sheet.rules[i];
                const std::string p = at("/rules", i);
                if (const std::string_view f = selector_feature(r.selector); !f.empty() && !std::ranges::binary_search(a_.manifest.features, f)) {
                    d_.error("UNDECLARED_FEATURE", entry, p + "/selector", "selector " + r.selector + " uses a pseudo-state that needs \"" + std::string(f) + "\" in the manifest's requires");
                }
                feature_style(r.style, entry, p + "/style");
                for (std::size_t t = 0; t < r.transitions.size(); t++) if (r.transitions[t].easing.bezier) need(feature::kMotion, entry, at(p + "/transitions", t) + "/bezier", "a bezier timing curve");
            }
        }
        for (const auto& [id, clip] : a_.animations) {
            const std::string entry = animation_entry(id);
            for (std::size_t t = 0; t < clip.tracks.size(); t++) {
                const AnimTrack& track = clip.tracks[t];
                const std::string p = at("/tracks", t);
                need(track_feature(track.property), entry, p + "/property", "track " + track.property);
                for (std::size_t k = 0; k < track.keys.size(); k++) if (track.keys[k].easing.bezier) need(feature::kMotion, entry, at(p + "/keys", k) + "/bezier", "a bezier timing curve");
            }
        }
    }

    void feature_node(const Node& n, const std::string& p) {
        need(widget_feature(n.type), kDocument, p + "/type", n.type);
        const auto props = [&](const ValueMap& m, const std::string& pointer) { for (const auto& [name, v] : m) need(prop_feature(name), kDocument, pointer + "/" + name, "property " + name); };
        props(n.props, p + "/props");
        feature_style(n.style, kDocument, p + "/style");
        if (n.instance) {
            for (std::size_t i = 0; i < n.instance->overrides.size(); i++) {
                const std::string op = at(p + "/instance/overrides", i);
                props(n.instance->overrides[i].props, op + "/props");
                feature_style(n.instance->overrides[i].style, kDocument, op + "/style");
            }
            for (const auto& [slot, nodes] : n.instance->slots) for (std::size_t i = 0; i < nodes.size(); i++) feature_node(*nodes[i], at(p + "/instance/slots/" + slot, i));
        }
        for (std::size_t i = 0; i < n.children.size(); i++) feature_node(*n.children[i], at(p + "/children", i));
    }

    void feature_style(const ValueMap& style, std::string_view entry, const std::string& pointer) {
        for (const auto& [key, value] : style) need(style_feature(key, value), entry, pointer + "/" + key, key == "overflow" ? "overflow: scroll" : "property " + key);
    }

    // --- Dependencies ---

    void dependencies() {
        const std::vector<Dependency>& rows = a_.dependencies.rows;
        const auto error = [&](std::string_view code, const std::string& p, std::string message) { d_.error(code, kDependencies, p, std::move(message)); };
        if (rows.size() > kMaxDependencies) return error("LIMIT_EXCEEDED", "/dependencies", "More than " + std::to_string(kMaxDependencies) + " rows");
        std::map<std::string_view, const Dependency*> by_id;
        Names used;
        for (std::size_t i = 0; i < rows.size(); i++) {
            const Dependency& dep = rows[i];
            const std::string p = at("/dependencies", i);
            if (!is_logical_id(dep.id)) error("INVALID_ID", p + "/id", "Invalid dependency id '" + dep.id + "'");
            if (!by_id.emplace(dep.id, &dep).second) error("DUPLICATE_ID", p + "/id", "Dependency '" + dep.id + "' is listed twice");
            if (dep.size < 0) error("INVALID_VALUE", p + "/size", "Size cannot be negative");
            if (!is_sha256(dep.sha256)) error("INVALID_VALUE", p + "/sha256", "Expected 64 lowercase hex digits");
            if (const std::string problem = dep.source_hint ? path_problem(*dep.source_hint) : ""; !problem.empty()) {
                error("UNSAFE_ENTRY_PATH", p + "/sourceHint", "Source hints are project-relative paths: " + problem);
            }
            if ((dep.kind == DependencyKind::kFont || dep.kind == DependencyKind::kSound) && !dep.license) {
                d_.warning("MISSING_FIELD", kDependencies, p + "/license", "Fonts and sounds should carry licence provenance");
            }
            if (dep.embedded()) {
                embedded(dep, p);
                if (dep.entry) used.insert(*dep.entry);
            } else if (dep.entry) {
                error("INVALID_VALUE", p + "/entry", "Shared dependencies have no archive entry");
            }
            if (dep.fallback && !dep.optional) error("INVALID_VALUE", p + "/fallback", "Only optional dependencies have a fallback");
        }
        for (std::size_t i = 0; i < rows.size(); i++) {
            const std::string p = at("/dependencies", i);
            for (const std::string& id : rows[i].requires_ids) if (!by_id.contains(id)) error("UNRESOLVED_REFERENCE", p + "/requires", "'" + id + "' is not in the table");
            if (rows[i].fallback && !by_id.contains(*rows[i].fallback)) error("UNRESOLVED_REFERENCE", p + "/fallback", "'" + *rows[i].fallback + "' is not in the table");
        }
        cycles(by_id);
        for (const auto& [entry, bytes] : a_.assets) if (!used.contains(entry)) d_.warning("ORPHAN_ENTRY", entry, "", "No embedded dependency references this asset; preserved");
    }

    void embedded(const Dependency& dep, const std::string& p) {
        if (!dep.entry || !dep.entry->starts_with(kAssets)) return d_.error("INVALID_VALUE", kDependencies, p + "/entry", "Embedded dependencies live under assets/");
        const auto bytes = a_.assets.find(*dep.entry);
        if (bytes == a_.assets.end()) {
            d_.error("MISSING_ENTRY", kDependencies, p + "/entry", "Embedded snapshot '" + *dep.entry + "' is missing");
        } else if (bytes->second.sha256() != dep.sha256 || (dep.size != 0 && static_cast<int64_t>(bytes->second.size()) != dep.size)) {
            d_.error("HASH_MISMATCH", *dep.entry, "", "Bytes do not match the hash/size recorded for '" + dep.id + "'");
        }
    }

    // Depth first without recursion: a chain may be as long as the table.
    void cycles(const std::map<std::string_view, const Dependency*>& by_id) {
        std::map<std::string_view, bool> on_path;  // absent: not seen; false: done
        std::vector<std::string_view> path;
        std::vector<std::size_t> next;
        std::size_t reported = 0;
        const auto enter = [&](std::string_view id) { on_path[id] = true, path.push_back(id), next.push_back(0); };
        for (const auto& [start, row] : by_id) {
            if (on_path.contains(start)) continue;
            enter(start);
            while (!path.empty()) {
                const std::vector<std::string>& needs = by_id.at(path.back())->requires_ids;
                if (next.back() == needs.size()) {
                    on_path[path.back()] = false;
                    path.pop_back(), next.pop_back();
                    continue;
                }
                const std::string& id = needs[next.back()++];
                const auto state = on_path.find(id);
                if (state == on_path.end()) {
                    if (const auto known = by_id.find(id); known != by_id.end()) enter(known->first);
                } else if (state->second && reported++ < kMaxCycleReports) {
                    const auto from = std::ranges::find(path, std::string_view(id));
                    const auto members = static_cast<std::size_t>(path.end() - from);
                    std::string shown;
                    for (std::size_t i = 0; i < std::min(members, kMaxCyclePath); i++) shown.append(i > 0 ? " -> " : "").append(from[static_cast<std::ptrdiff_t>(i)]);
                    if (members > kMaxCyclePath) shown += " -> ... (" + std::to_string(members) + " members)";
                    d_.error("DEPENDENCY_CYCLE", kDependencies, "", "Dependency cycle: " + shown + " -> " + id);
                }
            }
        }
    }

    const Archive& a_;
    Findings& d_;
    Names node_ids_;
};

class CycleWalk {
public:
    CycleWalk(const std::function<const Archive*(const std::string&)>& lookup, Findings& d) : lookup_(lookup), d_(d) {}

    void walk(const Archive& doc) {
        const std::string& id = doc.manifest.document_id;
        if (const auto from = std::ranges::find(path_, id); from != path_.end()) {
            std::string cycle;
            for (auto i = from; i != path_.end(); ++i) cycle += *i + " -> ";
            d_.error("RECURSIVE_COMPONENT", kDocument, "", "Recursive composition: " + cycle + id);
            return;
        }
        if (!done_.insert(id).second) return;
        path_.push_back(id);
        std::vector<std::string> refs;
        each_node(*doc.document.root, [&](const Node& n) {
            if (n.instance && std::ranges::find(refs, n.instance->component) == refs.end()) refs.push_back(n.instance->component);
        });
        for (const std::string& ref : refs) if (const Archive* child = lookup_(ref)) walk(*child);
        path_.pop_back();
    }

private:
    const std::function<const Archive*(const std::string&)>& lookup_;
    Findings& d_;
    std::vector<std::string> path_;
    Names done_;
};

}  // namespace

void validate(const Archive& a, Findings& findings) { Validator(a, findings).run(); }

void check_features(const std::vector<std::string>& features, Findings& d) {
    for (const std::string& f : features) {
        if (!is_supported_feature(f)) d.error("UNSUPPORTED_REQUIRED_FEATURE", kManifest, "/requires", "Required feature '" + f + "' is not supported by this reader (schema " + Version().text() + ")");
    }
}

void check_component_cycles(const Archive& root, const std::function<const Archive*(const std::string&)>& lookup, Findings& d) { CycleWalk(lookup, d).walk(root); }

}  // namespace mason::ui::author
