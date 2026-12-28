// The JSON of FX documents: effects, graphs and systems (omformat/omfx.hpp), read strictly and written as the Java
// codec wrote them (Jackson's layout, every member present).

#include "omfx_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <set>

namespace cenda::omformat::omfx {

namespace detail {

bool blank(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
}

std::string trimmed(std::string_view s) {
    while (!s.empty() && blank(s.substr(0, 1))) s.remove_prefix(1);
    while (!s.empty() && blank(s.substr(s.size() - 1))) s.remove_suffix(1);
    return std::string(s);
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string shout(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

json::DocPtr parse_library(std::string_view text) {
    json::DocPtr doc(yyjson_read(text.data(), text.size(), YYJSON_READ_NOFLAG));
    return doc || text.starts_with("\xEF\xBB\xBF") ? parse(text, "particle library") : parse(text, "not a particle library");
}

json::DocPtr parse(std::string_view text, const std::string& what) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    yyjson_read_err err{};
    json::DocPtr doc(yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_NOFLAG, nullptr, &err));
    if (!doc) throw format_error(cat(what, ": not valid JSON: ", err.msg, " at byte ", err.pos));
    if (!yyjson_is_obj(yyjson_doc_get_root(doc.get()))) throw format_error(what + " must be a JSON object");
    return doc;
}

std::vector<std::pair<std::string, std::string>> raw_members(std::string_view text) {
    std::vector<std::pair<std::string, std::string>> out;
    std::size_t at = 0;
    const auto space = [&] {
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at])) != 0) at++;
    };
    const auto string_end = [&](std::size_t from) {
        std::size_t i = from + 1;
        while (i < text.size() && text[i] != '"') i += text[i] == '\\' ? 2U : 1U;
        return i + 1;
    };
    at = text.find('{');
    if (at == std::string_view::npos) return out;
    at++;
    for (;;) {
        space();
        if (at >= text.size() || text[at] != '"') return out;
        const std::size_t key_end = string_end(at);
        // The parser undoes the key's escapes.
        const std::string wrapped = "[" + std::string(text.substr(at, key_end - at)) + "]";
        const json::DocPtr key(yyjson_read(wrapped.data(), wrapped.size(), YYJSON_READ_NOFLAG));
        yyjson_val* name = key ? yyjson_arr_get_first(yyjson_doc_get_root(key.get())) : nullptr;
        if (name == nullptr) return out;
        at = key_end;
        space();
        at++;  // ':'
        space();
        const std::size_t from = at;
        for (int depth = 0; at < text.size();) {
            const char c = text[at];
            if (c == '"') {
                at = string_end(at);
                continue;
            }
            if (depth == 0 && (c == ',' || c == '}')) break;
            depth += (c == '{' || c == '[') ? 1 : (c == '}' || c == ']') ? -1 : 0;
            at++;
        }
        std::string_view value = text.substr(from, std::min(at, text.size()) - from);
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0) value.remove_suffix(1);
        out.emplace_back(std::string(yyjson_get_str(name), yyjson_get_len(name)), std::string(value));
        if (at >= text.size() || text[at] == '}') return out;
        at++;
    }
}

}  // namespace detail

using namespace detail;

namespace {

// ---- reading values -------------------------------------------------------------------------------

std::string str(yyjson_val* v) { return {yyjson_get_str(v), yyjson_get_len(v)}; }

// A scalar as text, as Jackson's asText gives it.
std::string as_text(yyjson_val* v, const char* fallback) {
    if (v == nullptr || yyjson_is_null(v)) return fallback;
    if (yyjson_is_str(v)) return str(v);
    if (yyjson_is_ctn(v)) return "";
    std::size_t len = 0;
    const json::CharPtr text(yyjson_val_write(v, YYJSON_WRITE_NOFLAG, &len));
    return {text.get(), len};
}

// A member, null when it is missing or null.
yyjson_val* get(yyjson_val* object, const char* key) {
    yyjson_val* v = yyjson_obj_get(object, key);
    return yyjson_is_null(v) ? nullptr : v;
}

float number(yyjson_val* v) { return static_cast<float>(yyjson_get_num(v)); }

std::int32_t integer_of(double v) {
    if (std::isnan(v)) return 0;
    return static_cast<std::int32_t>(std::clamp(v, -2147483648.0, 2147483647.0));
}

template <class F>
void each(yyjson_val* array, F&& f) {
    std::size_t i = 0, n = 0;
    yyjson_val* v = nullptr;
    yyjson_arr_foreach(array, i, n, v) { f(v); }
}

// Reads the members of one object; every failure starts with where it is.
class Object {
public:
    Object(yyjson_val* v, std::string at) : v_(v), at_(std::move(at)) {
        if (!yyjson_is_obj(v)) refuse(at_, " must be an object");
    }
    void place(std::string at) { at_ = std::move(at); }
    [[nodiscard]] const std::string& at() const { return at_; }
    [[nodiscard]] yyjson_val* operator[](const char* key) const { return get(v_, key); }

