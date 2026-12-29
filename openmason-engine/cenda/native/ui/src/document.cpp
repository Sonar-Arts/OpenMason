#include "document.hpp"

#include "animation_model.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

namespace mason::ui {

namespace {

// Sorted by what `key` gives, equal ones as they were.
template <typename T, typename Key>
std::vector<T> sorted(std::vector<T> items, Key key) {
    std::ranges::stable_sort(items, {}, key);
    return items;
}

class TreeReader {
public:
    explicit TreeReader(const TreeLimits& limits) : limits_(limits) {}

    std::shared_ptr<const Node> node(RecordReader& r, int depth) {
        auto n = std::make_shared<Node>();
        if (r.reports() && (++count_ > limits_.nodes || depth > limits_.depth)) {
            if (!std::exchange(reported_, true)) {
                r.error("LIMIT_EXCEEDED", {}, count_ > limits_.nodes ? "More than " + std::to_string(limits_.nodes) + " nodes"
                                                                     : "Tree deeper than " + std::to_string(limits_.depth));
            }
            n->id = "_";
            n->type = "Box";
            return n;
        }
        n->id = r.required_text("id");
        n->name = r.text("name");
        n->type = r.required_text("type");
        n->type_version = r.optional_int("typeVersion", 1, 1, kMaxVersion);
        n->classes = sorted_unique(r.texts("classes"));
        n->props = r.free_map("props");
        n->style = r.free_map("style");
        n->data_source = r.text("dataSource");
        n->bindings = sorted(r.list("bindings", [](RecordReader& b) {
            return Binding{b.required_text("target"), b.required_text("path"), b.optional_enum("mode", BindingMode::kToTarget), b.text("converter"), b.unknown()};
        }), &Binding::target);
        if (auto use = r.record("instance")) n->instance = instance(*use, depth);
        n->children = children(r, "children", depth);
        n->unknown = r.unknown();
        return n;
    }

private:
    NodeList children(RecordReader& r, std::string_view key, int depth) {
        return r.list(key, [&](RecordReader& c) { return node(c, depth + 1); });
    }

    ComponentUse instance(RecordReader& r, int depth) {
        ComponentUse out{r.required_text("component"), r.free_map("params"), sorted(r.list("overrides", [](RecordReader& o) {
            return Override{o.required_text("target"), o.free_map("props"), o.free_map("style"), sorted_unique(o.texts("addClasses")),
                            sorted_unique(o.texts("removeClasses")), o.unknown()};
        }), &Override::target), {}, {}};
        if (auto slots = r.record("slots")) {
            for (const auto& [name, content] : r.free_map("slots")) out.slots[name] = children(*slots, name, depth);
        }
        out.unknown = r.unknown();
        return out;
    }

