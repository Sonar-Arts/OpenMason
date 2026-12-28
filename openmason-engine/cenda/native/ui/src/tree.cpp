// Elements, and building them from definitions: components, parameters, overrides, slots, sheets.
#include "fields.hpp"
#include "instance.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace mason::ui {

namespace {

constexpr auto kError = Diagnostic::Severity::kError;
constexpr auto kWarning = Diagnostic::Severity::kWarning;
const Value kNull;

const Value* find(const ValueMap& m, std::string_view key) {
    const auto it = m.find(key);
    return it == m.end() ? nullptr : &it->second;
}

// "prop:text" -> {"prop", "text"}
std::pair<std::string_view, std::string_view> split_target(std::string_view target) {
    const std::size_t colon = target.find(':');
    if (colon == std::string_view::npos) return {{}, target};
    return {target.substr(0, colon), target.substr(colon + 1)};
}

}  // namespace

// --- Widgets --------------------------------------------------------------------------------------------

std::string Widget::problem(const std::string& name, const Value& value) const {
    const WidgetProperty& p = properties.at(name);
    if (!accepts(p.type, value)) return name + " expects " + std::string(word(p.type)) + ", got " + std::string(value.type_name());
    const std::string* s = value.string();
    if (p.keywords.empty() || s == nullptr || std::ranges::binary_search(p.keywords, *s)) return {};
    std::string words;
    for (const std::string& k : p.keywords) words += (words.empty() ? "" : ", ") + k;
    return name + " expects one of [" + words + "]";
}

WidgetTable WidgetTable::read(const Value& value) {
    WidgetTable out;
    const Value* widgets = value.field("widgets");
    if (const Array* list = widgets == nullptr ? nullptr : widgets->array()) {
        for (const Value& w : *list) {
            Widget d;
            d.type = text(w, "type");
            const Value* version = w.field("version");
            if (version != nullptr && version->number() != nullptr) d.version = static_cast<int>(*version->number());
            const Value *children = w.field("acceptsChildren"), *measured = w.field("measured"), *properties = w.field("properties");
            d.accepts_children = children != nullptr && children->is_true();
            d.measured = measured != nullptr && measured->is_true();
            if (const Value* role = w.field("role"); role != nullptr && role->string() != nullptr) d.role = *role->string();
            if (const Array* props = properties == nullptr ? nullptr : properties->array()) {
                for (const Value& p : *props) {
                    const Value *def = p.field("default"), *words = p.field("keywords");
                    WidgetProperty property{from_word<ValueType>(text(p, "type")).value_or(ValueType::kString), def == nullptr ? Value() : *def, {}};
                    if (const Array* k = words == nullptr ? nullptr : words->array()) for (const Value& word : *k) property.keywords.push_back(*word.string());
                    std::ranges::sort(property.keywords);
                    d.properties.insert_or_assign(text(p, "name"), std::move(property));
                }
            }
            out.widgets.insert_or_assign(d.type, d);
        }
    }
    const Value* aliases = value.field("aliases");
    if (const Object* o = aliases == nullptr ? nullptr : aliases->object()) {
        for (const Field& f : *o) if (f.second.string() != nullptr) out.aliases[f.first] = *f.second.string();
    }
    return out;
}

const Widget* WidgetTable::find(std::string_view type) const {
    auto it = widgets.find(type);
    if (it == widgets.end()) {
        const auto alias = aliases.find(type);
        if (alias != aliases.end()) it = widgets.find(alias->second);
    }
    return it == widgets.end() ? nullptr : &it->second;
}

// --- Elements -------------------------------------------------------------------------------------------------

Element::Element(Instance& instance, std::string element_key, std::shared_ptr<const Node> definition, const Widget& descriptor)
    : owner(instance), key(std::move(element_key)), node(std::move(definition)), widget(descriptor),
      base_classes_(node->classes.begin(), node->classes.end()) {
    type = node->type.find(':') == std::string::npos ? std::string_view(node->type) : std::string_view();
    name = node->name;
    visual.scrolls = visual.clips = scroll_widget();  // scripts may scroll before the first style resolve
    refresh_classes(false);
}

Element::~Element() {
    for (const ElementPtr& c : children) c->parent = nullptr;  // a script may still hold a child
}

const Value& Element::prop_below(std::string_view prop_name, std::size_t layers) const {
    while (layers-- > 0) if (const Value* v = mason::ui::find(props_[layers], prop_name)) return *v;
    const auto p = widget.properties.find(prop_name);
    return p == widget.properties.end() ? kNull : p->second.default_value;
}

std::string_view Element::text(std::string_view prop_name) const {
    const std::string* s = prop(prop_name).string();
    return s == nullptr ? std::string_view() : std::string_view(*s);
}