    [[nodiscard]] std::string text(const char* key) const {
        yyjson_val* v = (*this)[key];
        if (!yyjson_is_str(v) || blank(str(v))) fail(key, "must be a non-blank string");
        return str(v);
    }
    [[nodiscard]] std::optional<std::string> maybe(const char* key) const {
        yyjson_val* v = (*this)[key];
        if (v == nullptr) return std::nullopt;
        if (!yyjson_is_str(v)) fail(key, "must be a string or null");
        return str(v);
    }
    // maybe(), and blank is none.
    [[nodiscard]] std::optional<std::string> given(const char* key) const {
        std::optional<std::string> v = maybe(key);
        if (v && blank(*v)) v.reset();
        return v;
    }
    [[nodiscard]] float num(const char* key, float fallback) const {
        yyjson_val* v = (*this)[key];
        if (v == nullptr) return fallback;
        if (!yyjson_is_num(v)) fail(key, "must be a number");
        return number(v);
    }
    [[nodiscard]] std::int32_t integer(const char* key, std::int32_t fallback) const {
        yyjson_val* v = (*this)[key];
        if (v == nullptr) return fallback;
        const double d = yyjson_get_num(v);
        if (!yyjson_is_int(v) || d < -2147483648.0 || d > 2147483647.0) fail(key, "must be an integer");
        return static_cast<std::int32_t>(d);
    }
    [[nodiscard]] bool flag(const char* key, bool fallback) const {
        yyjson_val* v = (*this)[key];
        if (v == nullptr) return fallback;
        if (!yyjson_is_bool(v)) fail(key, "must be true or false");
        return yyjson_get_bool(v);
    }
    [[nodiscard]] std::uint32_t color(const char* key, std::uint32_t fallback) const {
        yyjson_val* v = (*this)[key];
        if (v == nullptr) return fallback;
        if (!yyjson_is_str(v)) fail(key, "must be \"#RRGGBB\" or \"#RRGGBBAA\"");
        try {
            return parse_color(str(v));
        } catch (const std::invalid_argument& e) {
            refuse(at_, ": ", e.what());
        }
    }
    template <std::size_t N>
    [[nodiscard]] std::optional<std::array<float, N>> numbers(const char* key) const {
        yyjson_val* v = (*this)[key];
        if (v == nullptr) return std::nullopt;
        std::array<float, N> out{};
        std::size_t n = 0;
        bool ok = yyjson_arr_size(v) == N;
        each(v, [&](yyjson_val* e) {
            ok = ok && yyjson_is_num(e);
            if (ok) out[n++] = number(e);
        });
        if (!ok) fail(key, cat("must be an array of ", N, " numbers"));
        return out;
    }
    template <class E>
    [[nodiscard]] E name(const char* key) const {
        return pick<E>(text(key));
    }
    template <class E>
    [[nodiscard]] E pick(const std::string& text) const {
        std::string known;
        const std::string wanted = lower(trimmed(text));
        for (std::size_t i = 0; i < std::size(Names<E>::all); i++) {
            if (wanted == Names<E>::all[i]) return static_cast<E>(i);
            known += cat(i == 0 ? "" : ", ", Names<E>::all[i]);
        }
        refuse(at_, ": unknown ", Names<E>::type, " '", text, "' (one of ", known, ")");
    }
    [[noreturn]] void fail(const char* key, const std::string& why) const { refuse(at_, ": '", key, "' ", why); }

private:
    yyjson_val* v_;
    std::string at_;
};

// Adds where a rule was broken to what it says.
template <class T>
T checked(const std::string& at, T value) {
    try {
        validate(value);
    } catch (const std::invalid_argument& e) {
        refuse(at, ": ", e.what());
    }
    return value;
}

yyjson_val* list(yyjson_val* root, const char* key) {
    yyjson_val* v = get(root, key);
    if (v != nullptr && !yyjson_is_arr(v)) refuse("'", key, "' must be an array");
    return v;
}

// ---- graphs --------------------------------------------------------------------------------------

std::vector<float> floats(yyjson_val* v) {
    std::vector<float> out;
    each(v, [&](yyjson_val* e) {
        if (!yyjson_is_num(e)) refuse("values must be numbers");
        out.push_back(number(e));
    });
    return out;
}

std::string required(yyjson_val* object, const char* key) {
    yyjson_val* v = yyjson_obj_get(object, key);
    if (!yyjson_is_str(v)) refuse("missing '", key, "'");
    return str(v);
}

template <class E>
E named(const std::string& text) {
    const std::string wanted = lower(text);
    for (std::size_t i = 0; i < std::size(Names<E>::all); i++) {
        if (wanted == Names<E>::all[i]) return static_cast<E>(i);
    }
    refuse("unknown ", Names<E>::type, " '", text, "'");
}

Node parse_node(yyjson_val* v) {
    Node out;
    out.id = required(v, "id");
    out.op = named<Op>(required(v, "op"));
    each(yyjson_obj_get(v, "in"), [&](yyjson_val* i) { out.inputs.push_back(as_text(i, "null")); });
    out.values = floats(yyjson_obj_get(v, "values"));
    if (yyjson_val* a = yyjson_obj_get(v, "attribute"); a != nullptr) out.attribute = as_text(a, "null");
    return out;
}

Graph graph_of(yyjson_val* root) {
    Graph g;
    if (yyjson_val* v = yyjson_obj_get(root, "version"); yyjson_is_num(v)) g.version = integer_of(yyjson_get_num(v));
    each(yyjson_obj_get(root, "attributes"), [&](yyjson_val* v) {
        Attribute a;
        a.name = required(v, "name");
        a.type = named<ValueType>(required(v, "type"));
        a.initial = floats(yyjson_obj_get(v, "default"));
        if (a.initial.empty()) a.initial.assign(static_cast<std::size_t>(width(a.type)), 0.F);
        g.attributes.push_back(std::move(a));
    });
    each(yyjson_obj_get(root, "stages"), [&](yyjson_val* s) {
        StageStack stack;
        each(yyjson_obj_get(s, "modules"), [&](yyjson_val* m) {
            Module module;
            module.name = as_text(yyjson_obj_get(m, "name"), as_text(yyjson_obj_get(m, "builtin"), "").c_str());
            if (yyjson_val* builtin = yyjson_obj_get(m, "builtin"); builtin != nullptr) {
                module.builtin = as_text(builtin, "null");
            } else {
                each(yyjson_obj_get(m, "nodes"), [&](yyjson_val* n) { module.nodes.push_back(parse_node(n)); });
            }
            stack.modules.push_back(std::move(module));
        });
        stack.stage = named<Stage>(required(s, "stage"));
        g.stages.push_back(std::move(stack));
    });
    validate(g);
    return g;
}

// ---- effects ------------------------------------------------------------------------------------

void range(const Object& o, const char* key, Range& out) {
    yyjson_val* v = o[key];
    if (v == nullptr) return;
    if (yyjson_is_num(v)) {
        out = {number(v), number(v)};
    } else if (yyjson_arr_size(v) == 2 && yyjson_is_num(yyjson_arr_get(v, 0)) && yyjson_is_num(yyjson_arr_get(v, 1))) {
        out = {number(yyjson_arr_get(v, 0)), number(yyjson_arr_get(v, 1))};
    } else {
        o.fail(key, "must be a number or [min, max]");
    }
    validate(out);
}

// A list of [t, value].
template <class F>
void pairs(const Object& o, const char* key, F&& f) {
    yyjson_val* v = yyjson_is_null(o[key]) ? nullptr : o[key];
    if (v == nullptr) return;
    if (!yyjson_is_arr(v)) o.fail(key, "must be an array of [t, value] pairs");
    each(v, [&](yyjson_val* k) {
        if (yyjson_arr_size(k) != 2) o.fail(key, "entries must be [t, value]");
        if (!yyjson_is_num(yyjson_arr_get(k, 0))) refuse("'", key, " t' must be a number");
        f(number(yyjson_arr_get(k, 0)), yyjson_arr_get(k, 1));
    });
}

// What Jackson's asDouble / asInt / asBoolean give a member of any type.
double loose_number(yyjson_val* v, double fallback) { return yyjson_is_num(v) ? yyjson_get_num(v) : fallback; }
bool loose_flag(yyjson_val* v, bool fallback) {
    if (yyjson_is_num(v)) return yyjson_get_num(v) != 0;
    if (yyjson_is_str(v)) return str(v) == "true" || (str(v) != "false" && fallback);
    return yyjson_is_bool(v) ? yyjson_get_bool(v) : fallback;
}

Effect effect_of(yyjson_val* v, const GraphFile& graph_file) {
    Effect e;
    e.name = as_text(yyjson_obj_get(v, "name"), "");
    const Object o(v, e.name);
    range(o, "lifetime", e.lifetime);
    e.rate = o.num("rate", e.rate);
    if (yyjson_val* shape = o["shape"]; shape != nullptr) {
        const Object s(shape, e.name + ": shape");
        e.shape = s.pick<Shape>(as_text(s["type"], "point"));
        e.half = s.numbers<3>("half").value_or(e.half);
        e.radius = static_cast<float>(loose_number(s["radius"], 0));
    }
    range(o, "speed", e.speed);
    e.direction = o.numbers<3>("direction").value_or(e.direction);
    e.spread = o.num("spread", e.spread);
    e.gravity = o.numbers<3>("gravity").value_or(e.gravity);
    e.drag = o.num("drag", e.drag);
    e.wind = o.num("wind", e.wind);
    range(o, "startSize", e.start_size);
    range(o, "endSize", e.end_size);
    pairs(o, "sizeKeys", [&](float t, yyjson_val* value) {
        if (!yyjson_is_num(value)) refuse("'sizeKeys scale' must be a number");
        e.size_keys.push_back({t, number(value)});
    });
    const auto color = [&](yyjson_val* c) { return parse_color(as_text(c, "null")); };
    if (o["colorStart"] != nullptr) e.color_start = color(o["colorStart"]);
    e.color_end = o["colorEnd"] != nullptr ? color(o["colorEnd"]) : e.color_start;
    pairs(o, "colorKeys", [&](float t, yyjson_val* value) { e.color_keys.push_back({t, color(value)}); });
    e.color_jitter = o.num("colorJitter", e.color_jitter);
    e.fade_in = o.num("fadeIn", e.fade_in);
    e.fade_out = o.num("fadeOut", e.fade_out);
    e.additive = o.num("additive", e.additive);
    e.emissive = loose_flag(o["emissive"], e.emissive);
    e.softness = o.num("softness", e.softness);
    if (o["orientation"] != nullptr) e.orientation = o.pick<Orientation>(as_text(o["orientation"], ""));
    e.stretch = o.num("stretch", e.stretch);
    range(o, "rotation", e.rotation);
    range(o, "spin", e.spin);
    const std::string sprite = as_text(o["sprite"], "");
    if (lower(sprite) == "atlas") {
        refuse(e.name, ": atlas sprites were removed; list the sprite's own images in \"textures\" (sprite \"texture\")");
    }
    if (yyjson_val* textures = o["textures"]; textures != nullptr) {
        if (!yyjson_is_arr(textures)) o.fail("textures", "must be an array of names");
        each(textures, [&](yyjson_val* t) {
            if (!yyjson_is_str(t)) o.fail("textures", "entries must be strings");
            e.textures.push_back(str(t));
        });
    }
    // Writers before #97 put a "frames" block on every effect.
    yyjson_val* animate = o["animate"] != nullptr ? o["animate"] : yyjson_obj_get(o["frames"], "animate");
    e.animate = loose_flag(animate, false);
    if (o["sprite"] != nullptr) e.sprite = o.pick<Sprite>(sprite);
    if (yyjson_val* c = o["collision"]; yyjson_is_obj(c)) {
        e.bounce = static_cast<float>(loose_number(yyjson_obj_get(c, "bounce"), static_cast<double>(e.bounce)));
        e.friction = static_cast<float>(loose_number(yyjson_obj_get(c, "friction"), static_cast<double>(e.friction)));
        e.collides = loose_flag(yyjson_obj_get(c, "enabled"), true);
    }
    if (yyjson_val* subs = o["subEmitters"]; subs != nullptr) {
        if (!yyjson_is_arr(subs)) o.fail("subEmitters", "must be an array");
        each(subs, [&](yyjson_val* s) {
            SubEmitter sub;
            sub.effect = as_text(yyjson_obj_get(s, "effect"), "");
            if (blank(sub.effect)) refuse("sub-emitter needs an 'effect' name");
            sub.trigger = o.pick<Trigger>(as_text(yyjson_obj_get(s, "trigger"), "death"));
            sub.count = integer_of(loose_number(yyjson_obj_get(s, "count"), 1));
            sub.rate = static_cast<float>(loose_number(yyjson_obj_get(s, "rate"), 0));
            sub.inherit = static_cast<float>(loose_number(yyjson_obj_get(s, "inherit"), 0));
            validate(sub);
            e.sub_emitters.push_back(std::move(sub));
        });
    }
    if (o["maxLive"] != nullptr) e.max_live = integer_of(loose_number(o["maxLive"], 0));
    if (o["priority"] != nullptr) e.priority = o.pick<Priority>(as_text(o["priority"], ""));
    e.lod_distance = o.num("lodDistance", e.lod_distance);
    if (o["simulation"] != nullptr) e.simulation = o.pick<Simulation>(as_text(o["simulation"], ""));
    if (yyjson_val* graph = o["graph"]; graph != nullptr) {
        try {
            e.graph = yyjson_is_str(graph) && graph_file ? graph_file(e.name, str(graph)) : parse_graph(graph);
        } catch (const format_error& error) {
            refuse(e.name, ": ", error.what());
        }
    }
    return e;
}

// ---- systems ------------------------------------------------------------------------------------

std::vector<Sound> sounds_of(yyjson_val* root) {
    std::vector<Sound> out;
    each(list(root, "sounds"), [&](yyjson_val* v) {
        const Object o(v, cat("sounds[", out.size(), "]"));
        Sound s;
        s.event = o.text("event");
        s.file = o.maybe("file");
        s.checksum = o.maybe("checksum");
        if (s.file && !s.checksum) s.checksum = "";
        s.resource = o.maybe("resource");
        s.volume = o.num("volume", s.volume);
        s.pitch_min = o.num("pitchMin", s.pitch_min);
        s.pitch_max = std::max(o.num("pitchMax", s.pitch_max), s.pitch_min);
        s.variation = o.flag("variation", s.variation);
        out.push_back(checked(o.at(), std::move(s)));
    });
    return out;
}

Emitter emitter_of(yyjson_val* v, const std::set<std::string>& effects) {
    Object o(v, "emitter");
    Emitter e;
    e.name = o.text("name");
    o.place("emitter '" + e.name + "'");
    e.effect = o.text("effect");
    if (!effects.contains(e.effect)) {
        refuse(o.at(), " plays effect '", e.effect, "', which is not in 'effects'");
    }
    e.offset = o.numbers<3>("offset").value_or(e.offset);
    e.delay = o.num("delay", e.delay);
    if (yyjson_val* d = o["duration"]; d != nullptr) {
        if (yyjson_is_num(d)) {
            e.duration = number(d);
        } else if (!yyjson_is_str(d) || lower(str(d)) != "forever") {
            o.fail("duration", "must be a number or \"forever\"");
        }
    }
    e.loops = o.integer("loops", e.loops);
    e.interval = o.num("interval", e.interval);
    e.burst = o.integer("burst", e.burst);
    e.rate_scale = o.num("rateScale", e.rate_scale);
    e.size_scale = o.num("sizeScale", e.size_scale);
    e.speed_scale = o.num("speedScale", e.speed_scale);
    e.tint = o.color("tint", e.tint);
    e.direction = o.numbers<3>("direction");
    return checked(o.at(), std::move(e));
}

Parameter parameter_of_json(yyjson_val* v) {
    Object o(v, "parameter");
    Parameter p;
    p.name = o.text("name");
    o.place("parameter '" + p.name + "'");
    p.type = o.name<ParameterType>("type");
    if (p.type == ParameterType::scalar) {
        if (yyjson_val* d = o["default"]; d != nullptr) {
            if (!yyjson_is_num(d)) refuse(o.at(), ": a float default must be a number");
            p.value[0] = number(d);
        }
    } else if (p.type == ParameterType::vector) {
        const auto xyz = o.numbers<3>("default").value_or(std::array<float, 3>{});
        std::copy(xyz.begin(), xyz.end(), p.value.begin());
    } else {
        p.value = o.numbers<4>("default").value_or(std::array<float, 4>{1.F, 1.F, 1.F, 1.F});
    }
    return checked(o.at(), std::move(p));
}

Binding binding_of(yyjson_val* v) {
    Object o(v, "binding");
    Binding b;
    b.parameter = o.text("parameter");
    o.place("binding of '" + b.parameter + "'");
    b.target = o.name<Target>("target");
    b.emitter = o.maybe("emitter");
    b.scale = o.num("scale", b.scale);
    b.bias = o.num("bias", b.bias);
    return checked(o.at(), std::move(b));
}

EventHandler handler_of(yyjson_val* v) {
    Object o(v, "event");
    EventHandler h;
    h.source = o.text("source");
    o.place("event on '" + h.source + "'");
    h.trigger = o.name<EventTrigger>("trigger");
    h.spawn_into = o.given("spawnInto");
    h.count = o.integer("count", h.count);
    h.inherit = o.num("inherit", h.inherit);
    h.chance = o.num("chance", h.chance);
    h.forward = o.given("forward");
    h.sound = o.given("sound");
    return checked(o.at(), std::move(h));
}

Light light_of(yyjson_val* v) {
    const Object o(v, "light");
    Light l;
    if (yyjson_val* keys = o["keys"]; keys != nullptr) {
        if (!yyjson_is_arr(keys)) o.fail("keys", "must be an array of [seconds, value]");
        each(keys, [&](yyjson_val* k) {
            if (yyjson_arr_size(k) != 2 || !yyjson_is_num(yyjson_arr_get(k, 0)) || !yyjson_is_num(yyjson_arr_get(k, 1))) {
                refuse("light: every key must be [seconds, value]");
            }
            l.keys.push_back({number(yyjson_arr_get(k, 0)), number(yyjson_arr_get(k, 1))});
        });
    }
    l.offset = o.numbers<3>("offset").value_or(l.offset);
    l.color = o.color("color", l.color);
    l.intensity = o.num("intensity", l.intensity);
    l.radius = o.num("radius", l.radius);
    l.loop_keys = o.flag("loopKeys", l.loop_keys);
    l.flicker = o.num("flicker", l.flicker);
    l.flicker_hz = o.num("flickerHz", l.flicker_hz);
    return checked(o.at(), std::move(l));
}

Cue cue_of(yyjson_val* v) {
    Object o(v, "cue");
    Cue c;
    c.sound = o.text("sound");
    o.place("cue '" + c.sound + "'");
    c.trigger = o.name<CueTrigger>("trigger");
    c.emitter = o.maybe("emitter");
    c.volume = o.num("volume", c.volume);
    return checked(o.at(), std::move(c));
}

// ---- writing ------------------------------------------------------------------------------------

using Writer = jackson::Writer;

template <class Values>
void array(Writer& w, const char* key, const Values& values) {
    w.key(key);
    w.begin_array();
    for (const float v : values) w.number(v);
    w.end_array();
}

void put(Writer& w, const char* key, const Range& r) { array(w, key, std::array<float, 2>{r.min, r.max}); }

void put(Writer& w, const char* key, const std::optional<std::string>& s) {
    w.key(key);
    if (s) w.string(*s); else w.null();
}

void write_graph(Writer& w, const Graph& g) {
    w.begin_object();
    w.field("format", "openmason.fxgraph");
    w.field_int("version", g.version);
    w.key("attributes");
    w.begin_array();
    for (const Attribute& a : g.attributes) {
        w.begin_object();
        w.field("name", a.name);
        w.field("type", name_of(a.type));
        array(w, "default", a.initial);
        w.end_object();
    }
    w.end_array();
    w.key("stages");
    w.begin_array();
    for (const StageStack& s : g.stages) {
        w.begin_object();
        w.field("stage", name_of(s.stage));
        w.key("modules");
        w.begin_array();
        for (const Module& m : s.modules) {
            w.begin_object();
            w.field("name", m.name);
            if (m.builtin) {
                w.field("builtin", *m.builtin);
                w.end_object();
                continue;
            }
            w.key("nodes");
            w.begin_array();
            for (const Node& n : m.nodes) {
                w.begin_object();
                w.field("id", n.id);
                w.field("op", name_of(n.op));
                if (!n.inputs.empty()) {
                    w.key("in");
                    w.begin_array();
                    for (const std::string& i : n.inputs) w.string(i);
                    w.end_array();
                }
                if (!n.values.empty()) array(w, "values", n.values);
                if (n.attribute) w.field("attribute", *n.attribute);
                w.end_object();
            }
            w.end_array();
            w.end_object();
        }
        w.end_array();
        w.end_object();
    }
    w.end_array();
    w.end_object();
}

// `graph_path` null: the graph goes into the effect.
void write_effect(Writer& w, const Effect& e, const std::string* graph_path) {
    w.begin_object();
    w.field("name", e.name);
    put(w, "lifetime", e.lifetime);
    w.field_float("rate", e.rate);
    w.key("shape");
    w.begin_object();
    w.field("type", name_of(e.shape));
    w.field_float("radius", e.radius);
    array(w, "half", e.half);
    w.end_object();
    put(w, "speed", e.speed);
    array(w, "direction", e.direction);
    w.field_float("spread", e.spread);
    array(w, "gravity", e.gravity);
    w.field_float("drag", e.drag);
    w.field_float("wind", e.wind);
    put(w, "startSize", e.start_size);
    put(w, "endSize", e.end_size);
    w.key("sizeKeys");
    w.begin_array();
    for (const SizeKey& k : e.size_keys) {
        w.begin_array();
        w.number(k.t);
        w.number(k.scale);
        w.end_array();
    }
    w.end_array();
    w.field("colorStart", format_color(e.color_start));
    w.field("colorEnd", format_color(e.color_end));
    w.key("colorKeys");
    w.begin_array();
    for (const ColorKey& k : e.color_keys) {
        w.begin_array();
        w.number(k.t);
        w.string(format_color(k.rgba));
        w.end_array();
    }
    w.end_array();
    w.field_float("colorJitter", e.color_jitter);
    w.field_float("fadeIn", e.fade_in);
    w.field_float("fadeOut", e.fade_out);
    w.field_float("additive", e.additive);
    w.field_bool("emissive", e.emissive);
    w.field_float("softness", e.softness);
    w.field("orientation", name_of(e.orientation));
    w.field_float("stretch", e.stretch);
    put(w, "rotation", e.rotation);
    put(w, "spin", e.spin);
    w.field("sprite", name_of(e.sprite));
    w.key("textures");
    w.begin_array();
    for (const std::string& t : e.textures) w.string(t);
    w.end_array();
    w.field_bool("animate", e.animate);
    w.key("collision");
    w.begin_object();
    w.field_bool("enabled", e.collides);
    w.field_float("bounce", e.bounce);
    w.field_float("friction", e.friction);
    w.end_object();
    w.key("subEmitters");
    w.begin_array();
    for (const SubEmitter& s : e.sub_emitters) {
        w.begin_object();
        w.field("effect", s.effect);
        w.field("trigger", name_of(s.trigger));
        w.field_int("count", s.count);
        w.field_float("rate", s.rate);
        w.field_float("inherit", s.inherit);
        w.end_object();
    }
    w.end_array();
    w.field_int("maxLive", e.max_live);
    w.field("priority", name_of(e.priority));
    w.field_float("lodDistance", e.lod_distance);
    if (e.simulation != Simulation::cpu) w.field("simulation", name_of(e.simulation));  // files from before it stay as they are
    if (e.graph && graph_path != nullptr) {
        w.field("graph", *graph_path);
    } else if (e.graph) {
        w.key("graph");
        write_graph(w, *e.graph);
    }
    w.end_object();
}

void write_emitter(Writer& w, const Emitter& e) {
    w.begin_object();
    w.field("name", e.name);
    w.field("effect", e.effect);
    array(w, "offset", e.offset);
    w.field_float("delay", e.delay);
    if (e.duration == kForever) w.field("duration", "forever"); else w.field_float("duration", e.duration);
    w.field_int("loops", e.loops);
    w.field_float("interval", e.interval);
    w.field_int("burst", e.burst);
    w.field_float("rateScale", e.rate_scale);
    w.field_float("sizeScale", e.size_scale);
    w.field_float("speedScale", e.speed_scale);
    w.field("tint", format_color(e.tint));
    if (e.direction) {
        array(w, "direction", *e.direction);
    } else {
        w.key("direction");
        w.null();
    }
    w.end_object();
}

template <class List, class F>
void objects(Writer& w, const char* key, const List& values, F&& body) {
    w.key(key);
    w.begin_array();
    for (const auto& v : values) {
        w.begin_object();
        body(v);
        w.end_object();
    }
    w.end_array();
}

}  // namespace

