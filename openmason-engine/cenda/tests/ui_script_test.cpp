// Scripts against the Java runtime: fixtures/ui/script/trace.bin (recorded from it) holds documents with random
// scripts and graphs, random things that happened to them, and everything a host could see after each. Another trace
// can be given as an argument. Then what a trace cannot show: deadlines, limits, closing from inside a script.
#include "script.hpp"
#include "text_edit.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

std::string show(const Value& v) {
    if (v.is_null()) return "null";
    if (const bool* b = v.boolean()) return *b ? "true" : "false";
    if (const double* n = v.number()) return java_text(*n);
    if (const std::string* s = v.string()) return "'" + *s + "'";
    std::string out = v.array() != nullptr ? "[" : "{";
    if (const Array* a = v.array()) for (const Value& x : *a) out += show(x) + ", ";
    if (const Object* o = v.object()) for (const Field& f : *o) out += f.first + ": " + show(f.second) + ", ";
    return out + (v.array() != nullptr ? "]" : "}");
}

const Value& at(const Value& v, std::size_t i) {
    static const Value kNull;
    const Array* a = v.array();
    return a == nullptr || i >= a->size() ? kNull : (*a)[i];
}
const Value& get(const Value& v, std::string_view key) {
    static const Value kNull;
    const Value* f = v.field(key);
    return f == nullptr ? kNull : *f;
}
bool is_empty(const Value& v) { return v.array() != nullptr ? v.array()->empty() : v.object()->empty(); }
std::string str(const Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
double num(const Value& v) { return v.number() == nullptr ? 0 : *v.number(); }
float real(const Value& v) { return static_cast<float>(num(v)); }
int whole(const Value& v) { return static_cast<int>(num(v)); }
Value number(auto n) { return static_cast<double>(n); }
// A list of one: MSVC takes Array{array} for a copy.
Array one(Value v) {
    Array out;
    out.push_back(std::move(v));
    return out;
}
Value encoded(const DataState& s) {
    using enum DataState::Kind;
    return s.kind == kReady ? Value(Object{{"ready", s.value}}) : s.kind == kFailed ? Value(Object{{"failed", s.message}}) : s.kind == kLoading ? "loading" : "missing";
}
std::string_view level(Diagnostic::Severity s) {
    static constexpr std::string_view kNames[] = {"ERROR", "WARNING", "INFO"};
    return kNames[static_cast<std::size_t>(s)];
}

// The first place where `a` is not `b`, with both sides.
std::string difference(const Value& a, const Value& b) {
    const std::size_t n = a.array() != nullptr && b.array() != nullptr ? std::max(a.array()->size(), b.array()->size()) : 0;
    for (std::size_t i = 0; i < n; i++) if (!(at(a, i) == at(b, i))) return "[" + std::to_string(i) + "]" + difference(at(a, i), at(b, i));
    if (const Object* o = b.object(); o != nullptr && a.object() != nullptr) {
        for (const Field& f : *o) if (!(get(a, f.first) == f.second)) return "." + f.first + difference(get(a, f.first), f.second);
    }
    return " is  " + show(a).substr(0, 1500) + "\n    not " + show(b).substr(0, 1500);
}

// A packed trace: "@n" is a string, "#n" an object that came before; an object is an array that starts with nil.
struct Packed {
    Array strings = {}, objects = {};

    Value expand(const Value& v) const {
        if (const std::string* s = v.string()) return s->starts_with('@') ? strings[index(*s)] : s->starts_with('#') ? objects[index(*s)] : v;
        const Array* a = v.array();
        if (a == nullptr) return v;
        if (!a->empty() && a->front().is_null()) {
            Object out;
            for (std::size_t i = 1; i + 1 < a->size(); i += 2) out.emplace_back(str(expand((*a)[i])), expand((*a)[i + 1]));
            return out;
        }
        Array out;
        for (const Value& x : *a) out.push_back(expand(x));
        return out;
    }
    static std::size_t index(const std::string& s) { return static_cast<std::size_t>(std::stoi(s.substr(1))); }
};

Size measure(const Element& e, float, MeasureMode, float, MeasureMode, float scale) {
    return {static_cast<float>(utf16(e.text("text")).size()) * 8.0f * scale, 16.0f * scale};
}

// Half-em cells, one per cluster.
TextLine text_line(const Element& e) {
    const float scale = e.owner.metrics().scale(), font = e.computed.length("font-size").px(scale, 18 * scale);
    return {[cell = font * 0.5f](std::u16string_view s) { return static_cast<float>(count_clusters(s)) * cell; }, font * 1.25f, font};
}

// The host the generator ran, one document in it, and what it did to them.
struct World {
    std::vector<std::shared_ptr<const Document>> docs;
    std::map<const Document*, Value> graphs;
    std::map<std::string, std::shared_ptr<const Document>> components;
    struct Root {
        Value decl;
        DataState state;
        bool observed = false;
    };
    std::map<std::string, Root> roots;
    Array items;
    Array log;
    std::vector<int> finished;  // of every handler that ran
    std::unique_ptr<Session> session;
    std::unique_ptr<ScriptRuntime> scripts;
    Metrics metrics{300, 400, 1, 1};
    int console_seen = 0, reloads = 0;
    bool open_ = false, closed = false;

    void add(Array entry) { log.emplace_back(std::move(entry)); }

    std::shared_ptr<const Document> document(const Value& v) {
        auto d = read_document(v);
        graphs[d.get()] = get(v, "compiled");
        return d;
    }

    // --- Its data and actions ---
    void set(const std::string& name, DataState next) {
        Root& r = roots.at(name);
        if (next == r.state) return;
        r.state = std::move(next);
        if (r.observed) session->scope->changed(one(Object{{"root", name}, {"state", encoded(r.state)}}));
    }
    void fill(int n) {
        Array next;
        for (int i = 0; i < n; i++) next.push_back(Object{{"id", "s" + std::to_string(i * 7 % 11)}, {"name", "item" + std::to_string(i)}});
        const ListChanges changes = *diff_lists(items, next, "id");
        items = next;
        Root& r = roots.at("inv");
        const bool was_ready = r.state.is_ready();
        if (changes.empty() && was_ready) return;
        r.state = DataState::ready(items);
        if (!r.observed) return;
        Array list;
        for (const ListChange& c : changes) {
            using enum ListChange::Kind;
            list.push_back(c.kind == kInsert ? Array{"insert", c.index, c.item} : c.kind == kRemove ? Array{"remove", c.index}
                : c.kind == kUpdate ? Array{"update", c.index, c.item} : Array{"move", c.index, c.to});
        }
        session->scope->changed(one(was_ready ? Object{{"root", "inv"}, {"changes", std::move(list)}} : Object{{"root", "inv"}, {"state", encoded(r.state)}}));
    }
    static Value action(const std::string& id) {
        const auto spec = [](const char* contract, const char* reentrancy, bool cancellable) {
            return Object{{"contract", contract}, {"since", 1}, {"params", Object{{"fields", Object{{"mode", "string?"}, {"with", "any"}, {"n", "int?"}, {"f", "any"}}}}},
                          {"result", "any"}, {"reentrancy", reentrancy}, {"cancellable", cancellable}};
        };
        if (id == "t:net.ping") return spec("t:net", "reject", false);
        if (id == "t:net.par") return spec("t:net", "parallel", true);
        if (id == "t:net.sup") return spec("t:net", "cancel", true);
        if (id == "t:net.now" || id == "t:net.any" || id.starts_with("stonebreak:")) return spec("t:net", "parallel", false);
        return id == "t:secret.act" ? Value(spec("t:secret", "parallel", false)) : Value();
    }
    Value start(const Value& call) {
        const std::size_t n = finished.size();
        const Value& args = get(call, "args");
        add({"start", number(n), get(call, "action"), args, get(call, "element"), get(call, "origin"), get(call, "generation")});
        const std::string mode = str(get(args, "mode"));
        finished.push_back(true);
        const int count = whole(get(args, "n"));
        if (mode == "now") return Object{{"ok", get(args, "with")}};
        if (mode == "fail") return Object{{"failed", "java.lang.IllegalArgumentException: refused"}, {"message", "refused"}};
        if (mode == "throw") return Object{{"threw", "java.lang.IllegalStateException: thrown"}, {"message", "thrown"}};
        if (mode == "set") set("session", DataState::ready(Object{{"online", count % 2 == 0}, {"count", count}, {"list", Array()}}));
        else if (mode == "fill") fill(count);
        else if (mode == "close" && open_) scripts->close();
        else if (mode == "reload" && open_ && reloads++ < 2) scripts->reload();
        else if (mode == "epoch") session->scope->advance_epoch("moved");
        else if (mode != "reload" && mode != "close") finished.back() = false;
        return finished[n] ? Value(Object{{"ok", Value()}}) : Value();
    }

    DataHost data_host() {
        DataHost h;
        h.root = [this](const std::string& name) { const auto it = roots.find(name); return it == roots.end() ? Value() : it->second.decl; };
        h.state = [this](const std::string& name, bool observe) {
            roots.at(name).observed |= observe;
            return encoded(roots.at(name).state);
        };
        h.unobserve = [this](const std::string& name) { roots.at(name).observed = false; };
        h.validate = [](const Value&) { return Value(); };
        h.action = action;
        h.start = [this](const Value& call) { return start(call); };
        h.cancel = [this](std::int64_t token) {
            add({"cancelled", number(token - 1)});
            return Value(Array());
        };
        return h;
    }

    ScriptHost script_host() {
        ScriptHost h;
        h.script = [](const std::string& id) {
            return id == "t:lib/shared" ? std::optional<std::string>("return { twice = function(x) return x * 2 end, who = ui.key }") : std::nullopt;
        };
        h.graphs = [this](const Document& d) { return graphs.at(&d); };
        h.play_sound = [this](const std::string& id, const Value& options) { add({"sound", id, options}); };
        h.navigate = [this](const std::string& target, const Value& arguments) {
            add({"navigate", target, arguments});
            return target != "nowhere";
        };
        h.request_close = [this] { add(one("close")); };
        return h;
    }

    void open(const Value& widgets, const Value& c) {
        for (const Value& d : *get(c, "docs").array()) docs.push_back(document(d));
        components["t:ui/counter"] = document(get(c, "counter"));
        components["t:ui/card"] = document(get(c, "card"));
        const Object session_type{{"fields", Object{{"online", "bool"}, {"count", "int"}, {"list", Object{{"item", "any"}}}}}};
        roots["session"] = {Object{{"type", session_type}, {"contract", "t:session"}}, DataState::ready(Object{{"online", false}, {"count", 1}, {"list", Array{"x", "y"}}})};
        roots["settings"] = {Object{{"type", Object{{"fields", Object{{"volume", "any"}}}}}, {"contract", "t:settings"}, {"commit", "t:settings.apply"}}, DataState::ready(Object{{"volume", 5}})};
        roots["inv"] = {Object{{"type", Object{{"item", Object{{"fields", Object{{"id", "string"}, {"name", "string"}}}}}, {"identity", "id"}}}, {"contract", "t:inv"}}, DataState::ready(Array())};
        roots["secret"] = {Object{{"type", "any"}, {"contract", "t:secret"}}, DataState::ready(1)};
        fill(3);

        Context context;
        context.widgets = WidgetTable::read(widgets);
        context.component = [this](const std::string& id) { const auto it = components.find(id); return it == components.end() ? nullptr : it->second; };
        context.measure = measure;
        InputHost input;
        input.text_line = text_line;
        session = std::make_unique<Session>(docs.front(), std::move(context), std::move(input));
        session->ui.set_metrics(metrics);
        session->ui.update();
        if (const Element* other = session->ui.find("other")) {
            session->input.events.on(*other, EventType::kDragStart, [](Event& e) { e.start_drag(Object{{"item", 7}, {"from", "other"}}); });
            session->input.events.on(*other, EventType::kDragEnd, [this](Event& e) { add({"dragged", static_cast<int>(e.drag->outcome)}); });
        }

        const Value& o = get(c, "options");
        ScriptOptions options;
        options.deadline_ms = 60'000;
        options.graph_debug = get(o, "debug").is_true();
        options.instruction_budget = static_cast<int64_t>(num(get(o, "budget")));
        scripts = std::make_unique<ScriptRuntime>(*session, script_host(), options);
        scripts->load();
        session->bind(data_host(), std::map<std::string, int, std::less<>>{{"t:session", 1}, {"t:settings", 1}, {"t:inv", 1}, {"t:net", 1}}, scripts->converters());
        scripts->attach();
        scripts->open();
        open_ = true;
        layout();
    }

    void layout() {
        session->layout(metrics);
        scripts->settle();
        if (session->ui.needs_update()) session->ui.update();
    }

    void exec(const Value& op) {
        reloads = 0;
        try {
            run(str(at(op, 0)), op);
        } catch (const std::exception& e) {
            add({"threw", e.what()});
        }
    }

    void run(const std::string& name, const Value& op) {
        Input& in = session->input;
        const float x = real(at(op, 1)), y = real(at(op, 2));
        const int first = whole(at(op, 1)), second = whole(at(op, 2));
        std::optional<bool> took;
        if (name == "frame") {
            in.tick(num(at(op, 1)));
            session->advance(num(at(op, 1)));
            scripts->update(num(at(op, 1)));
            layout();
        } else if (name == "layout") {
            layout();
        } else if (name == "metrics") {
            metrics = {x, y, real(at(op, 3)), 1};
            layout();
        } else if (name == "move") {
            took = in.pointer_move(x, y);
        } else if (name == "leave") {
            in.pointer_leave();
        } else if (name == "down") {
            took = in.pointer_down(x, y, whole(at(op, 3)), whole(at(op, 4)));
        } else if (name == "up") {
            took = in.pointer_up(x, y, whole(at(op, 3)), whole(at(op, 4)));
        } else if (name == "wheel") {
            took = in.wheel(x, y, real(at(op, 3)), real(at(op, 4)), 0);
        } else if (name == "key") {
            took = in.key_down(first, second, false);
        } else if (name == "keyup") {
            took = in.key_up(first, second);
        } else if (name == "text") {
            took = in.text(str(at(op, 1)));
        } else if (name == "pad") {
            took = in.gamepad(first, at(op, 2).is_true());
        } else if (name == "focus") {
            if (Element* e = session->ui.find(str(at(op, 1)))) in.focus.focus(*e, Device::kProgram);
        } else if (name == "session") {
            set("session", DataState::ready(at(op, 1)));
        } else if (name == "sessionstate") {
            set("session", str(at(op, 1)) == "failed" ? DataState::failed("no session") : DataState::read(at(op, 1)));
        } else if (name == "settings") {
            set("settings", DataState::ready(at(op, 1)));
        } else if (name == "fill") {
            fill(first);
        } else if (name == "complete") {
            const auto n = static_cast<std::size_t>(first);
            if (n >= finished.size() || std::exchange(finished[n], true)) return;
            session->scope->complete(first + 1, at(op, 2).is_true() ? Object{{"ok", at(op, 3)}}
                : Object{{"failed", "java.lang.IllegalStateException: server down"}, {"message", "server down"}});
        } else if (name == "epoch") {
            session->scope->advance_epoch("left");
        } else if (name == "reload") {
            session->reload(docs[static_cast<std::size_t>(first)]);
            scripts->reload();
            layout();
        } else if (name == "rescript") {
            scripts->reload();
        } else if (name == "reduced") {
            session->ui.set_reduced_motion(at(op, 1).is_true());
        } else if (name == "scroll") {
            if (Element* e = session->ui.find(str(at(op, 1)))) e->scroll_to(0, y);
        } else if (name == "game") {
            session->motion.clocks.advance("game", num(at(op, 1)));
        } else if (name == "break") {
            scripts->debugger()->breakpoints.insert(str(at(op, 1)) + "#" + str(at(op, 2)));
        } else if (name == "resume") {
            scripts->debugger()->resume_all();
        } else if (name == "closescripts") {
            scripts->close();
        } else if (name == "close") {
            scripts->close();
            session->close();
            closed = true;
        } else if (name != "open") {
            CHECK(!"known operation");
        }
        if (took) add({"took", *took});
    }

    std::map<std::string, Value> dump() {
        std::map<std::string, Value> out;
        const auto texts = [](std::span<const std::string> from, Array& to) { for (const std::string& s : from) to.emplace_back(s); };
        for (const Element* e : session->ui.elements()) {
            Object props, style;
            for (const auto& [name, p] : e->widget.properties) if (!(e->prop(name) == p.default_value)) props.emplace_back(name, e->prop(name));
            for (const auto& [name, v] : e->computed.values) style.emplace_back(name, v);
            Array classes, states;
            texts(e->classes, classes);
            for (const char* s : {"hover", "active", "focus", "focus-visible", "checked", "invalid", "disabled", "hot"}) if (e->has_state(s)) states.emplace_back(s);
            const Value parts[] = {props, style, classes, states, Array{number(e->rect.x), number(e->rect.y), number(e->rect.width), number(e->rect.height)},
                                   Array{number(e->scroll_x), number(e->scroll_y)}};
            for (std::size_t i = 0; i < std::size(parts); i++) if (!is_empty(parts[i])) out["e" + std::to_string(i) + ":" + e->key] = parts[i];
            if (const auto c = scripts->canvas(e->key)) {
                Array floats, names;
                double sum = 0;
                for (const float f : c->floats) {
                    sum += static_cast<double>(f);
                    if (floats.size() < 60) floats.push_back(number(f));
                }
                floats.push_back(number(c->floats.size()));
                floats.push_back(sum);
                texts(c->strings, names);
                texts(c->textures, names);
                out["canvas:" + e->key] = Array{floats, names};
            }
        }
        std::size_t n = 0;
        std::vector<Diagnostic> findings = session->ui.diagnostics();
        std::ranges::stable_sort(findings, [](const Diagnostic& a, const Diagnostic& b) { return utf16(a.element + " " + a.message) < utf16(b.element + " " + b.message); });
        for (const Diagnostic& d : findings) out["d" + std::to_string(n++)] = Array{level(d.severity), d.code, d.element, d.message};
        n = 0;
        for (const ScriptDiagnostic& d : scripts->diagnostics()) out["s" + std::to_string(n++)] = Array{level(d.severity), name(d.code), d.chunk, d.line, d.element, d.message, d.node};
        Array modules;
        for (const std::string& m : scripts->modules()) modules.emplace_back(m);
        Object sources;
        for (const auto& [id, lua] : scripts->graph_sources()) sources.emplace_back(id, lua);
        out["rt"] = Array{scripts->scripted(), scripts->closed(), number(scripts->pending()), scripts->time(), number(scripts->calls()), modules, sources};
        out["scope"] = closed ? Array{} : Array{number(session->scope->watch_count()), number(session->motion.animator.active()), number(session->motion.animator.channels())};
        if (GraphDebugger* g = scripts->debugger()) {
            Object hits, values;
            Array trace, paused;
            for (const auto& [key, h] : g->hits) hits.emplace_back(key, Array{h.time, number(h.count)});
            for (const auto& [key, v] : g->values) values.emplace_back(key, v);
            for (const std::string& t : g->trace) trace.emplace_back(t);
            for (const auto& [token, p] : g->paused()) paused.push_back(Array{number(token), p.graph, p.node, p.context});
            out["debug"] = Array{hits, values, trace, paused};
        }
        return out;
    }

    Array happened() {
        const auto cancelled = [](const Value& v) { return at(v, 0) == Value("cancelled"); };
        for (auto from = log.begin(); (from = std::find_if(from, log.end(), cancelled)) != log.end();) {
            const auto to = std::find_if_not(from, log.end(), cancelled);
            std::sort(from, to, [](const Value& a, const Value& b) { return num(at(a, 1)) < num(at(b, 1)); });
            from = to;
        }
        Array out = std::exchange(log, {});
        const auto& entries = scripts->console();
        const int fresh = std::min(static_cast<int>(entries.size()), scripts->console_revision() - std::exchange(console_seen, scripts->console_revision()));
        for (auto e = entries.end() - fresh; e != entries.end(); ++e) {
            out.push_back(Array{"say", e->time, e->level == Diagnostic::Severity::kWarning ? "WARN" : level(e->level), e->source, e->message});
        }
        return out;
    }
};

void replay(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(!bytes.empty());
    if (bytes.empty()) return;
    std::size_t cursor = 0;
    const Value file = decode({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, cursor, kDocumentDepth);
    Packed packed;
    for (const Value& s : *at(file, 0).array()) packed.strings.push_back(str(s).starts_with('\x01') ? str(at(file, 2)) + str(s).substr(1) : str(s));
    for (const Value& o : *at(file, 3).array()) packed.objects.push_back(packed.expand(o));
    const Value trace = packed.expand(at(file, 1));
    std::size_t cases = 0, steps = 0;
    for (const Value& c : *get(trace, "cases").array()) {
        World w;
        std::map<std::string, Value> expected;
        std::string history;
        for (const Value& step : *get(c, "steps").array()) {
            steps++;
            const Value& op = at(step, 0);
            history += " " + show(op).substr(0, 200);
            if (str(at(op, 0)) == "open") w.open(get(trace, "widgets"), c);
            else w.exec(op);
            for (const Field& f : *at(step, 2).object()) expected.insert_or_assign(f.first, f.second);
            for (const Value& k : *at(step, 3).array()) expected.erase(str(k));
            const auto now = w.dump();
            const Array log = w.happened();
            const Array& wanted = *at(step, 1).array();
            std::string wrong;
            for (std::size_t i = 0; i < std::max(log.size(), wanted.size()) && wrong.empty(); i++) {
                if (!(at(log, i) == at(at(step, 1), i))) wrong += "\n  log " + std::to_string(i) + difference(at(log, i), at(at(step, 1), i));
            }
            for (const auto& [k, v] : expected) {
                const auto it = now.find(k);
                if (it == now.end() || !(it->second == v)) wrong += "\n  " + k + difference(it == now.end() ? Value() : it->second, v);
            }
            for (const auto& [k, v] : now) if (!expected.contains(k)) wrong += "\n  extra " + k + " " + show(v).substr(0, 1500);
            if (wrong.empty()) continue;
            std::fprintf(stderr, "FAIL case %zu, after:%s%s\n", cases, history.substr(history.size() > 1500 ? history.size() - 1500 : 0).c_str(), wrong.substr(0, 5000).c_str());
            failures++;
            break;
        }
        cases++;
    }
    std::printf("ui_script: %zu cases, %zu steps\n", cases, steps);
}

// --- What the trace does not show ---------------------------------------------------------------------------------------

// Buttons "go" and "other" and a label "out", with `script` as the code-behind.
struct Small {
    std::function<void(ScriptRuntime&)> on_close_request;
    Value graphs;
    std::function<Value()> act = [] { return Value(Object{{"ok", Value()}}); };
    std::unique_ptr<Session> session;
    std::unique_ptr<ScriptRuntime> scripts;

    explicit Small(const std::string& script, ScriptOptions options = {}, Value compiled = Array()) : graphs(std::move(compiled)) {
        const auto button = [](const char* id) { return Object{{"id", id}, {"name", id}, {"type", "Button"}, {"style", Object{{"width", 50}, {"height", 20}}}}; };
        const Value document = Object{{"id", "t:ui/small"}, {"scripts", Object{{"main", script}}}, {"graphs", graphs.array()->empty() ? Array() : one("g")},
            {"document", Object{{"codeBehind", "main"}, {"root", Object{{"id", "root"}, {"type", "Box"}, {"children", Array{button("go"), button("other"),
                Object{{"id", "out"}, {"name", "out"}, {"type", "Label"}}, Object{{"id", "cv"}, {"name", "cv"}, {"type", "Canvas"}}}}}}}},
            {"stateMachines", Object{{"door", Object{{"id", "door"}, {"initial", "closed"}, {"states", Array{Object{{"name", "closed"}}, Object{{"name", "open"}, {"clip", "slide"}}}}}}}},
            {"animations", Object{{"slide", Object{{"id", "slide"}, {"duration", 1}, {"tracks", one(Object{{"target", "out"}, {"property", "style:opacity"},
                {"keys", Array{Object{{"t", 0}, {"v", 1}}, Object{{"t", 1}, {"v", 0}}}}})}}}}}};
        Context context;
        context.widgets = WidgetTable::read(Object{{"widgets", Array{Object{{"type", "Box"}, {"acceptsChildren", true}}, Object{{"type", "Button"}, {"acceptsChildren", true}},
            Object{{"type", "Canvas"}}, Object{{"type", "Label"}, {"properties", one(Object{{"name", "text"}, {"type", "string"}, {"default", ""}})}}}}});
        context.measure = measure;
        session = std::make_unique<Session>(read_document(document), std::move(context), InputHost());
        ScriptHost host;
        host.graphs = [this](const Document&) { return graphs; };
        host.request_close = [this] { if (on_close_request) on_close_request(*scripts); };
        scripts = std::make_unique<ScriptRuntime>(*session, std::move(host), options);
        scripts->load();
        DataHost data;
        data.root = [](const std::string& name) { return name == "hp" ? Value(Object{{"type", "int"}, {"contract", "t"}}) : Value(); };
        data.state = [](const std::string&, bool) { return Value(Object{{"ready", 1}}); };
        data.unobserve = [](const std::string&) {};
        data.action = [](const std::string&) { return Value(Object{{"contract", "t"}, {"params", "any"}, {"result", "any"}, {"reentrancy", "parallel"}, {"cancellable", true}}); };
        data.start = [this](const Value&) { return act(); };
        data.cancel = [](std::int64_t) { return Value(); };
        session->bind(std::move(data), std::nullopt, scripts->converters());
        scripts->attach();
        scripts->open();
        frame(0);
    }

    void frame(double seconds) {
        session->advance(seconds);
        scripts->update(seconds);
        session->layout({400, 300, 1, 1});
        scripts->settle();
    }
    void click(const char* key) {
        const Rect& r = session->ui.find(key)->rect;
        session->input.pointer_down(r.x + 5, r.y + 5, 0, 0);
        session->input.pointer_up(r.x + 5, r.y + 5, 0, 0);
    }
    std::string out() { return std::string(session->ui.find("out")->text("text")); }
    std::ptrdiff_t count(ScriptCode code) const { return std::ranges::count(scripts->diagnostics(), code, &ScriptDiagnostic::code); }
    std::ptrdiff_t printed(std::string_view message) const { return std::ranges::count(scripts->console(), message, &ConsoleEntry::message); }
};

ScriptOptions with_deadline(double ms) {
    ScriptOptions o;
    o.deadline_ms = ms;
    return o;
}

// `ui.q("#go"):on("click", function() ... end)`, with a second handler to show that the screen goes on.
std::string on_click(const std::string& body) {
    return "function on_open(ui)\n ui.q('#go'):on('click', function()\n" + body + "\n end)\n"
           " ui.q('#other'):on('click', function() ui.q('#out'):setText('still here') end)\nend\nfunction on_close() ui.log('bye') end";
}

void deadlines() {
    const auto elapsed = [](auto&& run) {
        const auto start = std::chrono::steady_clock::now();
        run();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    {
        Small s(on_click("ui.q('#out'):setText('spinning') while true do end"), with_deadline(30));
        CHECK(elapsed([&] { s.click("go"); }) < 1000);
        CHECK(s.count(ScriptCode::kDeadline) == 1 && s.count(ScriptCode::kHandlerDisabled) == 1 && s.out().empty());
        CHECK(s.scripts->diagnostics().front().message.starts_with("deadline exceeded") && s.scripts->diagnostics().front().element == "go");
        s.click("go");
        s.click("other");
        CHECK(s.scripts->diagnostics().size() == 2 && s.out() == "still here");
    }
    const auto slow = [] {
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        return Value(Object{{"ok", true}});
    };
    {  // What the host takes is not the script's time.
        Small s(on_click("ui.action('t:slow') ui.q('#out'):setText('done')"), with_deadline(50));
        s.act = slow;
        s.click("go");
        s.click("go");
        CHECK(s.scripts->diagnostics().empty() && s.out() == "done");
    }
    {
        Small s(on_click("ui.action('t:slow') while true do end"), with_deadline(50));
        s.act = slow;
        CHECK(elapsed([&] { s.click("go"); }) < 1200);
        CHECK(s.count(ScriptCode::kDeadline) == 1);
    }
    {  // A frame does not deliver more than a deadline's worth: the rest comes later.
        Small s("function on_open(ui) for i = 1, 3 do ui.async(function() while true do ui.await(ui.sleep(0)) local t = 0 for k = 1, 3e6 do t = t + k end n = (n or 0) + 1 end end) end end",
                with_deadline(5000));
        s.frame(0.1);
        CHECK(s.scripts->diagnostics().empty() && s.scripts->pending() == 3);
    }
}

void limits() {
    ScriptOptions tight;
    tight.memory_limit = std::size_t{2} << 20;
    Small hog(on_click("local hog = {} for i = 1, 1e8 do hog[i] = string.rep('x', 100) .. i end"), tight);
    hog.click("go");
    hog.click("other");
    CHECK(hog.count(ScriptCode::kMemory) == 1 && hog.out() == "still here" && hog.scripts->memory_peak() <= tight.memory_limit && hog.scripts->memory_used() > 0);

    ScriptOptions counted;
    counted.instruction_budget = 200'000;
    Small busy(on_click("local x = 0 for i = 1, 1e9 do x = x + i end"), counted);
    busy.click("go");
    busy.click("other");
    CHECK(busy.count(ScriptCode::kBudget) == 1 && busy.out() == "still here");

    Small flood("function on_open(ui) ui.log(pcall(function() for i = 1, 5000 do ui.sleep(100) end end)) end");
    CHECK(flood.scripts->pending() == ScriptRuntime::kMaxHandles && flood.scripts->console().front().message.contains("holds 4096 unsettled handles"));
    Small watches("function on_open(ui) ui.log(pcall(function() for i = 1, 2000 do ui.watch('hp', print) end end)) end");
    CHECK(watches.session->scope->watch_count() == ScriptRuntime::kMaxWatches && watches.scripts->console().front().message.contains("holds 1024 watches"));
    Small handlers("function on_open(ui) ui.log(pcall(function() for i = 1, 5000 do ui.root:on('click', print) end end)) end");
    CHECK(handlers.scripts->console().front().message.contains("registered 4096 handlers"));

    Small chatty("for i = 1, 600 do ui.log(i) end");
    CHECK(chatty.scripts->console().size() == 500 && chatty.scripts->console().front().message == "101" && chatty.scripts->console_revision() == 600);
    chatty.scripts->clear_console();
    CHECK(chatty.scripts->console().empty() && chatty.scripts->console_revision() == 601);

    ScriptOptions seeded;
    seeded.random_hash_seed = true;
    CHECK(Small("ui.log('runs')", seeded).printed("runs") == 1);
    tight.memory_limit = 1000;
    bool refused = false;
    try { Small("ui.log(1)", tight); } catch (const std::runtime_error&) { refused = true; }
    CHECK(refused);
    refused = false;
    try { Small("ui.log(1)", with_deadline(0)); } catch (const std::invalid_argument&) { refused = true; }
    CHECK(refused);
}

void closing() {
    {  // From inside a handler: the state lives until the call returned.
        Small s(on_click("ui.close() ui.q('#out'):setText('after close')"));
        s.on_close_request = [](ScriptRuntime& r) {
            r.close();
            CHECK(r.closed() && r.scripted());
        };
        s.click("go");
        CHECK(s.scripts->closed() && !s.scripts->scripted() && s.out() == "after close" && s.printed("bye") == 1 && s.scripts->memory_used() == 0);
        s.frame(1);
        s.click("other");
        CHECK(s.out() == "after close" && !s.scripts->canvas("cv"));
        s.scripts->close();
    }
    {
        Small s("opens = (opens or 0) + 1\n" + on_click("ui.close() ui.q('#out'):setText('opens ' .. opens)"));
        s.on_close_request = [](ScriptRuntime& r) { r.reload(); };
        s.click("go");
        CHECK(!s.scripts->closed() && s.out() == "opens 1");
        s.click("go");
        CHECK(s.out() == "opens 2");
    }
    {  // on_close asking to close again; a failing on_close; closing while the modules load.
        Small s("function on_close() ui.close() ui.log('once') error('cleanup') end");
        s.on_close_request = [](ScriptRuntime& r) { r.close(); };
        s.scripts->close();
        CHECK(s.printed("once") == 1 && s.count(ScriptCode::kRuntime) == 1 && s.scripts->memory_used() == 0);
    }
    {  // What the document still holds afterwards, or longer than the runtime, does nothing.
        Small s("ui.converter('c', { to = function(v) return v end })\nfunction on_open(ui) ui.setState('door', 'open') ui.action('t:x') ui.watch('hp', print) end");
        s.act = [] { return Value(); };
        const auto converter = s.scripts->converters()("c");
        CHECK(*converter->to(3)->number() == 3 && s.scripts->pending() == 0);
        s.scripts->reload();
        CHECK(s.scripts->pending() == 2);  // the action, and the machine that is there already
        s.scripts.reset();
        std::string problem;
        try { converter->to(3); } catch (const std::exception& e) { problem = e.what(); }
        CHECK(problem == "java.lang.IllegalStateException: the code-behind of converter c is closed");
        s.session->scope->changed(one(Object{{"root", "hp"}, {"state", Object{{"ready", 2}}}}));
        s.session->advance(2);
        s.session->layout({400, 300, 1, 1});
        s.session->close();
    }
}

void debugging() {
    const Value graph = one(Object{{"id", "g"}, {"problems", one(Object{{"severity", "info"}, {"message", "compiled it again"}})}, {"lua",
        "local ui, script, dbg, dbgv = ...\nlocal G = {}\nfunction G.on_open()\n  ui.get('go'):on('click', function()\n-- @node first ui:x\n    dbg('first') dbgv('first', 'out', 7)\n"
        "-- @node fn:f/second\n    dbg('fn:f/second') ui.request('t:x')\n    ui.root:nope()\n-- @node -\n  end)\nend\nreturn G"}});
    ScriptOptions o;
    o.graph_debug = true;
    Small s("-- only the graph", o, graph);
    CHECK(s.scripts->modules() == (std::vector<std::string>{"main.lua", "g.graph.lua"}) && s.count(ScriptCode::kGraphInvalid) == 1);
    GraphDebugger& d = *s.scripts->debugger();
    d.breakpoints.insert("g#fn:f/second");
    s.click("go");
    CHECK(d.paused().size() == 1 && d.paused().begin()->second.context == "main.lua" && d.hits["g#first"].count == 1 && d.values["g#first.out"] == Value(7));
    CHECK(!d.resume(12345) && d.resume(d.paused().begin()->first) && d.paused().empty());
    s.frame(0.1);
    CHECK(s.scripts->diagnostics()[1].node == "g#fn:f/second" && s.scripts->diagnostics()[1].text() == "ERROR RUNTIME g.graph.lua:9 (node g#fn:f/second) [go]: attempt to call a nil value (method 'nope')");
    d.clear_history();
    CHECK(d.hits.empty() && d.trace.empty());
    s.click("go");
    s.scripts->reload();
    CHECK(d.paused().empty());
}

void canvases() {
    Small s("local c\nfunction on_open(ui) c = ui.q('#cv'):canvas() end\nfunction update(dt) c:clear() c:rect(1, 2, 3, 4, 0xff0000, 0.5) c:text('score', 1, 2) c:text('score', 1, 9) c:sprite('t:a', 0, 0, 1, 1) end");
    s.frame(0.1);
    const auto c = s.scripts->canvas("cv");
    CHECK(c && c->floats.size() == 7 + 7 + 7 + 11 && c->floats[0] == 2 && c->floats[5] == 0xff0000 && c->strings.size() == 1 && c->textures[0] == "t:a" && c->floats[15] == c->floats[8]);
    CHECK(!s.scripts->canvas("go"));
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--deadlines") {  // depends on the machine's time: ctest `ui_script_deadlines`, never on CI
        deadlines();
        if (failures == 0) std::puts("ui_script deadlines: ok");
        return failures == 0 ? 0 : 1;
    }
    const std::string here = __FILE__;
    replay(argc > 1 ? argv[1] : here.substr(0, here.find_last_of("/\\") + 1) + "fixtures/ui/script/trace.bin");
    limits();
    closing();
    debugging();
    canvases();
    if (failures == 0) std::puts("ui_script: ok");
    return failures == 0 ? 0 : 1;
}