const Value* Element::layer_prop(Layer l, std::string_view n) const { return mason::ui::find(props_[static_cast<std::size_t>(l)], n); }
const Value* Element::layer_style(Layer l, std::string_view n) const {
    return mason::ui::find(l == Layer::kAuthored ? node->style : styles_[static_cast<std::size_t>(l)], n);
}

namespace {

// Sets or (null) clears `name`; true when that changed something.
bool assign(ValueMap& m, const std::string& name, const Value* value) {
    const auto it = m.find(name);
    if (value == nullptr) {
        if (it == m.end()) return false;
        m.erase(it);
        return true;
    }
    if (it != m.end() && it->second == *value) return false;
    m.insert_or_assign(name, *value);
    return true;
}

}  // namespace

void Element::set_prop(Layer l, const std::string& n, const Value* value) {
    if (assign(props_[static_cast<std::size_t>(l)], n, value)) prop_changed(n);
}

void Element::set_style(Layer l, const std::string& n, const Value* value) {
    if (!assign(styles_[static_cast<std::size_t>(l)], n, value)) return;
    if (l == Layer::kAnimation) overlay_dirty_ = owner.styles_dirty_ = true;  // no cascade: only what lies on top changed
    else owner.restyle(*this);
}

void Element::set_class(Layer l, const std::string& n, std::optional<bool> on) {
    auto& layer = l == Layer::kBinding ? binding_classes_ : local_classes_;
    if (on) layer.insert_or_assign(n, *on);
    else layer.erase(n);
    refresh_classes(true);
}

void Element::prop_changed(std::string_view prop_name) {
    if (prop_name == "focusScope") owner.focus_scopes_dirty_ = true;
    if (widget.measured) measure_dirty_ = true;
    owner.repaint(bounds);
}

void Element::refresh_classes(bool notify) {
    std::set<std::string, std::less<>> next = base_classes_;
    for (const auto* layer : {&binding_classes_, &local_classes_}) {
        for (const auto& [c, on] : *layer) {
            if (on) next.insert(c);
            else next.erase(c);
        }
    }
    next.insert(host_classes.begin(), host_classes.end());
    std::vector<std::string> before = std::exchange(classes, {next.begin(), next.end()});
    if (!notify || before == classes) return;
    std::vector<std::string> changed;
    std::ranges::set_symmetric_difference(before, classes, std::back_inserter(changed));
    SelectorUse::Reach reach = SelectorUse::Reach::kNone;
    for (const std::string& c : changed) reach = std::max(reach, owner.selector_use().of_class(c));
    owner.invalidate(*this, reach);
}

std::optional<BindingMode> Element::binding_mode(std::string_view target) const {
    const auto it = std::ranges::find(node->bindings, target, &Binding::target);
    return it == node->bindings.end() ? std::nullopt : std::optional(it->mode);
}

bool Element::refused(const std::string& target) {
    const auto mode = binding_mode(target);
    if (mode != BindingMode::kToTarget && mode != BindingMode::kOnce) return false;
    owner.report({kWarning, "BOUND_PROPERTY_WRITE", key, target + " is owned by a binding; local write ignored"});
    return true;
}

void Element::written(const std::string& target, const Value& value) {
    const auto mode = binding_mode(target);
    if (owner.hooks.bound_write && (mode == BindingMode::kTwoWay || mode == BindingMode::kToSource)) owner.hooks.bound_write(*this, target, value);
}

bool Element::write_prop(const std::string& n, const Value& value) {
    const bool known = widget.properties.contains(n);
    const std::string problem = known ? widget.problem(n, value) : node->type + " has no property " + n;
    if (!problem.empty()) {
        owner.report({kError, known ? "PROPERTY_TYPE" : "UNKNOWN_PROPERTY", key, problem});
        return false;
    }
    if (refused("prop:" + n)) return false;
    if (assign(props_[static_cast<std::size_t>(Layer::kLocal)], n, &value)) {
        prop_changed(n);
        written("prop:" + n, value);
    }
    return true;
}

bool Element::write_style(const std::string& n, const Value& value) {
    if (refused("style:" + n)) return false;
    if (assign(styles_[static_cast<std::size_t>(Layer::kLocal)], n, &value)) {
        owner.restyle(*this);
        written("style:" + n, value);
    }
    return true;
}

bool Element::write_class(const std::string& n, bool on) {
    if (refused("class:" + n)) return false;
    const auto it = local_classes_.find(n);
    const bool changed = it == local_classes_.end() || it->second != on;
    set_class(Layer::kLocal, n, on);
    if (changed) written("class:" + n, on);
    return true;
}

std::optional<bool> Element::local_class(std::string_view n) const {
    const auto it = local_classes_.find(n);
    return it == local_classes_.end() ? std::nullopt : std::optional(it->second);
}