// ---- colours ------------------------------------------------------------------------------------

std::uint32_t parse_color(std::string_view text) {
    const std::string_view s = text.starts_with('#') ? text.substr(1) : text;
    if (s.size() != 6 && s.size() != 8) refuse("colour must be #RRGGBB or #RRGGBBAA: '", std::string(text), "'");
    std::uint32_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) refuse("colour must be hex: '", std::string(text), "'");
    return s.size() == 6 ? (v << 8U) | 0xFFU : v;
}

std::string format_color(std::uint32_t rgba) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = "#";
    for (int shift = 28; shift >= 0; shift -= 4) out += kHex[(rgba >> static_cast<unsigned>(shift)) & 0xFU];
    return out;
}

// ---- graphs and effects --------------------------------------------------------------------------

namespace detail {

Graph parse_graph(yyjson_val* root) {
    if (!yyjson_is_obj(root)) throw format_error("FX graph must be a JSON object");
    const std::string format = as_text(yyjson_obj_get(root, "format"), "openmason.fxgraph");
    if (format != "openmason.fxgraph") throw format_error("not an FX graph: format '" + format + "'");
    try {
        return graph_of(root);
    } catch (const std::invalid_argument& e) {
        throw format_error(std::string("invalid FX graph: ") + e.what());
    }
}

std::vector<Effect> parse_effects(yyjson_val* list, const GraphFile& graph_file, const KnownEffect& known,
                                  const EffectCheck& check) {
    std::vector<Effect> out;
    std::map<std::string, std::size_t> index;
    each(list, [&](yyjson_val* v) {
        const std::string name = yyjson_is_obj(v) ? as_text(yyjson_obj_get(v, "name"), "") : "";
        if (blank(name)) throw format_error(cat("bad particle effect #", out.size(), ": effect needs a name"));
        if (!index.emplace(name, out.size()).second) throw format_error("particle effect '" + name + "' is defined twice");
        out.emplace_back().name = name;
    });
    std::size_t at = 0;
    each(list, [&](yyjson_val* v) {
        Effect& e = out[at++];
        const std::string name = e.name;
        try {
            e = effect_of(v, graph_file);
            validate(e);
            if (check) check(e);
        } catch (const std::invalid_argument& error) {
            throw format_error("bad particle effect '" + name + "': " + error.what());
        }
    });
    // What an effect spawns is there, and never the effect itself again.
    std::vector<int> state(out.size(), 0);  // 1 = on the way, 2 = done
    std::vector<std::string> chain;
    const std::function<void(std::size_t)> visit = [&](std::size_t i) {
        if (state[i] == 2) return;
        chain.push_back(out[i].name);
        if (state[i] == 1) {
            std::string path;
            for (const std::string& n : chain) path += (path.empty() ? "" : " -> ") + n;
            refuse("sub-emitter cycle: ", path);
        }
        state[i] = 1;
        for (const SubEmitter& s : out[i].sub_emitters) {
            if (const auto to = index.find(s.effect); to != index.end()) {
                visit(to->second);
            } else if (!known || !known(s.effect)) {
                refuse("sub-emitter effect '", s.effect, "' is not defined");
            }
        }
        chain.pop_back();
        state[i] = 2;
    };
    for (std::size_t i = 0; i < out.size(); i++) {
        try {
            visit(i);
        } catch (const std::invalid_argument& error) {
            throw format_error("bad particle effect '" + out[i].name + "': " + error.what());
        }
    }
    return out;
}

SystemParts parse_system(const std::string& id, yyjson_val* root, const GraphFile& graph_file, const EffectCheck& check) {
    SystemParts out;
    out.system.name = id;
    out.system.sounds = sounds_of(root);
    std::set<std::string> sprites;
    each(list(root, "sprites"), [&](yyjson_val* v) {
        const Object o(v, cat("sprites[", out.sprites.size(), "]"));
        out.sprites.emplace_back(o.text("name"), o.text("file"));
        const auto& [name, file] = out.sprites.back();
        if (!file.starts_with(kTextures)) refuse("sprite '", name, "': file '", file, "' must be under ", kTextures);
        if (!sprites.insert(name).second) refuse("sprite '", name, "' is listed twice");
    });
    yyjson_val* effects = get(root, "effects");
    if (!yyjson_is_arr(effects)) refuse("'effects' must be an array");
    out.effects = parse_effects(effects, graph_file, {}, check);
    std::set<std::string> names;
    for (const Effect& e : out.effects) names.insert(e.name);
    each(list(root, "emitters"), [&](yyjson_val* v) { out.system.emitters.push_back(emitter_of(v, names)); });
    each(list(root, "parameters"), [&](yyjson_val* v) { out.system.parameters.push_back(parameter_of_json(v)); });
    each(list(root, "bindings"), [&](yyjson_val* v) { out.system.bindings.push_back(binding_of(v)); });
    each(list(root, "events"), [&](yyjson_val* v) { out.system.handlers.push_back(handler_of(v)); });
    if (yyjson_val* light = get(root, "light"); light != nullptr) out.system.light = light_of(light);
    each(list(root, "cues"), [&](yyjson_val* v) { out.system.cues.push_back(cue_of(v)); });
    validate(out.system);
    return out;
}

std::string system_text(const Document& d, const std::map<std::string, std::string>& graph_paths,
                        const std::vector<std::pair<std::string, std::string>>* sprite_files) {
    const System& s = d.system;
    Writer w(false, 4096);
    w.begin_object();
    w.key("effects");
    w.begin_array();
    for (const Effect& e : d.effects) {
        const auto path = graph_paths.find(e.name);
        write_effect(w, e, path != graph_paths.end() ? &path->second : nullptr);
    }
    w.end_array();
    w.key("emitters");
    w.begin_array();
    for (const Emitter& e : s.emitters) write_emitter(w, e);
    w.end_array();
    objects(w, "parameters", s.parameters, [&](const Parameter& p) {
        w.field("name", p.name);
        w.field("type", name_of(p.type));
        if (p.type == ParameterType::scalar) {
            w.field_float("default", p.value[0]);
        } else {
            array(w, "default", std::span(p.value).first(p.type == ParameterType::vector ? 3 : 4));
        }
    });
    objects(w, "bindings", s.bindings, [&](const Binding& b) {
        w.field("parameter", b.parameter);
        w.field("target", name_of(b.target));
        put(w, "emitter", b.emitter);
        w.field_float("scale", b.scale);
        w.field_float("bias", b.bias);
    });
    objects(w, "events", s.handlers, [&](const EventHandler& h) {
        w.field("trigger", name_of(h.trigger));
        w.field("source", h.source);
        put(w, "spawnInto", h.spawn_into);
        w.field_int("count", h.count);
        w.field_float("inherit", h.inherit);
        w.field_float("chance", h.chance);
        put(w, "forward", h.forward);
        put(w, "sound", h.sound);
    });
    w.key("light");
    if (!s.light) {
        w.null();
    } else {
        w.begin_object();
        w.field("color", format_color(s.light->color));
        w.field_float("intensity", s.light->intensity);
        w.field_float("radius", s.light->radius);
        w.key("keys");
        w.begin_array();
        for (const LightKey& k : s.light->keys) {
            w.begin_array();
            w.number(k.time);
            w.number(k.value);
            w.end_array();
        }
        w.end_array();
        w.field_bool("loopKeys", s.light->loop_keys);
        w.field_float("flicker", s.light->flicker);
        w.field_float("flickerHz", s.light->flicker_hz);
        array(w, "offset", s.light->offset);
        w.end_object();
    }
    objects(w, "sounds", s.sounds, [&](const Sound& v) {
        w.field("event", v.event);
        if (v.embedded()) {
            w.field("file", *v.file);
            w.field("checksum", sha256(d.sounds.at(*v.file)));
        } else {
            w.field("resource", v.resource.value_or(""));
        }
        w.field_float("volume", v.volume);
        w.field_float("pitchMin", v.pitch_min);
        w.field_float("pitchMax", v.pitch_max);
        w.field_bool("variation", v.variation);
    });
    objects(w, "cues", s.cues, [&](const Cue& c) {
        w.field("trigger", name_of(c.trigger));
        put(w, "emitter", c.emitter);
        w.field("sound", c.sound);
        w.field_float("volume", c.volume);
    });
    if (sprite_files != nullptr) {
        objects(w, "sprites", *sprite_files, [&](const auto& sprite) {
            w.field("name", sprite.first);
            w.field("file", sprite.second);
        });
    }
    w.end_object();
    return w.take();
}

}  // namespace detail

