// The host side of the `ui` API: every h(op, ...) call of prelude.lua. An operation only reaches what its document may:
// its own elements (a component script only its subtree), the data and actions of its scope, its animations and the
// requests the host offers. Results are `true, values...`; what throws is `false, message`, which the prelude raises at
// the script's line.
#include "fields.hpp"
#include "script_context.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mason::ui {

namespace {

const Value kNil;

int64_t whole(double n) {  // 2^63 is the first double past the range
    if (std::isnan(n)) return 0;
    return n >= 9223372036854775808.0 ? std::numeric_limits<int64_t>::max() : n <= -9223372036854775808.0 ? std::numeric_limits<int64_t>::min() : static_cast<int64_t>(n);
}
int id_of(double n) { return static_cast<int>(std::clamp<int64_t>(whole(n), std::numeric_limits<int>::min(), std::numeric_limits<int>::max())); }

Value keys(const std::vector<Element*>& elements) {
    Array out;
    for (const Element* e : elements) out.emplace_back(e->key);
    return out;
}

const Value& option(const Value& options, std::string_view key) {
    const Value* v = options.field(key);
    return v == nullptr ? kNil : *v;
}

template <typename E, std::size_t N>
E chosen(const Value& v, const std::pair<std::string_view, E> (&choices)[N], E otherwise, const char* problem) {
    if (v.string() == nullptr) return otherwise;
    const auto it = std::ranges::find(choices, *v.string(), &std::pair<std::string_view, E>::first);
    if (it == std::end(choices)) throw std::invalid_argument(problem);
    return it->second;
}

Fill fill_of(const Value& options) {
    return chosen<Fill>(option(options, "fill"), {{"hold", Fill::kHold}, {"release", Fill::kRelease}}, Fill::kHold, "fill must be hold or release");
}
bool adds(const Value& options) {
    return chosen<bool>(option(options, "composite"), {{"replace", false}, {"add", true}}, false, "composite must be replace or add");
}
StopMode stop_mode(const Value& v) {
    return chosen<StopMode>(v, {{"hold", StopMode::kHold}, {"end", StopMode::kEnd}, {"release", StopMode::kRelease}}, StopMode::kHold,
                            "stop mode must be hold, end or release");
}

std::string_view trimmed(std::string_view s) {
    const auto blank = [](char c) { return static_cast<unsigned char>(c) <= ' '; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

std::optional<double> decimal_of(std::string_view s) {
    s = trimmed(s);
    if (s.starts_with('+')) s.remove_prefix(1);
    else if (s.starts_with("-+")) return std::nullopt;
    if (s.ends_with('d') || s.ends_with('f')) s.remove_suffix(1);
    double out = 0;
    const char* end = s.data() + s.size();
    const auto read = std::from_chars(s.data(), end, out);
    if (s.empty() || read.ptr != end || std::isalpha(static_cast<unsigned char>(s[s.starts_with('-')])) != 0) return std::nullopt;
    if (read.ec == std::errc::result_out_of_range) out = s.contains("e-") ? 0 : s.starts_with('-') ? -INFINITY : INFINITY;
    return out;
}

// "ease-out", or "cubic-bezier(x1, y1, x2, y2)".
Easing easing_of(const std::string& name) {
    std::string s(trimmed(name));
    for (char& c : s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    constexpr std::string_view kBezier = "cubic-bezier(";
    if (s.starts_with(kBezier) && s.ends_with(')')) {
        std::vector<std::optional<double>> points;
        std::string_view rest = std::string_view(s).substr(kBezier.size(), s.size() - kBezier.size() - 1);
        while (rest.ends_with(',')) rest.remove_suffix(1);
        for (std::size_t comma = 0; comma != std::string_view::npos;) {
            comma = rest.find(',');
            points.push_back(decimal_of(rest.substr(0, comma)));
            if (comma != std::string_view::npos) rest.remove_prefix(comma + 1);
        }
        if (points.size() == 4 && std::ranges::all_of(points, [](const auto& p) { return p.has_value(); })) {
            const auto within = [](double v, double low, double high) { return v >= low && v <= high; };
            if (!within(*points[0], 0, 1) || !within(*points[2], 0, 1)) throw std::invalid_argument("bezier x values must lie in [0, 1]");
            if (!within(*points[1], -10, 10) || !within(*points[3], -10, 10)) throw std::invalid_argument("bezier y values must lie in [-10, 10]");
            return {Easing::Curve::kLinear, std::array{*points[0], *points[1], *points[2], *points[3]}};
        }
    }
    const auto curve = from_word<Easing::Curve>(name);
    if (!curve) throw std::invalid_argument("unknown easing '" + name + "' (linear, ease-in, ease-out, ease-in-out, step or cubic-bezier(x1, y1, x2, y2))");
    return {*curve};
}

DataType converter_result(const std::string& name) {
    if (name.empty() || name == "any") return {};
    const bool nullable = name.ends_with('?');
    const auto kind = from_word<ValueType>(std::string_view(name).substr(0, name.size() - (nullable ? 1 : 0)));
    if (!kind) {
        throw std::invalid_argument("unknown converter result type '" + name
            + "' (bool, int, number, string, color, asset, list, object or any; ? makes it nullable)");
    }
    DataType out;
    out.kind = kind;
    out.nullable = nullable;
    return out;
}

// A target owned by a one-way binding refuses local writes: say so instead of ignoring them.
void require_unowned(const Element& e, const std::string& target) {
    const auto mode = e.binding_mode(target);
    if (mode != BindingMode::kToTarget && mode != BindingMode::kOnce) return;
    throw std::logic_error(target + " on " + e.key + " is owned by its " + (mode == BindingMode::kOnce ? "once" : "to-target")
        + " binding; local writes are refused");
}

int index_in(std::vector<std::string>& registered, const std::string& s) {
    const auto it = std::ranges::find(registered, s);
    if (it != registered.end()) return static_cast<int>(it - registered.begin());
    registered.push_back(s);
    return static_cast<int>(registered.size()) - 1;
}

}  // namespace

// The arguments of one call; what is missing is nil.
struct ScriptRuntime::Args {
    std::vector<Value> values;

    const Value& at(std::size_t i) const { return i < values.size() ? values[i] : kNil; }
    const std::string& text(std::size_t i, const char* what) const {
        if (at(i).string() == nullptr) throw std::invalid_argument(std::string(what) + " must be a string, got " + std::string(at(i).type_name()));
        return *at(i).string();
    }
    const std::string& key() const { return text(0, "element"); }
    double number(std::size_t i) const {
        if (at(i).number() == nullptr) throw std::invalid_argument("expected a number, got " + std::string(at(i).type_name()));
        return *at(i).number();
    }
    bool flag(std::size_t i) const { return at(i).is_true(); }
    Value fields(std::size_t i) const {
        const Value& v = at(i);
        if (v.object() != nullptr) return v;
        if (v.is_null() || (v.array() != nullptr && v.array()->empty())) return Object();
        throw std::invalid_argument("expected a table of named fields, got " + std::string(v.type_name()));
    }
};

struct ScriptRuntime::Op {
    bool pure;  // a converter may use it
    void (*run)(ScriptRuntime& r, const ContextPtr& c, const Args& a, LuaValues& out);
};

const std::map<std::string_view, ScriptRuntime::Op>& ScriptRuntime::ops() {
    using R = ScriptRuntime;
    using C = ContextPtr;
    using A = Args;
    using O = LuaValues;
    static const std::map<std::string_view, Op> kOps{
        // --- Elements ---
        {"q", {true, [](R& r, const C& c, const A& a, O& out) {
            const auto found = r.query(*c, a, true);
            out.add(found.empty() ? Value() : Value(found.front()->key));
        }}},
        {"qAll", {true, [](R& r, const C& c, const A& a, O& out) { out.add(keys(r.query(*c, a, false))); }}},
        {"get", {true, [](R& r, const C& c, const A& a, O& out) {
            const std::string key = c->key_of(a.text(0, "path"));
            out.add(r.session_.ui.find(key) != nullptr && c->in_scope(key) ? Value(key) : Value());
        }}},
        {"info", {true, [](R& r, const C& c, const A& a, O& out) {
            const std::string &key = a.key(), &what = a.text(1, "field");
            if (what == "exists") return out.add(r.session_.ui.find(key) != nullptr);
            const Element& e = r.element(*c, key);
            if (what == "name") out.add(e.node->name.empty() ? Value() : Value(e.node->name));
            else if (what == "type") out.add(e.node->type);
            else if (what == "id") out.add(e.node->id);
            else throw std::invalid_argument("unknown element field " + what);
        }}},
        {"parent", {true, [](R& r, const C& c, const A& a, O& out) {
            const Element* p = r.element(*c, a.key()).parent_element();
            out.add(p != nullptr && c->in_scope(p->key) ? Value(p->key) : Value());
        }}},
        {"children", {true, [](R& r, const C& c, const A& a, O& out) {
            Array found;
            for (const ElementPtr& e : r.element(*c, a.key()).children) if (c->in_scope(e->key)) found.emplace_back(e->key);
            out.add(std::move(found));
        }}},
        {"prop", {true, [](R& r, const C& c, const A& a, O& out) {
            const Element& e = r.element(*c, a.key());
            out.add(e.prop(a.text(1, "property")));
        }}},
        {"setProp", {false, [](R& r, const C& c, const A& a, O&) { r.set_prop(*c, a); }}},
        {"clearProp", {false, [](R& r, const C& c, const A& a, O&) { r.clear_prop(r.element(*c, a.key()), a.text(1, "property")); }}},
        {"classes", {true, [](R& r, const C& c, const A& a, O& out) {
            const auto& classes = r.element(*c, a.key()).classes;
            out.add(Array(classes.begin(), classes.end()));
        }}},
        {"hasClass", {true, [](R& r, const C& c, const A& a, O& out) {
            const Element& e = r.element(*c, a.key());
            out.add(e.has_class(a.text(1, "class")));
        }}},
        {"addClass", {false, [](R& r, const C& c, const A& a, O&) { r.change_class(*c, a, [](const Element&, const std::string&) { return true; }); }}},
        {"removeClass", {false, [](R& r, const C& c, const A& a, O&) { r.change_class(*c, a, [](const Element&, const std::string&) { return false; }); }}},
        {"toggleClass", {false, [](R& r, const C& c, const A& a, O&) {
            r.change_class(*c, a, [&](const Element& e, const std::string& name) { return a.at(2).string() != nullptr ? !e.has_class(name) : a.flag(2); });
        }}},
        {"setStyle", {false, [](R& r, const C& c, const A& a, O&) {
            Element& e = r.element(*c, a.key());
            const std::string& property = a.text(1, "property");
            require_unowned(e, "style:" + property);
            r.write_style(e, property, a.at(2));
        }}},
        {"clearStyle", {false, [](R& r, const C& c, const A& a, O&) { r.write_style(r.element(*c, a.key()), a.text(1, "property"), {}); }}},
        {"computed", {true, [](R& r, const C& c, const A& a, O& out) {
            const Element& e = r.element(*c, a.key());
            const Value* v = e.computed.get(a.text(1, "property"));
            out.add(v == nullptr ? Value() : *v);
        }}},
        {"hasState", {true, [](R& r, const C& c, const A& a, O& out) {
            const Element& e = r.element(*c, a.key());
            out.add(e.has_state(a.text(1, "state")));
        }}},
        {"setState", {false, [](R& r, const C& c, const A& a, O&) {
            Element& e = r.element(*c, a.key());
            const std::string& state = a.text(1, "state");
            if (state == "disabled") return r.set_enabled(e, !a.flag(2));
            r.journal(e, [state, before = e.has_state(state)](Element& now) { now.set_state(state, before); });
            e.set_state(state, a.flag(2));
        }}},
        {"enabled", {true, [](R& r, const C& c, const A& a, O& out) { out.add(r.element(*c, a.key()).enabled_in_hierarchy()); }}},
        {"setEnabled", {false, [](R& r, const C& c, const A& a, O&) { r.set_enabled(r.element(*c, a.key()), a.flag(1)); }}},
        {"focus", {false, [](R& r, const C& c, const A& a, O& out) {
            Element& e = r.element(*c, a.key());
            out.add(r.attached_ && r.session_.input.focus.focus(e, Device::kProgram));
        }}},
        {"scrollTo", {false, [](R& r, const C& c, const A& a, O&) {
            Element& e = r.element(*c, a.key());
            const auto x = static_cast<float>(a.number(1)), y = static_cast<float>(a.number(2));
            e.scroll_to(x, y);
        }}},
        {"rect", {true, [](R& r, const C& c, const A& a, O& out) {
            const Rect& rect = r.element(*c, a.key()).rect;
            const float scale = r.session_.ui.metrics().scale(), s = scale <= 0 ? 1 : scale;
            for (const float v : {rect.x, rect.y, rect.width, rect.height}) out.add(static_cast<double>(v / s));
        }}},
        {"param", {true, [](R& r, const C& c, const A& a, O& out) {
            const Element* e = r.session_.ui.find(c->root_key);
            const Value params = e == nullptr ? Value() : e->component_params;
            out.add(a.at(0).string() == nullptr ? params : option(params, *a.at(0).string()));
        }}},

        // --- Events and signals ---
        {"on", {false, [](R& r, const C& c, const A& a, O&) { r.on(c, a); }}},
        {"off", {false, [](R& r, const C& c, const A& a, O&) { r.off(*c, id_of(a.number(2))); }}},
        {"emit", {false, [](R& r, const C& c, const A& a, O&) { r.emit(*c, a); }}},
        {"raise", {false, [](R&, const C&, const A& a, O&) { a.text(0, "event"); }}},  // the prelude queues it; converters may not

        // --- Data and actions ---
        {"read", {true, [](R& r, const C& c, const A& a, O& out) {
            const DataPath path = DataPath::parse(a.text(0, "path"));
            r.scope().require_declared(path, r.site(*c, nullptr));
            const DataState s = r.scope().read(path);
            out.add(s.value);
            out.add(state_name(s));
        }}},
        {"watch", {false, [](R& r, const C& c, const A& a, O&) { r.watch(c, a); }}},
        {"unwatch", {false, [](R& r, const C& c, const A& a, O&) { r.unwatch(*c, id_of(a.number(0))); }}},
        {"action", {false, [](R& r, const C& c, const A& a, O& out) { out.add(token_value(r.invoke(c, a))); }}},
        {"cancelAction", {false, [](R& r, const C& c, const A& a, O& out) {
            const auto it = r.actions_.find(whole(a.number(0)));
            const bool own = it != r.actions_.end() && it->second.context == c;
            if (own) r.scope().cancel(CallPtr(it->second.call));
            out.add(own);
        }}},
        {"sleep", {false, [](R& r, const C& c, const A& a, O& out) {
            r.admit_handle(*c);
            const int64_t token = r.new_token();
            r.add_timer(*c, token, a.number(0));
            r.undo_with([&r, c, token] {
                std::erase_if(r.timers_, [token](const auto& t) { return t.first.second == token; });
                c->live.erase(token);
            });
            out.add(token_value(token));
        }}},
        {"converter", {false, [](R& r, const C& c, const A& a, O&) { r.declare_converter(c, a); }}},

        // --- Animation ---
        {"tween", {false, [](R& r, const C& c, const A& a, O& out) { out.add(token_value(r.animate(c, a, &R::tween))); }}},
        {"play", {false, [](R& r, const C& c, const A& a, O& out) { out.add(token_value(r.animate(c, a, &R::play))); }}},
        {"stopAnim", {false, [](R& r, const C& c, const A& a, O& out) {
            const int64_t token = whole(a.number(0));
            out.add(c->animations.contains(token) && r.session_.motion.animator.stop(token, stop_mode(a.at(1))));
        }}},
        {"stopClip", {false, [](R& r, const C& c, const A& a, O& out) {
            bool any = false;
            for (const int64_t t : r.session_.motion.animator.clip_tokens(c->owner, a.text(0, "clip"))) any |= r.session_.motion.animator.stop(t, stop_mode(a.at(1)));
            out.add(any);
        }}},
        {"seekAnim", {false, [](R& r, const C& c, const A& a, O& out) {
            const double seconds = a.number(2);
            bool any = false;
            for (const int64_t t : r.animations(*c, a)) any |= r.session_.motion.animator.seek(t, seconds);
            out.add(any);
        }}},
        {"speedAnim", {false, [](R& r, const C& c, const A& a, O& out) {
            const double rate = a.number(2);
            bool any = false;
            for (const int64_t t : r.animations(*c, a)) any |= r.session_.motion.animator.set_speed(t, rate);
            out.add(any);
        }}},
        {"release", {false, [](R& r, const C& c, const A& a, O&) { r.session_.motion.animator.release(r.element(*c, a.key()).key, a.text(1, "property")); }}},
        {"machineSet", {false, [](R& r, const C& c, const A& a, O& out) {
            r.admit_handle(*c);
            int64_t token = r.session_.motion.machines.set(c->scope_key, a.text(0, "machine"), a.text(1, "state"), r.animation_listener(c));
            if (token != 0) r.own_animation(*c, token);
            else r.add_timer(*c, token = r.new_token(), 0);  // reached already: the handle settles next frame
            out.add(token_value(token));
        }}},
        {"machineState", {false, [](R& r, const C& c, const A& a, O& out) {
            const std::string* state = r.session_.motion.machines.state(c->scope_key, a.text(0, "machine"));
            out.add(state == nullptr ? Value() : Value(*state));
        }}},
        {"clock", {false, [](R& r, const C&, const A& a, O& out) { out.add(r.session_.motion.clocks.now(a.at(0).string() == nullptr ? "ui" : *a.at(0).string())); }}},
        {"metrics", {false, [](R& r, const C&, const A&, O& out) {
            const Metrics& m = r.session_.ui.metrics();
            const auto number = [](float v) { return Value(static_cast<double>(v)); };
            out.add(Object{{"width", number(m.width)}, {"height", number(m.height)}, {"uiScale", number(m.ui_scale)}, {"pixelRatio", number(m.pixel_ratio)},
                           {"scale", number(m.scale())}});
        }}},

        // --- Requests to the host ---
        {"sound", {false, [](R& r, const C&, const A& a, O&) {
            const std::string& id = a.text(0, "sound");
            const Value options = a.fields(1);
            if (r.host_.play_sound) r.host_.play_sound(id, options);
        }}},
        {"navigate", {false, [](R& r, const C&, const A& a, O&) {
            const std::string& target = a.text(0, "target");
            const Value arguments = a.fields(1);
            if (!r.host_.navigate || !r.host_.navigate(target, arguments)) throw std::logic_error("this host cannot navigate to " + target);
        }}},
        {"close", {false, [](R& r, const C&, const A&, O&) { if (r.host_.request_close) r.host_.request_close(); }}},
        {"log", {true, [](R& r, const C& c, const A& a, O&) {
            const std::string source = c->at_instance(c->label()), message = a.at(1).string() == nullptr ? std::string() : *a.at(1).string();
            r.print(a.text(0, "level") == "warn" ? Severity::kWarning : Severity::kInfo, source, message);
            if (r.host_.log) r.host_.log(Severity::kInfo, source + ": " + message);
        }}},

        // --- Graphs in debug builds, modules, canvases ---
        {"trace", {true, [](R& r, const C& c, const A& a, O& out) {
            const auto paused = r.trace_hit(*c, a);
            out.add(paused ? token_value(*paused) : Value());
        }}},
        {"traceValue", {true, [](R& r, const C&, const A& a, O&) {
            if (r.debugger_) r.debugger_->values.insert_or_assign(a.text(0, "graph") + "#" + a.text(1, "node") + "." + a.text(2, "port"), a.at(3));
        }}},
        {"module", {true, [](R& r, const C& c, const A& a, O& out) {
            const auto [source, chunk] = r.module(*c, a.text(0, "module"));
            out.add(source);
            out.add(chunk);
        }}},
        {"canvasTexture", {false, [](R& r, const C& c, const A& a, O& out) { out.add(index_in(r.own_canvas(*c, a).textures, a.text(1, "texture"))); }}},
        {"canvasString", {false, [](R& r, const C& c, const A& a, O& out) { out.add(index_in(r.own_canvas(*c, a).strings, a.text(1, "string"))); }}},
    };
    return kOps;
}

void ScriptRuntime::run_op(int context, const std::vector<Value>& sent, LuaValues& out) {
    try {
        // Every argument before anything happens: an operation may come back here.
        Args a;
        for (std::size_t i = 1; i < sent.size(); i++) a.values.push_back(from_lua(sent[i]));
        if (sent.empty() || sent[0].string() == nullptr) throw std::invalid_argument("missing op");
        const std::string& name = *sent[0].string();
        const auto op = ops().find(name);
        if (pure_ > 0 && (op == ops().end() || !op->second.pure)) throw std::logic_error("converters are pure: ui." + name + " is not allowed here");
        const ContextPtr c = find(context);
        if (c == nullptr || c->closed) throw std::logic_error("this script's screen is closed");
        if (op == ops().end()) throw std::invalid_argument("unknown ui op " + name);
        out.add(true);
        op->second.run(*this, c, a, out);
    } catch (const std::exception& e) {
        out = LuaValues(false, e.what());
    }
}

// --- Elements -----------------------------------------------------------------------------------------------------

Element& ScriptRuntime::element(const Context& c, const std::string& key) {
    Element* e = session_.ui.find(key);
    if (e == nullptr) throw std::invalid_argument("no element " + key);
    if (!c.in_scope(key)) throw std::invalid_argument("element " + key + " is outside this component's scope");
    return *e;
}

// In tree order, inside the scope and below the given element.
std::vector<Element*> ScriptRuntime::query(const Context& c, const Args& a, bool first) {
    const Element* below = a.at(0).string() == nullptr ? session_.ui.find(c.root_key) : &element(c, *a.at(0).string());
    std::vector<Element*> out;
    for (Element* e : session_.ui.select(a.text(1, "selector"))) {
        if (!c.in_scope(e->key) || (below != nullptr && !is_inside(e, below))) continue;
        out.push_back(e);
        if (first) break;
    }
    return out;
}

void ScriptRuntime::set_prop(const Context& c, const Args& a) {
    Element& e = element(c, a.key());
    const std::string& property = a.text(1, "property");
    if (!e.widget.properties.contains(property)) throw std::invalid_argument(e.node->type + " has no property " + property);
    if (a.at(2).is_null()) return clear_prop(e, property);
    if (const std::string problem = e.widget.problem(property, a.at(2)); !problem.empty()) throw std::invalid_argument(problem);
    require_unowned(e, "prop:" + property);
    journal_prop(e, property);
    e.write_prop(property, a.at(2));
}

void ScriptRuntime::clear_prop(Element& e, const std::string& property) {
    journal_prop(e, property);
    e.set_prop(Layer::kLocal, property, nullptr);
}

void ScriptRuntime::journal_prop(const Element& e, const std::string& property) {
    const Value* before = e.layer_prop(Layer::kLocal, property);
    journal(e, [property, before = before == nullptr ? std::nullopt : std::optional(*before)](Element& now) {
        if (before) now.write_prop(property, *before);
        else now.set_prop(Layer::kLocal, property, nullptr);
    });
}

void ScriptRuntime::write_style(Element& e, const std::string& property, const Value& value) {
    const Value* before = e.layer_style(Layer::kLocal, property);
    const auto write = [property](Element& now, const Value* v) {
        if (v != nullptr) now.write_style(property, *v);
        else now.set_style(Layer::kLocal, property, nullptr);
    };
    journal(e, [write, before = before == nullptr ? std::nullopt : std::optional(*before)](Element& now) { write(now, before ? &*before : nullptr); });
    write(e, value.is_null() ? nullptr : &value);
}

template <typename Wanted>
void ScriptRuntime::change_class(const Context& c, const Args& a, Wanted&& wanted) {
    Element& e = element(c, a.key());
    const std::string& name = a.text(1, "class");
    require_unowned(e, "class:" + name);
    journal(e, [name, before = e.local_class(name)](Element& now) {
        now.set_class(Layer::kLocal, name, std::nullopt);
        if (before) now.write_class(name, *before);
    });
    e.write_class(name, wanted(e, name));
}

void ScriptRuntime::set_enabled(Element& e, bool on) {
    journal(e, [before = e.enabled](Element& now) { now.set_enabled(before); });
    e.set_enabled(on);
}

// --- Events and signals ----------------------------------------------------------------------------------------------

void ScriptRuntime::on(const ContextPtr& c, const Args& a) {
    const std::string& key = a.key();
    const Element& e = element(*c, key);
    const std::string& event = a.text(1, "event");
    const int id = id_of(a.number(2));
    if (c->handlers.size() + c->signals.size() >= kMaxHandlers) {
        throw std::logic_error("this script registered " + std::to_string(kMaxHandlers) + " handlers; remove some (el:off) before adding more");
    }
    if (const auto type = event_named(event)) {
        const int registration = session_.input.events.on(e, *type, [c, id](Event& ev) { if (c->runtime != nullptr) c->runtime->on_event(c, id, ev); }, a.flag(3));
        c->handlers.insert_or_assign(id, Context::Handler{key, *type, registration});
    } else {
        const auto component = e.is("Instance") && e.node->instance && session_.ui.context().component ? session_.ui.context().component(e.node->instance->component) : nullptr;
        if (component == nullptr || !component->component || !std::ranges::contains(component->component->signals, event, &SignalDef::name)) {
            throw std::invalid_argument("unknown event '" + event + "'" + (e.is("Instance") ? " (and not a signal of this component)" : "") + "; events: " + event_names());
        }
        c->signals.insert(id);
        signal_listeners_.push_back({key, event, c, id});
    }
    undo_with([this, c, id] { off(*c, id); });
}

void ScriptRuntime::off(Context& c, int id) {
    if (const auto h = c.handlers.extract(id)) return session_.input.events.off(h.mapped().key, h.mapped().registration);
    if (c.signals.erase(id) > 0) std::erase_if(signal_listeners_, [&](const SignalListener& l) { return l.context.get() == &c && l.id == id; });
}

void ScriptRuntime::emit(const Context& c, const Args& a) {
    if (c.screen()) throw std::logic_error("ui.emit raises a component's signal; a screen script has none");
    const std::string& name = a.text(0, "signal");
    const Value given = a.fields(1);
    const std::vector<SignalDef> signals = c.document->component ? c.document->component->signals : std::vector<SignalDef>();
    const auto def = std::ranges::find(signals, name, &SignalDef::name);
    if (def == signals.end()) throw std::invalid_argument("component " + c.document->id + " declares no signal '" + name + "'");
    for (const Param& p : def->args) {
        DataType type;
        type.kind = p.type;
        if (const std::string problem = type.problem(option(given, p.name), p.name); !problem.empty()) throw std::invalid_argument("signal " + name + ": " + problem);
    }
    for (const Field& f : *given.object()) {
        if (!std::ranges::contains(def->args, f.first, &Param::name)) throw std::invalid_argument("signal " + name + " has no argument " + f.first);
    }
    signal(c.root_key, name, given);
}

// --- Data, actions, converters --------------------------------------------------------------------------------------------

Scope& ScriptRuntime::scope() const {
    if (!attached_ || session_.scope == nullptr) throw std::logic_error("this document is not bound to a host: no data or actions");
    return *session_.scope;
}

// Where a call came from: the graph node on the Lua stack, else the element whose handler runs, else the script's root.
CallSite ScriptRuntime::site(const Context& c, const Value* traceback) const {
    if (traceback != nullptr && traceback->string() != nullptr) {
        if (std::string node = graph_node_at(c, *traceback->string()); !node.empty()) return {std::move(node), CallSite::Origin::kGraph};
    }
    return {current_element_.empty() ? c.root_key : current_element_, CallSite::Origin::kScript};
}

void ScriptRuntime::watch(const ContextPtr& c, const Args& a) {
    const int id = id_of(a.number(1));
    const DataPath path = DataPath::parse(a.text(0, "path"));
    scope().require_declared(path, site(*c, nullptr));
    if (c->watches.size() >= kMaxWatches) {
        throw std::logic_error("this script holds " + std::to_string(kMaxWatches) + " watches; cancel some before watching more");
    }
    c->watches[id] = scope().watch(path, [c, id](const DataState& state, const ListChanges&) {
        if (c->runtime == nullptr || c->closed) return;
        auto& changes = c->runtime->watch_changes_;
        const auto queued = std::ranges::find_if(changes, [&](const WatchChange& w) { return w.context == c && w.id == id; });
        if (queued != changes.end()) queued->state = state;
        else changes.push_back({c, id, state});
    });
    undo_with([this, c, id] { unwatch(*c, id); });
}

void ScriptRuntime::unwatch(Context& c, int id) {
    if (const auto w = c.watches.extract(id)) scope().unwatch(w.mapped());
}

// An unawaited flood would grow without bound.
void ScriptRuntime::admit_handle(const Context& c) const {
    if (c.live.size() < kMaxHandles) return;
    throw std::logic_error("this script holds " + std::to_string(kMaxHandles)
        + " unsettled handles (actions, timers, animations); await, stop or cancel some before starting more");
}

int64_t ScriptRuntime::invoke(const ContextPtr& c, const Args& a) {
    const Value& given = a.at(1);
    if (given.object() == nullptr && (given.array() == nullptr || !given.array()->empty())) {
        throw std::invalid_argument("action arguments must be a table of named fields");
    }
    admit_handle(*c);
    const CallPtr call = scope().invoke(a.text(0, "action"), given.object() == nullptr ? Value(Object()) : given, site(*c, &a.at(2)));
    const int64_t token = new_token();
    c->live.insert(token);
    actions_.emplace(token, Action{c, call});
    scope().when_settled(call, [c, token, generation = generation_](const ActionCall& done) {
        ScriptRuntime* r = c->runtime;
        // Cancelled with its task, or from before a reload: nobody waits.
        if (r == nullptr || r->actions_.erase(token) == 0 || r->generation_ != generation || r->closed_) return;
        using enum ActionCall::State;
        r->settlements_.push_back({c, token, done.state == kSucceeded ? "ok" : done.state == kCancelled ? "cancelled" : done.state == kRejected ? "rejected" : "failed",
                                   done.state == kSucceeded ? done.result : Value(done.error), generation});
    });
    return token;
}

void ScriptRuntime::declare_converter(const ContextPtr& c, const Args& a) {
    const std::string& name = a.text(0, "name");
    const auto direction = [&](bool back) -> Converter::Function {
        return [c, name, back](const Value& v) -> std::optional<Value> {
            if (c->disabled_converters.contains(name)) throw std::runtime_error(kIllegalState + ("converter " + name + " is disabled after an error"));
            if (c->runtime == nullptr || c->closed) throw std::runtime_error(kIllegalState + ("the code-behind of converter " + name + " is closed"));
            return c->runtime->convert(*c, name, back, v);
        };
    };
    Converter converter{converter_result(a.text(1, "result")), direction(false), a.flag(2) ? direction(true) : Converter::Function()};
    c->converters.insert_or_assign(name, std::make_shared<const Converter>(std::move(converter)));
    if (const auto it = c->disabled_converters.find(name); it != c->disabled_converters.end()) c->disabled_converters.erase(it);
}

// --- Animation -----------------------------------------------------------------------------------------------------------------

int64_t ScriptRuntime::animate(const ContextPtr& c, const Args& a, int64_t (ScriptRuntime::*begin)(const ContextPtr&, const Args&)) {
    admit_handle(*c);
    const int64_t token = (this->*begin)(c, a);
    own_animation(*c, token);
    undo_with([this, token] { session_.motion.animator.stop(token, StopMode::kRelease); });  // or it claims the restored values again
    return token;
}

void ScriptRuntime::own_animation(Context& c, int64_t token) {
    c.live.insert(token);
    c.animations.insert(token);
    if (c.animations.size() > kMaxHandles) c.animations.erase(c.animations.begin());
}

std::string ScriptRuntime::clock_of(const Value& options) {
    const std::string clock = option(options, "clock").string() == nullptr ? "ui" : *option(options, "clock").string();
    session_.motion.clocks.now(clock);  // throws for one nobody defined
    return clock;
}

int64_t ScriptRuntime::tween(const ContextPtr& c, const Args& a) {
    const std::string& key = element(*c, a.key()).key;
    const Object* targets = a.at(1).object();
    if (targets == nullptr || targets->empty()) throw std::invalid_argument("tween(el, props, ...): props must name style properties");
    const Easing easing = easing_of(a.at(3).string() == nullptr ? "linear" : *a.at(3).string());
    const Value options = a.fields(4);
    TweenOptions o;
    o.delay = number(options, "delay", 0);
    o.clock = clock_of(options);
    o.fill = fill_of(options);
    if (const Object* from = option(options, "from").object()) o.from.insert(from->begin(), from->end());
    o.add = adds(options);
    return session_.motion.animator.tween(c->owner, key, *targets, a.number(2), easing, o, animation_listener(c));
}

int64_t ScriptRuntime::play(const ContextPtr& c, const Args& a) {
    const Value options = a.fields(1);
    const auto clip = [&](const std::string& id) {
        const auto& clips = c->document->animations->clips;
        const auto it = clips.find(id);
        if (it != clips.end()) return it->second;
        std::string ids;
        for (const auto& [name, known] : clips) ids += (ids.empty() ? "" : ", ") + name;
        throw std::invalid_argument("no animation clip '" + id + "' in " + c->document->id + " (clips: [" + ids + "])");
    };
    std::shared_ptr<const Clip> played = clip(a.text(0, "clip"));
    if (const std::string* calm = option(options, "reduced").string(); calm != nullptr && session_.ui.reduced_motion()) played = clip(*calm);
    PlayOptions o;
    o.speed = number(options, "speed", 1);
    const Value& loop = option(options, "loop");
    if (loop.string() != nullptr) {
        o.loop = from_word<Loop>(*loop.string());
        if (!o.loop) throw std::invalid_argument("loop must be once, loop or ping-pong");
    } else if (loop.boolean() != nullptr) {
        o.loop = loop.is_true() ? Loop::kLoop : Loop::kOnce;
    }
    o.blend = number(options, "blend", 0);
    o.at = number(options, "at", 0);
    o.restart = option(options, "restart").boolean() == nullptr || option(options, "restart").is_true();
    o.clock = clock_of(options);
    o.fill = fill_of(options);
    o.add = adds(options);
    return session_.motion.animator.play(c->owner, played, c->scope_key, o, animation_listener(c));
}

// (token, nil) names one of its animations, (nil, clip) those of a clip.
std::vector<int64_t> ScriptRuntime::animations(const Context& c, const Args& a) const {
    if (a.at(0).number() == nullptr) return session_.motion.animator.clip_tokens(c.owner, a.text(1, "clip"));
    const int64_t token = whole(a.number(0));
    return c.animations.contains(token) ? std::vector{token} : std::vector<int64_t>();
}

// --- Modules, canvases, traces ---------------------------------------------------------------------------------------------------

// Only what the document carries or declares; there is no file search.
std::pair<std::string, std::string> ScriptRuntime::module(const Context& c, const std::string& name) {
    const Document& d = *c.document;
    std::optional<std::string> source;
    if (!name.contains(':')) {
        const auto it = d.scripts.find(name);
        if (it == d.scripts.end()) throw ModuleError(ScriptCode::kModuleNotFound, "no script scripts/" + name + ".lua in " + d.id);
        source = it->second;
    } else {
        if (!std::ranges::contains(d.script_dependencies, name)) {
            throw ModuleError(ScriptCode::kUndeclaredModule, "module " + name + " is not a declared script dependency of " + d.id);
        }
        source = host_.script ? host_.script(name) : std::nullopt;
        if (!source) throw ModuleError(ScriptCode::kModuleNotFound, "script dependency " + name + " of " + d.id + " cannot be resolved");
    }
    if (source->starts_with('\x1b')) throw ModuleError(ScriptCode::kBinaryScript, "module " + name + " is a binary chunk; only Lua source runs");
    return {std::move(*source), Context::chunk_of(name)};
}

ScriptRuntime::Canvas& ScriptRuntime::own_canvas(const Context& c, const Args& a) {
    const auto it = c.canvases.find(a.text(0, "canvas"));
    if (it == c.canvases.end()) throw std::invalid_argument("element " + a.text(0, "canvas") + " is not a Canvas of this script");
    return *it->second;
}

// A node of a debug-compiled graph runs: the token to wait for when a breakpoint pauses its task.
std::optional<int64_t> ScriptRuntime::trace_hit(const Context& c, const Args& a) {
    if (!debugger_) return std::nullopt;
    const std::string &graph = a.text(0, "graph"), &node = a.text(1, "node"), key = graph + "#" + node;
    GraphDebugger::Hit& hit = debugger_->hits[key];
    hit = {time_, hit.count + 1};
    debugger_->trace.push_back(key);
    while (debugger_->trace.size() > debugger_->trace_limit) debugger_->trace.pop_front();
    if (!a.flag(2) || !debugger_->breakpoints.contains(key)) return std::nullopt;
    const int64_t token = new_token();
    const std::string source = c.at_instance(c.label());
    debugger_->paused_[token] = {graph, node, source};
    debugger_->contexts_[token] = c.id;
    print(Severity::kInfo, source, "paused at breakpoint " + key);
    return token;
}

}  // namespace mason::ui