std::vector<std::string> Element::local_targets() const {
    std::vector<std::string> out;
    const auto local = static_cast<std::size_t>(Layer::kLocal);
    for (const auto& [n, v] : props_[local]) out.push_back("prop:" + n);
    for (const auto& [n, v] : styles_[local]) out.push_back("style:" + n);
    for (const auto& [n, on] : local_classes_) out.push_back("class:" + n);
    return out;
}

void Element::set_state(const std::string& state, bool on) {
    if (state == "disabled") return set_enabled(!on);
    if (on && !owner.known_state(state)) {
        owner.report({kWarning, "UNKNOWN_STATE", key, ":" + state + " is neither built in nor declared by any style sheet of this document"});
    }
    if (on ? states.insert(state).second : states.erase(state) > 0) owner.invalidate(*this, owner.selector_use().of_state(state));
}

void Element::set_enabled(bool on) {
    if (enabled == on) return;
    enabled = on;
    owner.invalidate(*this, owner.selector_use().of_state("disabled"));
}

bool Element::collapsed() const {
    for (const Element* e = this; e != nullptr; e = e->parent_element()) if (e->visual.collapsed) return true;
    return false;
}

void Element::show(ComputedStyle style) {
    computed = std::move(style);
    // A scroll widget scrolls unless its author asked for overflow: visible.
    const std::string_view overflow = computed.keyword("overflow", {});
    const bool scrolls = scroll_widget() ? overflow != "visible" : overflow == "scroll";
    const Value* layer = computed.get("-sb-layer");
    const double* n = layer == nullptr ? nullptr : layer->number();
    visual = {computed.length("translate-x"), computed.length("translate-y"), static_cast<float>(computed.number("scale", 1)),
        static_cast<float>(computed.number("rotate", 0)), n == nullptr ? std::nullopt : std::optional(static_cast<int>(std::floor(*n + 0.5))),
        computed.collapsed(), computed.hidden(), computed.is("-sb-anchor", "pointer"), scrolls, scrolls || overflow == "hidden"};
}

bool Element::can_scroll_x() const { return is("ListView") ? false : is("ScrollView") ? flag("horizontal") : true; }
bool Element::can_scroll_y() const {
    const bool* vertical = is("ScrollView") ? prop("vertical").boolean() : nullptr;
    return vertical == nullptr || *vertical;
}

void Element::scroll_to(float x, float y) {
    if (!scroll_container()) return;
    const float nx = can_scroll_x() ? std::clamp(x, 0.0f, max_scroll_x) : 0.0f;
    const float ny = can_scroll_y() ? std::clamp(y, 0.0f, max_scroll_y) : 0.0f;
    if (nx == scroll_x && ny == scroll_y) return;
    scroll_x = nx;
    scroll_y = ny;
    owner.visual_dirty_ = true;
    owner.repaint(rect);
    if (owner.hooks.scrolled) owner.hooks.scrolled(*this);
}

void Element::scroll_into_view() {
    for (Element* s = parent_element(); s != nullptr; s = s->parent_element()) {
        if (!s->scroll_container()) continue;
        const auto delta = [](float from, float to, float view_from, float view_to) {
            return from < view_from ? from - view_from : to > view_to ? std::min(to - view_to, from - view_from) : 0.0f;
        };
        s->scroll_to(s->scroll_x + delta(rect.x, rect.right(), s->rect.x, s->rect.right()),
                     s->scroll_y + delta(rect.y, rect.bottom(), s->rect.y, s->rect.bottom()));
        owner.place();
        return;
    }
}

std::optional<Transform> Element::ancestor_transform() const {
    std::optional<Transform> out;
    for (const Element* p = parent_element(); p != nullptr; p = p->parent_element()) {
        if (p->transform) out = out ? p->transform->then(*out) : *p->transform;
    }
    return out;
}

void Element::adopt_state(const Element& old) {
    const auto local = static_cast<std::size_t>(Layer::kLocal), animation = static_cast<std::size_t>(Layer::kAnimation);
    for (const auto& [n, v] : old.props_[local]) if (widget.properties.contains(n) && !binding_mode("prop:" + n)) props_[local].insert_or_assign(n, v);
    for (const auto& [n, v] : old.props_[animation]) if (widget.properties.contains(n)) props_[animation].insert_or_assign(n, v);
    for (const auto& [n, v] : old.styles_[local]) if (!binding_mode("style:" + n)) styles_[local].insert_or_assign(n, v);
    styles_[animation] = old.styles_[animation];
    local_classes_ = old.local_classes_;
    refresh_classes(false);
    states = old.states;
    enabled = old.enabled;
    scroll_x = old.scroll_x;
    scroll_y = old.scroll_y;
}

// --- Building ----------------------------------------------------------------------------------------------------