    TreeLimits limits_;
    int count_ = 0;
    bool reported_ = false;
};

Component read_component(RecordReader& r) {
    return {r.list("params", read_param), r.list("events", [](RecordReader& e) {
        std::vector<Param> args = e.list("args", read_param);
        return SignalDef{e.required_text("name"), std::move(args), e.unknown()};
    }), r.list("slots", [](RecordReader& s) { return Slot{s.required_text("name"), s.required_text("host"), s.unknown()}; }), r.unknown()};
}

Value write_component(const Component& c, Form form) {
    const auto param = [form](const Param& p) { return write_param(p, form); };
    return RecordWriter(form).list("params", c.params, param)
        .list("events", c.signals, [&](const SignalDef& e) { return RecordWriter(form).put("name", e.name).list("args", e.args, param).unknown(e.unknown).build(); })
        .list("slots", c.slots, [&](const Slot& s) { return RecordWriter(form).put("name", s.name).put("host", s.host).unknown(s.unknown).build(); })
        .unknown(c.unknown).build();
}

Value write_nodes(const NodeList& nodes, Form form) {
    Array out;
    out.reserve(nodes.size());
    for (const auto& n : nodes) out.push_back(write_node(*n, form));
    return out;
}

Value write_instance(const ComponentUse& i, Form form) {
    RecordWriter w(form);
    w.put("component", i.component).map("params", i.params).list("overrides", i.overrides, [form](const Override& o) {
        return RecordWriter(form).put("target", o.target).map("props", o.props).map("style", o.style).texts("addClasses", o.add_classes)
            .texts("removeClasses", o.remove_classes).unknown(o.unknown).build();
    });
    if (!i.slots.empty()) {
        Object slots;
        for (const auto& [name, nodes] : i.slots) slots.emplace_back(name, write_nodes(nodes, form));
        w.put("slots", std::move(slots));
    }
    return w.unknown(i.unknown).build();
}

}  // namespace

Easing read_easing(RecordReader& r) { return read_easing(r, r.optional_enum("easing", Easing::Curve::kLinear)); }

Easing read_easing(RecordReader& r, Easing::Curve curve) {
    Easing e{curve};
    const Value* b = r.raw("bezier");
    if (b == nullptr) return e;
    const Array* points = b->array();
    if (points != nullptr && points->size() == 4 && std::ranges::all_of(*points, [](const Value& p) { return p.number() != nullptr; })) {
        e.bezier = {*(*points)[0].number(), *(*points)[1].number(), *(*points)[2].number(), *(*points)[3].number()};
    } else {
        r.error("WRONG_TYPE", "bezier", "bezier must be four numbers [x1, y1, x2, y2]");
    }
    return e;
}

void write_bezier(RecordWriter& w, const Easing& e) {
    if (e.bezier) w.put("bezier", Array(e.bezier->begin(), e.bezier->end()));
}

Param read_param(RecordReader& r) {
    Param p{r.required_text("name"), r.required_enum("type", ValueType::kString)};
    if (const Value* v = r.raw("default")) p.default_value = canonical(*v);
    p.unknown = r.unknown();
    return p;
}

Value write_param(const Param& p, Form form) {
    RecordWriter w(form);
    w.put("name", p.name).put("type", word(p.type));
    if (p.default_value) w.put("default", *p.default_value);
    return w.unknown(p.unknown).build();
}

namespace {

double bezier(double p1, double p2, double t) {
    const double mt = 1 - t;
    return 3 * mt * mt * t * p1 + 3 * mt * t * t * p2 + t * t * t;
}

// CSS cubic-bezier: the curve's y where its x is u. Newton first, bisection where the slope is flat.
double apply_bezier(const std::array<double, 4>& c, double u) {
    if (u <= 0) return 0;
    if (u >= 1) return 1;
    const auto [x1, y1, x2, y2] = c;
    double t = u;
    for (int i = 0; i < 8; i++) {
        const double error = bezier(x1, x2, t) - u;
        if (std::abs(error) < 1e-9) return bezier(y1, y2, t);
        const double mt = 1 - t;
        const double slope = 3 * mt * mt * x1 + 6 * mt * t * (x2 - x1) + 3 * t * t * (1 - x2);
        if (std::abs(slope) < 1e-9) break;
        t -= error / slope;
        if (t < 0 || t > 1) break;
    }
    double lo = 0, hi = 1;
    t = u;
    for (int i = 0; i < 64; i++) {
        const double x = bezier(x1, x2, t);
        if (std::abs(x - u) < 1e-9) break;
        (x < u ? lo : hi) = t;
        t = (lo + hi) / 2;
    }
    return bezier(y1, y2, t);
}

}  // namespace

bool is_hex_color(std::string_view s) {
    return (s.size() == 7 || s.size() == 9) && s[0] == '#' && std::ranges::all_of(s.substr(1), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    });
}

