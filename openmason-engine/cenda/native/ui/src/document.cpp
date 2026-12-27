#include "document.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mason::ui {

namespace {

constexpr std::string_view kTypeNames[] = {"bool", "int", "number", "string", "color", "asset", "list", "object"};
constexpr std::string_view kCurveNames[] = {"linear", "ease-in", "ease-out", "ease-in-out", "step"};
constexpr std::string_view kModeNames[] = {"to-target", "two-way", "to-source", "once"};

// Position of `name` in a table of wire names.
template <typename E, std::size_t N>
std::optional<E> named(const std::string_view (&names)[N], std::string_view name) {
    const auto it = std::ranges::find(names, name);
    if (it == std::end(names)) return std::nullopt;
    return static_cast<E>(it - std::begin(names));
}

std::string text(const Value& v, std::string_view key) {
    const Value* f = v.field(key);
    const std::string* s = f == nullptr ? nullptr : f->string();
    return s == nullptr ? std::string() : *s;
}

double number(const Value& v, std::string_view key, double fallback) {
    const Value* f = v.field(key);
    const double* n = f == nullptr ? nullptr : f->number();
    return n == nullptr ? fallback : *n;
}

ValueMap map_of(const Value& v, std::string_view key) {
    ValueMap out;
    const Value* f = v.field(key);
    if (const Object* o = f == nullptr ? nullptr : f->object()) out.insert(o->begin(), o->end());
    return out;
}

// Every element of an array field through `read`.
template <typename Fn>
auto list_of(const Value& v, std::string_view key, Fn&& read) {
    std::vector<decltype(read(v))> out;
    const Value* f = v.field(key);
    if (const Array* a = f == nullptr ? nullptr : f->array()) {
        out.reserve(a->size());
        for (const Value& item : *a) out.push_back(read(item));
    }
    return out;
}

std::vector<std::string> strings(const Value& v, std::string_view key) {
    return list_of(v, key, [](const Value& s) { return s.string() == nullptr ? std::string() : *s.string(); });
}

Easing read_easing(const Value& v) {
    Easing e;
    e.curve = easing_curve(text(v, "easing")).value_or(Easing::Curve::kLinear);
    const Value* b = v.field("bezier");
    const Array* points = b == nullptr ? nullptr : b->array();
    if (points != nullptr && points->size() == 4 && std::ranges::all_of(*points, [](const Value& p) { return p.number() != nullptr; })) {
        e.bezier = {*(*points)[0].number(), *(*points)[1].number(), *(*points)[2].number(), *(*points)[3].number()};
    }
    return e;
}

ComponentUse read_instance(const Value& v) {
    ComponentUse out{text(v, "component"), map_of(v, "params"), list_of(v, "overrides", [](const Value& o) {
        return Override{text(o, "target"), map_of(o, "props"), map_of(o, "style"), strings(o, "addClasses"), strings(o, "removeClasses")};
    }), {}};
    const Value* slots = v.field("slots");
    if (const Object* o = slots == nullptr ? nullptr : slots->object()) {
        for (const Field& f : *o) out.slots[f.first] = list_of(*slots, f.first, read_node);
    }
    return out;
}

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

std::string_view wire_name(ValueType type) { return kTypeNames[static_cast<std::size_t>(type)]; }
std::optional<ValueType> value_type(std::string_view wire) { return named<ValueType>(kTypeNames, wire); }
std::optional<Easing::Curve> easing_curve(std::string_view wire) { return named<Easing::Curve>(kCurveNames, wire); }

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

std::shared_ptr<const Node> read_node(const Value& v) {
    auto n = std::make_shared<Node>();
    n->id = text(v, "id");
    n->name = text(v, "name");
    n->type = text(v, "type");
    n->type_version = static_cast<int>(number(v, "typeVersion", 1));
    n->classes = strings(v, "classes");
    n->props = map_of(v, "props");
    n->style = map_of(v, "style");
    n->data_source = text(v, "dataSource");
    n->bindings = list_of(v, "bindings", [](const Value& b) {
        return Binding{text(b, "target"), text(b, "path"),
                       named<BindingMode>(kModeNames, text(b, "mode")).value_or(BindingMode::kToTarget), text(b, "converter")};
    });
    if (const Value* i = v.field("instance"); i != nullptr && i->object() != nullptr) n->instance = read_instance(*i);
    n->children = list_of(v, "children", read_node);
    return n;
}

std::shared_ptr<const Sheet> read_sheet(const Value& v) {
    return std::make_shared<const Sheet>(Sheet{text(v, "id"), map_of(v, "variables"), strings(v, "customStates"),
        list_of(v, "rules", [](const Value& r) {
            return Rule{text(r, "selector"), map_of(r, "style"), list_of(r, "transitions", [](const Value& t) {
                return Transition{text(t, "property"), number(t, "duration", 0), number(t, "delay", 0), read_easing(t)};
            })};
        })});
}

std::shared_ptr<const Document> read_document(const Value& v) {
    auto d = std::make_shared<Document>();
    d->id = text(v, "id");
    d->is_component = text(v, "kind") == "component";
    static const Value kNone;
    const Value* doc = v.field("document");
    if (doc == nullptr) doc = &kNone;
    const Value* root = doc->field("root");
    d->root = read_node(root == nullptr ? kNone : *root);
    d->style_sheets = strings(*doc, "styleSheets");
    d->code_behind = text(*doc, "codeBehind");
    if (const Value* c = doc->field("component"); c != nullptr && c->object() != nullptr) {
        d->component = Component{list_of(*c, "params", [](const Value& p) {
            const Value* def = p.field("default");
            return Param{text(p, "name"), value_type(text(p, "type")).value_or(ValueType::kString), def == nullptr ? Value() : *def};
        }), list_of(*c, "slots", [](const Value& s) { return Slot{text(s, "name"), text(s, "host")}; })};
    }
    const Value* styles = v.field("styles");
    if (const Object* o = styles == nullptr ? nullptr : styles->object()) {
        for (const Field& f : *o) d->styles[f.first] = read_sheet(f.second);
    }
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