// An override as written on one instance; reported once when no node ever took it.
struct AuthoredOverride {
    const Override* override;
    std::string instance_key;
    bool used = false;
};

// Overrides in force at some depth, their paths relative to it. The outermost author comes last and so wins.
using OverrideSet = std::vector<std::pair<std::string, std::shared_ptr<AuthoredOverride>>>;

// Where a node was authored: its key prefix, component nesting and static data.
struct BuildScope {
    std::string prefix = {};
    int depth = 0;
    std::string component_id = {};
    std::optional<Value> data = {};  // the component's parameters, narrowed by dataSource; none in a screen
    std::map<std::string, NodeList, std::less<>> slots = {};  // content for this component's slot hosts
    std::shared_ptr<const BuildScope> outer = {};
    OverrideSet outer_overrides = {};
};
using ScopePtr = std::shared_ptr<const BuildScope>;

class TreeBuilder {
public:
    explicit TreeBuilder(Instance& instance) : ui_(instance), report_([this](Diagnostic d) { ui_.report(std::move(d)); }) {}

    std::unordered_map<std::string, Element*> by_key;
    std::vector<SheetBinding> sheets;
    std::vector<AuthoringScope> scopes;
    int duplicates = 0;

    ElementPtr build(const std::shared_ptr<const Document>& document) {
        for (std::size_t i = 0; i < ui_.context_.theme.size(); i++) {
            const auto& t = ui_.context_.theme[i];
            sheets.push_back({compile("theme:" + t->id, t), kThemeRank, static_cast<int>(i), nullptr});
        }
        scopes.push_back({"", document});
        const auto top = std::make_shared<const BuildScope>();
        ElementPtr root = node(document->root, top, {}, {});
        attach_sheets(*document, 0, nullptr, {});
        report_unused();
        return root;
    }

    ElementPtr build_child(const Element& parent, const std::shared_ptr<const Node>& definition, const std::string& row_key) {
        ElementPtr e = node(definition, parent.scope_, {}, row_key);
        report_unused();
        return e;
    }

private:
    Instance& ui_;
    const Report report_;
    std::vector<std::shared_ptr<AuthoredOverride>> authored_;
    std::vector<std::string> component_stack_;
    std::map<std::string, std::shared_ptr<const CompiledSheet>> compiled_;

    void report(Diagnostic::Severity severity, const char* code, const std::string& element, std::string message) {
        ui_.report({severity, code, element, std::move(message)});
    }

    void report_unused() {
        for (const auto& a : authored_) {
            if (!a->used) report(kWarning, "OVERRIDE_TARGET_MISSING", a->instance_key, "override target '" + a->override->target + "' does not exist in the component's current revision");
        }
    }

    // The entries of `props` that fit the widget; the others are reported and dropped.
    ValueMap valid_props(const Widget& w, const ValueMap& props, const std::string& key) {
        ValueMap out;
        for (const auto& [n, v] : props) {
            if (!w.properties.contains(n)) report(kWarning, "UNKNOWN_PROPERTY", key, w.type + " has no property " + n);
            else if (std::string p = w.problem(n, v); !p.empty()) report(kError, "PROPERTY_TYPE", key, std::move(p));
            else out.emplace(n, v);
        }
        return out;
    }