std::vector<Effect> read_effects(std::string_view text, const KnownEffect& known, const EffectCheck& check) {
    const json::DocPtr doc = parse_library(text);
    yyjson_val* root = yyjson_doc_get_root(doc.get());
    const std::string format = as_text(yyjson_obj_get(root, "format"), "openmason.particles");
    if (format != "openmason.particles") throw format_error("not a particle library: format '" + format + "'");
    const std::int32_t version = integer_of(loose_number(yyjson_obj_get(root, "version"), 1));
    if (version > 1) throw format_error(cat("particle library version ", version, " is newer than supported 1"));
    yyjson_val* effects = yyjson_obj_get(root, "effects");
    if (!yyjson_is_arr(effects)) throw format_error("particle library has no 'effects' array");
    return parse_effects(effects, {}, known, check);
}

std::string write_effects(const std::vector<Effect>& effects) {
    Writer w(false, 4096);
    w.begin_object();
    w.field("format", "openmason.particles");
    w.field_int("version", 1);
    w.key("effects");
    w.begin_array();
    for (const Effect& e : effects) write_effect(w, e, nullptr);
    w.end_array();
    w.end_object();
    return w.take();
}

std::string write_effect(const Effect& effect) {
    Writer w(false, 2048);
    write_effect(w, effect, nullptr);
    return w.take();
}

Graph read_graph(std::string_view text) {
    const json::DocPtr doc = parse(text, "FX graph");
    return parse_graph(yyjson_doc_get_root(doc.get()));
}

std::string write_graph(const Graph& graph) {
    Writer w(false, 2048);
    write_graph(w, graph);
    return w.take();
}

}  // namespace cenda::omformat::omfx