bool accepts(ValueType type, const Value& v) {
    if (v.is_null()) return true;
    if (v.boolean() != nullptr) return type == ValueType::kBool;
    if (const double* n = v.number()) return type == ValueType::kNumber || (type == ValueType::kInt && is_integral(*n));
    if (const std::string* s = v.string()) {
        return type == ValueType::kString || type == ValueType::kAsset || (type == ValueType::kColor && is_hex_color(*s));
    }
    return type == (v.array() != nullptr ? ValueType::kList : ValueType::kObject);
}

std::string property_problem(const std::string& name, ValueType type, const std::vector<std::string>& keywords, const Value& value) {
    if (!accepts(type, value)) return name + " expects " + std::string(word(type)) + ", got " + std::string(value.type_name());
    const std::string* s = value.string();
    if (keywords.empty() || s == nullptr || std::ranges::binary_search(keywords, *s)) return {};
    return name + " expects one of " + bracketed(keywords);
}

std::string bezier_problem(const Easing& e) {
    if (!e.bezier) return {};
    const auto [x1, y1, x2, y2] = *e.bezier;
    if (!(x1 >= 0 && x1 <= 1 && x2 >= 0 && x2 <= 1)) return "bezier x values must lie in [0, 1]";
    if (!(y1 >= -10 && y1 <= 10 && y2 >= -10 && y2 <= 10)) return "bezier y values must lie in [-10, 10]";
    return {};
}

float Easing::apply(float u) const {
    if (bezier) return static_cast<float>(apply_bezier(*bezier, static_cast<double>(u)));
    const float x = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    const auto cube = [](float v) { return v * v * v; };
    switch (curve) {
        case Curve::kLinear: return x;
        case Curve::kIn: return cube(x);
        case Curve::kOut: return 1.0f - cube(1.0f - x);
        case Curve::kInOut: return x < 0.5f ? 4.0f * x * x * x : 1.0f - cube(-2.0f * x + 2.0f) / 2.0f;
        case Curve::kStep: return x >= 1.0f ? 1.0f : 0.0f;
    }
    return x;
}

Content read_content(RecordReader& r, const TreeLimits& limits) {
    Content c;
    if (auto root = r.record("root")) {
        c.root = TreeReader(limits).node(*root, 1);
    } else {
        r.missing("root");
        auto n = std::make_shared<Node>();
        n->id = "root";
        n->type = "Box";
        c.root = std::move(n);
    }
    c.style_sheets = r.texts("styleSheets");
    c.code_behind = r.text("codeBehind");
    if (auto component = r.record("component")) c.component = read_component(*component);
    c.unknown = r.unknown();
    return c;
}

Value write_content(const Content& c, Form form) {
    RecordWriter w(form);
    w.put("root", write_node(*c.root, form)).texts("styleSheets", c.style_sheets).text("codeBehind", c.code_behind);
    if (c.component) w.put("component", write_component(*c.component, form));
    return w.unknown(c.unknown).build();
}

Value write_node(const Node& n, Form form) {
    RecordWriter w(form);
    w.put("id", n.id).text("name", n.name).put("type", n.type).put_unless("typeVersion", n.type_version, 1).texts("classes", n.classes)
        .map("props", n.props).map("style", n.style).text("dataSource", n.data_source)
        .list("bindings", n.bindings, [form](const Binding& b) {
            return RecordWriter(form).put("target", b.target).put("path", b.path).word_unless("mode", b.mode, BindingMode::kToTarget)
                .text("converter", b.converter).unknown(b.unknown).build();
        });
    if (n.instance) w.put("instance", write_instance(*n.instance, form));
    if (!n.children.empty()) w.put("children", write_nodes(n.children, form));
    return w.unknown(n.unknown).build();
}

std::string read_part_id(RecordReader& r, std::string_view what, const std::string* id) {
    std::string declared = r.required_text("id");
    if (id == nullptr) return declared;
    if (declared != *id) r.error("INCONSISTENT_MANIFEST", "id", std::string(what) + " id '" + declared + "' does not match its entry name '" + *id + "'");
    return *id;
}