    ElementPtr node(const std::shared_ptr<const Node>& def, const ScopePtr& scope, const OverrideSet& overrides, const std::string& row_key) {
        const std::string key = row_key.empty() ? scope->prefix + def->id : row_key;
        const Widget* w = ui_.context_.widgets.find(def->type);
        std::string problem;
        if (w == nullptr) problem = "no widget registered for type " + def->type;
        else if (def->type_version > w->version) problem = def->type + " v" + std::to_string(def->type_version) + " is newer than this runtime (v" + std::to_string(w->version) + ")";
        Widget placeholder;
        if (!problem.empty()) {
            // Unknown or too new: a plain container, so that the screen still lays out.
            report(kError, w == nullptr ? "UNKNOWN_WIDGET" : "UNSUPPORTED_WIDGET_VERSION", key, std::move(problem));
            placeholder.type = def->type;
            placeholder.accepts_children = true;
            w = &placeholder;
        } else if (!w->accepts_children && !def->children.empty()) {
            report(kError, "CHILDREN_NOT_ALLOWED", key, def->type + " cannot have children; " + std::to_string(def->children.size()) + " ignored");
        }
        auto e = std::make_shared<Element>(ui_, key, def, *w);
        if (w != &placeholder) e->props_[0] = valid_props(*w, def->props, key);
        e->component_depth = scope->depth;
        e->component_id = scope->component_id;
        if (!by_key.emplace(key, e.get()).second || ui_.by_key_.contains(key)) {
            duplicates++;
            report(kError, "DUPLICATE_ELEMENT_KEY", key, "element key is not unique");
        }
        for (const auto& [path, authored] : overrides) {
            if (path != def->id) continue;
            authored->used = true;
            const Override& o = *authored->override;
            const auto layer = static_cast<std::size_t>(Layer::kOverride);
            for (auto& [n, v] : valid_props(*w, o.props, key)) e->props_[layer].insert_or_assign(n, v);
            for (const auto& [n, v] : o.style) e->styles_[layer].insert_or_assign(n, v);
            for (const std::string& c : o.remove_classes) e->base_classes_.erase(c);
            e->base_classes_.insert(o.add_classes.begin(), o.add_classes.end());
            e->refresh_classes(false);
        }

        std::optional<Value> data = scope->data;
        if (!def->data_source.empty()) {  // absolute sources are live host data: the binder's
            const Value* narrowed = eval_path(data ? &*data : nullptr, def->data_source);
            data = narrowed == nullptr ? std::nullopt : std::optional(*narrowed);
        }
        static_bindings(*e, data);

        // Children live in this node's data; a row's children are keyed below the row.
        ScopePtr own = scope;
        if (!row_key.empty() || !def->data_source.empty()) {
            auto narrowed = std::make_shared<BuildScope>(*scope);
            narrowed->data = data;
            if (!row_key.empty()) {
                narrowed->prefix = row_key + "/";
                narrowed->slots.clear();
            }
            own = std::move(narrowed);
        }
        if (own->slots.empty()) {
            e->scope_ = own;
        } else {
            auto later = std::make_shared<BuildScope>(*own);
            later->slots.clear();  // slot content is placed once, by the build
            e->scope_ = std::move(later);
        }

        const auto adopt = [&](ElementPtr child) {
            child->parent = e.get();
            e->children.push_back(std::move(child));
        };
        if (w->accepts_children && def->type != "ListView") {  // a ListView's child is its row template
            for (const auto& child : def->children) adopt(node(child, own, overrides, {}));
        }
        if (const auto slotted = scope->slots.find(def->id); slotted != scope->slots.end()) {
            if (!w->accepts_children) report(kError, "CHILDREN_NOT_ALLOWED", key, "slot host " + def->type + " cannot hold slot content");
            else for (const auto& child : slotted->second) adopt(node(child, scope->outer, scope->outer_overrides, {}));
        }
        if (def->instance) {
            if (ElementPtr component = instance(*e, own, overrides)) adopt(std::move(component));
        }
        return e;
    }

    // The component of an Instance element, or null (reported) when it cannot be built.
    ElementPtr instance(Element& e, const ScopePtr& scope, const OverrideSet& overrides) {
        const ComponentUse& inst = *e.node->instance;
        OverrideSet inner_overrides;
        const std::size_t first = authored_.size();
        for (const Override& o : inst.overrides) {
            authored_.push_back(std::make_shared<AuthoredOverride>(AuthoredOverride{&o, e.key}));
            inner_overrides.emplace_back(o.target, authored_.back());
        }
        const std::shared_ptr<const Document> document = ui_.context_.component ? ui_.context_.component(inst.component) : nullptr;
        const char* code = nullptr;
        std::string problem;
        if (std::ranges::find(component_stack_, inst.component) != component_stack_.end()) {
            code = "RECURSIVE_COMPONENT";
            for (const std::string& c : component_stack_) problem += (problem.empty() ? "" : " > ") + c;
            problem = "component " + inst.component + " contains itself through " + problem;
        } else if (document == nullptr) {
            code = "MISSING_COMPONENT";
            problem = "component " + inst.component + " not found";
        } else if (!document->is_component || !document->component) {
            code = "NOT_A_COMPONENT";
            problem = inst.component + " is not a component document";
        }
        if (code != nullptr) {
            report(kError, code, e.key, std::move(problem));
            for (std::size_t i = first; i < authored_.size(); i++) authored_[i]->used = true;  // one finding is enough
            return nullptr;
        }
        const Component& def = *document->component;
        std::map<std::string, NodeList, std::less<>> slots;
        for (const auto& [slot_name, nodes] : inst.slots) {
            const auto slot = std::ranges::find(def.slots, slot_name, &Slot::name);
            if (slot == def.slots.end()) {
                report(kError, "UNKNOWN_SLOT", e.key, inst.component + " has no slot '" + slot_name + "'; " + std::to_string(nodes.size()) + " node(s) dropped");
            } else {
                NodeList& content = slots[slot->host];
                content.insert(content.end(), nodes.begin(), nodes.end());
            }
        }
        e.component_params = parameters(e, def, scope->data);
        const std::string prefix = e.node->id + "/";
        for (const auto& [path, authored] : overrides) {
            if (path.starts_with(prefix)) inner_overrides.emplace_back(path.substr(prefix.size()), authored);
        }
        const auto inner = std::make_shared<const BuildScope>(BuildScope{e.key + "/", scope->depth + 1, inst.component,
                                                                         e.component_params, slots, scope, overrides});
        component_stack_.push_back(inst.component);
        scopes.push_back({e.key, document});
        ElementPtr root = node(document->root, inner, inner_overrides, {});
        for (const auto& [host, content] : slots) {
            if (!by_key.contains(e.key + "/" + host)) report(kError, "UNKNOWN_SLOT", e.key, inst.component + " declares slot host '" + host + "' but has no such node");
        }
        attach_sheets(*document, scope->depth + 1, root.get(), inst.component);
        component_stack_.pop_back();
        return root;
    }

    // Declared defaults, then the instance's values, then parameters bound to static data.
    Value parameters(const Element& e, const Component& def, const std::optional<Value>& data) {
        const ComponentUse& inst = *e.node->instance;
        Object values;
        for (const Param& p : def.params) values.emplace_back(p.name, p.default_value.value_or(Value()));
        const auto slot_of = [&](const std::string& n) { return std::ranges::find(values, n, &Field::first); };
        const auto type_of = [&](const std::string& n) { return std::ranges::find(def.params, n, &Param::name)->type; };
        std::vector<std::pair<std::string, const Value*>> bound;
        for (const Binding& b : e.node->bindings) {
            const auto [kind, n] = split_target(b.target);
            if (kind != "prop") continue;
            const std::string param(n);
            if (slot_of(param) == values.end()) {
                report(kError, "UNKNOWN_PARAM", e.key, "binding " + b.target + ": " + inst.component + " has no parameter '" + param + "'");
                continue;
            }
            const Value* v = b.converter.empty() ? eval_path(data ? &*data : nullptr, b.path) : nullptr;
            if (v != nullptr && accepts(type_of(param), *v)) bound.emplace_back(param, v);
        }
        for (const auto& [n, v] : inst.params) {
            const auto slot = slot_of(n);
            if (slot == values.end()) report(kError, "UNKNOWN_PARAM", e.key, inst.component + " has no parameter '" + n + "'");
            else if (!accepts(type_of(n), v)) report(kError, "PARAM_TYPE", e.key, "parameter " + n + " expects " + std::string(word(type_of(n))) + ", got " + std::string(v.type_name()));
            else slot->second = v;
        }
        for (const auto& [n, v] : bound) slot_of(n)->second = *v;
        return values;
    }

    // Bindings a component's own parameters answer. Converters and host data are the binder's.
    void static_bindings(Element& e, const std::optional<Value>& data) {
        for (const Binding& b : e.node->bindings) {
            const Value* v = b.converter.empty() ? eval_path(data ? &*data : nullptr, b.path) : nullptr;
            if (v == nullptr) continue;
            const auto [kind, target] = split_target(b.target);
            const std::string n(target);
            if (kind == "style") {
                e.styles_[static_cast<std::size_t>(Layer::kBinding)].insert_or_assign(n, *v);
            } else if (kind == "class") {
                e.binding_classes_.insert_or_assign(n, v->is_true());
                e.refresh_classes(false);
            } else if (kind == "prop" && !e.node->instance) {
                const bool known = e.widget.properties.contains(n);
                const std::string problem = known ? e.widget.problem(n, *v) : "no such property";
                if (!problem.empty()) report(kError, known ? "PROPERTY_TYPE" : "UNKNOWN_PROPERTY", e.key, "binding " + b.target + ": " + problem);
                else e.props_[static_cast<std::size_t>(Layer::kBinding)].insert_or_assign(n, *v);
            }
        }
    }

    void attach_sheets(const Document& d, int depth, const Element* scope, const std::string& component) {
        for (std::size_t i = 0; i < d.style_sheets.size(); i++) {
            const std::string& ref = d.style_sheets[i];
            const bool shared = ref.find(':') != std::string::npos;
            std::shared_ptr<const Sheet> sheet;
            if (shared) sheet = ui_.context_.sheet ? ui_.context_.sheet(ref) : nullptr;
            else if (const auto it = d.styles.find(ref); it != d.styles.end()) sheet = it->second;
            if (sheet == nullptr) {
                report(kWarning, "MISSING_STYLESHEET", scope == nullptr ? "" : scope->key, "style sheet " + ref + " not found" + (component.empty() ? "" : " (component " + component + ")"));
                continue;
            }
            sheets.push_back({compile(shared ? ref : d.id + "#" + ref, sheet), kDocumentRank - depth, static_cast<int>(i), scope});
        }
    }

    std::shared_ptr<const CompiledSheet> compile(const std::string& id, const std::shared_ptr<const Sheet>& sheet) {
        auto& cached = compiled_[id];
        if (cached == nullptr) cached = std::make_shared<const CompiledSheet>(id, sheet, report_);
        return cached;
    }
};