Sheet read_sheet(RecordReader& r, const std::string* id) {
    Sheet s;
    s.id = read_part_id(r, "Sheet", id);
    s.rules = r.list("rules", [](RecordReader& rule) {
        std::vector<Transition> transitions = sorted(rule.list("transitions", [](RecordReader& t) {
            Transition out{t.required_text("property"), t.required_number("duration", 0, kMaxSeconds)};
            const Easing::Curve curve = t.optional_enum("easing", Easing::Curve::kLinear);
            out.delay = t.optional_number("delay", 0, 0, kMaxSeconds);
            out.easing = read_easing(t, curve);
            out.unknown = t.unknown();
            return out;
        }), &Transition::property);
        return Rule{rule.required_text("selector"), rule.free_map("style"), std::move(transitions), rule.unknown()};
    });
    s.variables = r.free_map("variables");
    s.custom_states = sorted_unique(r.texts("customStates"));
    s.unknown = r.unknown();
    return s;
}

Value write_sheet(const Sheet& s, Form form) {
    return RecordWriter(form).put("id", s.id).map("variables", s.variables).texts("customStates", s.custom_states)
        .list("rules", s.rules, [form](const Rule& rule) {
            return RecordWriter(form).put("selector", rule.selector).map("style", rule.style)
                .list("transitions", rule.transitions, [form](const Transition& t) {
                    RecordWriter w(form);
                    w.put("property", t.property).put("duration", t.duration).word_unless("easing", t.easing.curve, Easing::Curve::kLinear)
                        .put_unless("delay", t.delay, 0.0);
                    write_bezier(w, t.easing);
                    return w.unknown(t.unknown).build();
                }).unknown(rule.unknown).build();
        }).unknown(s.unknown).build();
}

std::shared_ptr<const Node> read_node(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    return TreeReader({}).node(r, 1);
}

std::shared_ptr<const Sheet> read_sheet(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    return std::make_shared<const Sheet>(read_sheet(r));
}

std::shared_ptr<const Document> read_document(const Value& v) {
    auto d = std::make_shared<Document>();
    RecordReader r(&v, {}, nullptr);
    RecordReader content(v.field("document"), {}, nullptr);
    static_cast<Content&>(*d) = read_content(content, {});
    d->id = r.text("id");
    d->is_component = r.text("kind") == "component";
    for (const auto& [id, sheet] : r.free_map("styles")) d->styles[id] = read_sheet(sheet);
    d->animations = read_animations(v);
    for (const auto& [id, source] : r.free_map("scripts")) if (source.string() != nullptr) d->scripts[id] = *source.string();
    d->script_dependencies = r.texts("scriptDependencies");
    d->has_graphs = !r.texts("graphs").empty();
    d->ui_api = r.optional_int("uiApi", 1, 0, kMaxVersion);
    return d;
}

bool is_relative_path(std::string_view path) { return path.starts_with('.'); }

const Value* eval_path(const Value* cur, std::string_view path) {
    if (cur == nullptr || !is_relative_path(path)) return nullptr;
    std::size_t i = 1;
    while (i < path.size() && cur != nullptr) {
        if (path[i] == '.') {
            i++;
        } else if (path[i] == '[') {
            const std::size_t end = path.find(']', i);
            if (end == std::string_view::npos) return nullptr;
            int index = -1;
            const char* last = path.data() + end;
            const auto parsed = std::from_chars(path.data() + i + 1, last, index);
            if (parsed.ec != std::errc() || parsed.ptr != last) return nullptr;
            const Array* a = cur->array();
            cur = a != nullptr && index >= 0 && static_cast<std::size_t>(index) < a->size() ? &(*a)[static_cast<std::size_t>(index)] : nullptr;
            i = end + 1;
        } else {
            const std::size_t end = std::min(path.find_first_of(".[", i), path.size());
            cur = cur->field(path.substr(i, end - i));
            i = end;
        }
    }
    return cur;
}

}  // namespace mason::ui