// --- The tree of an instance ----------------------------------------------------------------------------------------

Instance::Instance(std::shared_ptr<const Document> document, Context context) : context_(std::move(context)) { install(std::move(document)); }

void Instance::install(std::shared_ptr<const Document> document) {
    by_key_.clear();
    TreeBuilder builder(*this);
    ElementPtr root = builder.build(document);
    document_ = std::move(document);
    root_ = std::move(root);
    by_key_ = std::move(builder.by_key);
    sheets_ = std::move(builder.sheets);
    scopes_ = std::move(builder.scopes);
    selector_use_.reset();
    layout_findings_.clear();
    custom_states_.clear();
    for (const SheetBinding& b : sheets_) custom_states_.insert(b.sheet->source->custom_states.begin(), b.sheet->source->custom_states.end());
    if (reduced_motion_) root_->host_classes.insert("sb-reduced-motion");
    root_->refresh_classes(false);
    order_dirty_ = styles_dirty_ = visual_dirty_ = layout_forced_ = paint_order_dirty_ = true;
}

const std::vector<Element*>& Instance::elements() {
    if (order_dirty_) {
        order_dirty_ = false;
        focus_scopes_dirty_ = true;
        order_.clear();
        const auto walk = [this](auto&& self, Element& e) -> void {
            order_.push_back(&e);
            for (const ElementPtr& c : e.children) self(self, *c);
        };
        walk(walk, *root_);
    }
    return order_;
}

const std::vector<Element*>& Instance::focus_scopes() {
    const std::vector<Element*>& all = elements();
    if (std::exchange(focus_scopes_dirty_, false)) {
        focus_scopes_.clear();
        std::ranges::copy_if(all, std::back_inserter(focus_scopes_), [](const Element* e) { return !e->text("focusScope").empty(); });
    }
    return focus_scopes_;
}

Element* Instance::find(std::string_view key) const {
    const auto it = by_key_.find(std::string(key));
    return it == by_key_.end() ? nullptr : it->second;
}

std::vector<Element*> Instance::select(std::string_view selector) {
    const std::vector<Selector> any_of = parse_selectors(selector, custom_states_);
    std::vector<Element*> out;
    for (Element* e : elements()) if (std::ranges::any_of(any_of, [&](const Selector& s) { return s.matches(*e); })) out.push_back(e);
    return out;
}

void Instance::report(Diagnostic d) {
    if (std::ranges::find(diagnostics_, d) == diagnostics_.end()) diagnostics_.push_back(std::move(d));
}

Element& Instance::insert(Element& parent, int index, const std::shared_ptr<const Node>& definition, const std::string& row_key) {
    if (parent.removed) throw std::invalid_argument(parent.node->type + "[" + parent.key + "] was removed");
    if (!parent.widget.accepts_children) throw std::invalid_argument(parent.node->type + " [" + parent.key + "] cannot have children");
    TreeBuilder builder(*this);
    ElementPtr child = builder.build_child(parent, definition, row_key);
    if (builder.duplicates > 0) throw std::invalid_argument("element key " + child->key + " is already in use");
    const std::size_t count = parent.children.size();
    const std::size_t at = index < 0 || static_cast<std::size_t>(index) > count ? count : static_cast<std::size_t>(index);
    child->parent = &parent;
    Element& e = *child;
    parent.children.insert(parent.children.begin() + static_cast<std::ptrdiff_t>(at), std::move(child));
    by_key_.merge(builder.by_key);
    if (!builder.sheets.empty()) selector_use_.reset();
    for (SheetBinding& b : builder.sheets) {
        custom_states_.insert(b.sheet->source->custom_states.begin(), b.sheet->source->custom_states.end());
        sheets_.push_back(std::move(b));
    }
    for (AuthoringScope& s : builder.scopes) {
        scopes_.push_back(s);
        if (hooks.scope_added) hooks.scope_added(s.key, s.document);
    }
    if (yoga_ != nullptr) create_yoga(e);
    order_dirty_ = styles_dirty_ = visual_dirty_ = structure_changed_ = paint_order_dirty_ = true;
    if (row_key.empty() && hooks.inserted) hooks.inserted(e);
    return e;
}

void Instance::remove(Element& e) {
    if (e.removed) throw std::invalid_argument(e.node->type + "[" + e.key + "] was removed");
    Element* parent = e.parent_element();
    if (parent == nullptr) throw std::invalid_argument("the root element cannot be removed");
    if (hooks.removing) hooks.removing(e);
    const ElementPtr keep = e.shared_from_this();
    forget(e);
    std::erase(parent->children, keep);
    e.parent = nullptr;
    order_dirty_ = visual_dirty_ = layout_forced_ = structure_changed_ = paint_order_dirty_ = true;
}

void Instance::forget(Element& e) {
    for (const ElementPtr& c : e.children) forget(*c);
    repaint(e.bounds);
    if (const auto it = by_key_.find(e.key); it != by_key_.end() && it->second == &e) {
        by_key_.erase(it);
        if (hooks.forgotten) hooks.forgotten(e.key);  // a reused key starts clean
    }
    drop_findings(e.key);
    if (std::erase_if(sheets_, [&](const SheetBinding& b) { return b.scope == &e; }) > 0) selector_use_.reset();
    if (std::erase_if(scopes_, [&](const AuthoringScope& s) { return s.key == e.key; }) > 0 && hooks.scope_removed) hooks.scope_removed(e.key);
    free_yoga(e);
    e.removed = true;
}

ReloadReport Instance::reload(std::shared_ptr<const Document> document) {
    const ElementPtr old_root = root_;
    const auto old = by_key_;
    free_yoga_tree();
    diagnostics_.clear();
    install(std::move(document));
    ReloadReport out;
    for (Element* e : elements()) {
        const auto before = old.find(e->key);
        if (before == old.end()) {
            out.added.push_back(e->key);
        } else {
            e->adopt_state(*before->second);
            out.kept.push_back(e->key);
        }
    }
    for (const auto& [key, e] : old) {
        e->removed = true;
        if (by_key_.contains(key)) continue;
        out.dropped.push_back(key);
        if (hooks.forgotten) hooks.forgotten(key);
    }
    dirty_ = {0, 0, metrics_.width, metrics_.height};
    return out;
}

void Instance::set_reduced_motion(bool on) {
    reduced_motion_ = on;
    if (on ? root_->host_classes.insert("sb-reduced-motion").second : root_->host_classes.erase("sb-reduced-motion") > 0) root_->refresh_classes(true);
}

const SelectorUse& Instance::selector_use() {
    if (!selector_use_) selector_use_.emplace(sheets_);
    return *selector_use_;
}

void Instance::invalidate(Element& e, SelectorUse::Reach reach) {
    if (reach == SelectorUse::Reach::kNone) return;
    restyle(e);
    if (reach == SelectorUse::Reach::kSubtree) for (const ElementPtr& c : e.children) invalidate(*c, reach);
}

int Instance::resolve_styles() {
    if (!styles_dirty_) return 0;
    styles_dirty_ = false;
    const Report to_diagnostics = [this](Diagnostic d) { report(std::move(d)); };
    static const ComputedStyle kInitial;
    int resolved = 0;
    for (Element* e : elements()) {  // parents first
        if (!e->style_dirty_ && !e->overlay_dirty_ && !e->inherit_dirty_) continue;
        resolved++;
        if (e->style_dirty_ || e->inherit_dirty_) {
            const Element* p = e->parent_element();
            const ComputedStyle& parent = p == nullptr ? kInitial : p->computed;
            if (e->style_dirty_) {
                e->own_ = cascade(*e, sheets_, {&e->node->style, &e->styles_[1], &e->styles_[2], &e->styles_[3]}, parent, e->key, to_diagnostics);
            }
            e->style_dirty_ = e->inherit_dirty_ = false;
            const ComputedStyle before = std::exchange(e->base, e->own_.inheriting(parent));
            if (e->base_resolved_ && hooks.base_changed && !(e->base == before)) hooks.base_changed(*e, before, e->base);
            e->base_resolved_ = true;
        }
        e->overlay_dirty_ = false;
        const ValueMap& animated = e->styles_[static_cast<std::size_t>(Layer::kAnimation)];
        ComputedStyle next = animated.empty() ? e->base : e->base.overlaid(animated, e->key, to_diagnostics);
        if (next == e->computed) continue;
        const uint32_t effects = next.changes(e->computed);
        const bool customs_changed = !(next.customs == e->computed.customs);
        e->show(std::move(next));
        if ((effects & kLayout) != 0) e->record_dirty_ = true;
        if ((effects & kMeasure) != 0 && e->widget.measured) e->measure_dirty_ = true;
        if ((effects & kVisual) != 0) visual_dirty_ = true;
        if ((effects & kPaintOrder) != 0) paint_order_dirty_ = true;
        // Children resolve var() against these customs: they need the full cascade, not just re-inheriting.
        for (const ElementPtr& c : e->children) {
            if (customs_changed) c->style_dirty_ = true;
            else if ((effects & kInherited) != 0) c->inherit_dirty_ = true;
        }
        const auto repaint_subtree = [this](auto&& self, const Element& x) -> void {
            repaint(x.bounds);
            for (const ElementPtr& c : x.children) self(self, *c);
        };
        if ((effects & kSubtreePaint) != 0) repaint_subtree(repaint_subtree, *e);
        else repaint(e->bounds);
    }
    return resolved;
}

}  // namespace mason::ui
