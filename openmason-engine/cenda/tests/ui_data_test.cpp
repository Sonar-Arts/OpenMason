// Data and bindings against a golden trace of the Java runtime: random documents, host changes, edits, actions and
// scrolling, with everything the binder and the scope hold compared after each step. Then what a trace cannot show.
#include "binding.hpp"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <fstream>
#include <iterator>
#include <sstream>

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
std::string str(const Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
int num(const Value& v) { return v.number() == nullptr ? 0 : static_cast<int>(*v.number()); }
Value number(auto n) { return static_cast<double>(n); }
Value encoded(const DataState& s) {
    using enum DataState::Kind;
    return s.kind == kReady ? Value(Object{{"ready", s.value}}) : s.kind == kFailed ? Value(Object{{"failed", s.message}}) : s.kind == kLoading ? "loading" : "missing";
}

std::shared_ptr<const Converter> converter(const std::string& name) {
    const auto text = [](const Value& v) -> std::optional<Value> { return v.number() == nullptr ? "?" : "n" + std::to_string(static_cast<int>(*v.number())); };
    const auto back = [](const Value& v) -> std::optional<Value> {
        const std::string s = str(v);
        if (s.empty()) return std::nullopt;
        if (s[0] != 'n') throw std::runtime_error("java.lang.IllegalStateException: no number in " + s);
        return std::stoi(s.substr(1));
    };
    const auto odd = [](const Value& v) -> std::optional<Value> {
        if (v.number() == nullptr) return std::nullopt;
        if (*v.number() == 13) throw std::runtime_error("java.lang.IllegalStateException: unlucky");
        return *v.number() == 12 ? Value("twelve") : Value(std::fmod(*v.number(), 2) == 1);
    };
    if (name == "text") return std::make_shared<const Converter>(Converter{DataType::read("string"), text, back});
    if (name == "odd") return std::make_shared<const Converter>(Converter{DataType::read("bool"), odd, {}});
    return nullptr;
}

// The host the generator ran, and the operations it ran on it.
struct World {
    struct Root {
        std::string name;
        Value decl;
        DataState state;
        bool observed = false;
    };

    std::deque<Root> roots;
    Value actions, nodes;
    std::vector<std::shared_ptr<const Document>> docs;
    Array log;
    std::vector<Value> started;                    // arguments of each handler run
    std::vector<int> finished;                     // whether its result is known
    std::map<std::size_t, std::optional<Value>> on_stack;  // handlers that run, with a result they were given early
    std::vector<CallPtr> calls;
    std::vector<WatchPtr> watches;
    std::map<std::string, Value> next_select;
    Value apply_mode = Object{{"mode", "ok"}};
    std::unique_ptr<Instance> ui;
    std::unique_ptr<Scope> scope;
    std::unique_ptr<Binder> binder;
    bool closed = false;

    void add(Array entry) { log.emplace_back(std::move(entry)); }
    Root* root(std::string_view name) {
        const auto it = std::ranges::find(roots, name, &Root::name);
        return it == roots.end() ? nullptr : &*it;
    }

    // --- Its data ---
    void set(const std::string& name, DataState next) {
        Root& r = *root(name);
        if (next == r.state) return;
        r.state = std::move(next);
        push(r, {{"state", encoded(r.state)}});
    }
    void push(const Root& r, Object change) {
        change.emplace_back("root", r.name);
        if (r.observed) scope->changed(Array{std::move(change)});
    }
    Array items(const Root& r) { return held[r.name]; }
    std::map<std::string, Array> held;  // a collection keeps its items while it loads or fails
    void edit(Root& r, const ListChanges& changes) {
        const bool was_ready = r.state.is_ready();
        CHECK(apply_changes(held[r.name], changes));
        r.state = DataState::ready(held[r.name]);
        if (!was_ready) return push(r, {{"state", encoded(r.state)}});
        Array encoded_changes;
        for (const ListChange& c : changes) {
            using enum ListChange::Kind;
            encoded_changes.push_back(c.kind == kInsert ? Array{"insert", c.index, c.item} : c.kind == kRemove ? Array{"remove", c.index}
                : c.kind == kUpdate ? Array{"update", c.index, c.item} : Array{"move", c.index, c.to});
        }
        push(r, {{"changes", std::move(encoded_changes)}});
    }
    int index_of(const Root& r, const Value& id) {
        const Array& a = held[r.name];
        const auto it = std::ranges::find_if(a, [&](const Value& v) { return get(v, "id") == id; });
        return it == a.end() ? -1 : static_cast<int>(it - a.begin());
    }

    // --- What the scope asks of it ---
    DataHost host() {
        DataHost h;
        h.root = [this](const std::string& name) { const Root* r = root(name); return r == nullptr ? Value() : r->decl; };
        h.state = [this](const std::string& name, bool observe) {
            Root& r = *root(name);
            CHECK(!r.observed);
            r.observed = observe;
            return encoded(r.state);
        };
        h.unobserve = [this](const std::string& name) {
            CHECK(root(name)->observed);
            root(name)->observed = false;
        };
        h.validate = [this](const Value& e) -> Value {
            add({"validate", get(e, "path"), get(e, "value"), get(e, "draft")});
            const double* n = get(e, "value").number();
            if (n != nullptr && *n > 100) return "too loud";
            const Value& draft = get(e, "draft");
            return draft.object() != nullptr && get(draft, "name") == get(draft, "mode") ? Value("name equals mode") : Value();
        };
        h.action = [this](const std::string& id) {
            for (const Value& a : *actions.array()) if (str(get(a, "id")) == id) return a;
            return Value();
        };
        h.start = [this](const Value& call) { return start(call); };
        h.cancel = [this](std::int64_t token) -> Value {
            const auto n = static_cast<std::size_t>(token - 1);
            add({"cancelled", number(n)});
            return str(get(started[n], "with")) == "hook" ? Array{"java.lang.IllegalStateException: hook"} : Array{};
        };
        return h;
    }

    Value start(const Value& call) {
        const std::size_t n = started.size();
        const std::string id = str(get(call, "action"));
        const Value args = get(call, "args");
        CHECK(num(get(call, "token")) == static_cast<int>(n) + 1);
        add({"start", number(n), id, args, get(call, "element"), get(call, "origin"), get(call, "generation")});
        started.push_back(args);
        finished.push_back(false);
        on_stack[n];
        const bool applies = id.ends_with(".apply");
        const Value how = applies ? apply_mode : args;
        const std::string mode = get(how, "mode").is_null() ? "later" : str(get(how, "mode"));
        if (const Array* ops = get(how, "do").array()) for (const Value& op : *ops) exec(op);
        if (applies && mode == "ok") set(id.substr(2, id.size() - 8), DataState::ready(get(args, "value")));
        const std::optional<Value> early = on_stack.extract(n).mapped();
        finished[n] = early || mode != "later";
        if (mode == "throw") return Object{{"threw", "java.lang.IllegalStateException: thrown"}, {"message", "thrown"}};
        if (early) return *early;
        if (mode == "fail") return Object{{"failed", "java.lang.IllegalArgumentException: refused"}, {"message", "refused"}};
        return mode == "ok" ? Value(Object{{"ok", get(how, "with")}}) : Value();
    }

    // --- Operations ---
    void track(const CallPtr& c) {
        const std::size_t n = calls.size();
        calls.push_back(c);
        scope->when_settled(c, [this, n](const ActionCall& x) { add({"settled", number(n), state_name(x)}); });
    }
    static Value state_name(const ActionCall& c) {
        static constexpr const char* kNames[] = {"pending", "succeeded", "failed", "cancelled", "rejected"};
        return kNames[static_cast<std::size_t>(c.state)];
    }

    void exec(const Value& op) {
        try {
            run(str(at(op, 0)), op);
        } catch (const std::exception& e) {
            add({"threw", e.what()});
        }
    }

    void frame() {
        ui->update();
        const auto from = static_cast<std::ptrdiff_t>(log.size());
        binder->sync();
        // The Java binder refreshed its lists in no particular order; the trace has them by key.
        const auto list_key = [](const Value& entry) {
            if (at(entry, 1).array() == nullptr) return str(at(entry, 1));
            const std::string row = str(at(at(entry, 1), 0));
            return row.substr(0, row.rfind('/'));
        };
        std::stable_sort(log.begin() + from, log.end(), [&](const Value& x, const Value& y) { return list_key(x) < list_key(y); });
        ui->update();
    }

    void run(const std::string& name, const Value& op) {
        const std::string a = str(at(op, 1));
        const auto n = static_cast<std::size_t>(num(at(op, 1)));
        Root* r = root(a);
        Element* e = ui == nullptr ? nullptr : ui->find(a);
        const auto site = [&](std::size_t i, CallSite::Origin o) { return CallSite{str(at(op, i)), o}; };
        if (name == "cell") {
            set(a, DataState::read(at(op, 2)));
        } else if ((name == "insert" && num(at(op, 2)) > std::ssize(held[a])) || (name == "move" && std::max(num(at(op, 2)), num(at(op, 3))) >= std::ssize(held[a]))) {
            add({"out of range"});
        } else if (name == "insert") {
            if (index_of(*r, get(at(op, 3), "id")) >= 0) throw std::invalid_argument("identity " + str(get(at(op, 3), "id")) + " is already in the collection");
            edit(*r, {{ListChange::Kind::kInsert, num(at(op, 2)), 0, at(op, 3)}});
        } else if (name == "remove") {
            if (const int i = index_of(*r, at(op, 2)); i >= 0) edit(*r, {{ListChange::Kind::kRemove, i, 0, {}}});
        } else if (name == "update") {
            const int i = index_of(*r, get(at(op, 2), "id"));
            if (i < 0) throw std::invalid_argument("no item with identity " + str(get(at(op, 2), "id")));
            if (!(held[a][static_cast<std::size_t>(i)] == at(op, 2))) edit(*r, {{ListChange::Kind::kUpdate, i, 0, at(op, 2)}});
        } else if (name == "move") {
            if (!(at(op, 2) == at(op, 3))) edit(*r, {{ListChange::Kind::kMove, num(at(op, 2)), num(at(op, 3)), {}}});
        } else if (name == "setall") {
            const DataType type = DataType::read(get(r->decl, "type"));
            if (const std::string p = type.problem(at(op, 2)); !p.empty()) throw std::invalid_argument("collection of type " + type.describe() + ": " + p);
            const auto changes = diff_lists(held[a], *at(op, 2).array(), "id");
            if (!changes->empty() || !r->state.is_ready()) edit(*r, *changes);
        } else if (name == "colloading" || name == "colfail") {
            r->state = name == "colfail" ? DataState::failed(str(at(op, 2))) : DataState::read("loading");
            push(*r, {{"state", encoded(r->state)}});
        } else if (name == "write") {
            if (e == nullptr) return;
            const std::string target = str(at(op, 2)), member = target.substr(target.find(':') + 1);
            if (target.starts_with("prop:")) add({"wrote", e->write_prop(member, at(op, 3))});
            else if (target.starts_with("style:")) e->write_style(member, at(op, 3));
            else e->write_class(member, at(op, 3).is_true());
        } else if (name == "commit") {
            if (e != nullptr) binder->committed(*e, str(at(op, 2)));
        } else if (name == "click") {
            if (e != nullptr) binder->clicked(*e);
        } else if (name == "select") {
            if (ListBinding* l = e == nullptr ? nullptr : binder->list(*e)) l->select(num(at(op, 2)));
        } else if (name == "onselect") {
            next_select[a] = at(op, 2);
        } else if (name == "scroll") {
            if (e != nullptr) e->scroll_to(0, static_cast<float>(num(at(op, 2))));
        } else if (name == "layout") {
            ui->set_metrics({static_cast<float>(num(at(op, 1))), static_cast<float>(num(at(op, 2))), static_cast<float>(*at(op, 3).number()), 1});
            frame();
        } else if (name == "frame") {
            frame();
        } else if (name == "apply") {
            for (const CallPtr& c : scope->apply_all(site(1, CallSite::Origin::kBinding))) track(c);
        } else if (name == "applymode") {
            apply_mode = at(op, 1);
        } else if (name == "revert") {
            binder->revert_edits();
        } else if (name == "stage") {
            const auto problem = scope->stage(DataPath::parse(a), at(op, 2), site(3, CallSite::Origin::kScript));
            add({"staged", problem ? Value(*problem) : Value()});
        } else if (name == "canceledit") {
            if (at(op, 2).is_null()) scope->cancel_edits(a);
            else scope->cancel_edits(a, DataPath::parse(str(at(op, 2))));
        } else if (name == "invoke") {
            const std::string origin = str(at(op, 4));
            track(scope->invoke(a, at(op, 2), site(3, origin == "binding" ? CallSite::Origin::kBinding : origin == "script" ? CallSite::Origin::kScript
                : origin == "graph" ? CallSite::Origin::kGraph : CallSite::Origin::kHost)));
        } else if (name == "badcallback") {
            if (n < calls.size()) scope->when_settled(calls[n], [](const ActionCall&) { throw std::runtime_error("java.lang.IllegalStateException: callback"); });
        } else if (name == "cancel") {
            if (n < calls.size()) scope->cancel(calls[n]);
        } else if (name == "complete") {
            if (n >= started.size() || finished[n]) return;
            finished[n] = true;
            if (const auto running = on_stack.find(n); running != on_stack.end()) running->second = at(op, 2);
            else scope->complete(static_cast<std::int64_t>(n) + 1, at(op, 2));
        } else if (name == "epoch") {
            scope->advance_epoch(a);
        } else if (name == "reload") {
            ui->reload(docs[n]);
            binder->reloaded();
        } else if (name == "insertnode") {
            if (e != nullptr) ui->insert(*e, num(at(op, 2)), read_node(at(nodes, static_cast<std::size_t>(num(at(op, 3))))));
        } else if (name == "removenode") {
            if (e != nullptr) ui->remove(*e);
        } else if (name == "watch") {
            const std::size_t w = watches.size();
            watches.push_back(nullptr);
            watches[w] = scope->watch(DataPath::parse(a), [this, w](const DataState& s, const ListChanges&) { add({"watch", number(w), encoded(s)}); });
        } else if (name == "unwatch") {
            if (n < watches.size()) scope->unwatch(watches[n]);
        } else if (name == "read") {
            const DataPath path = DataPath::parse(a);
            const DataType* type = scope->type_of(path);
            add({"read", encoded(scope->read(path)), type == nullptr ? Value() : Value(type->describe())});
            scope->require_declared(path, {"", CallSite::Origin::kGraph});
        } else if (name == "closescope") {
            scope->close();
        } else if (name == "close") {
            binder->close();
            scope->close();
            closed = true;
        } else {
            CHECK(!"known operation");
        }
    }

    void open(Context context) {
        ui = std::make_unique<Instance>(docs[0], std::move(context));
        scope = std::make_unique<Scope>("t:ui/doc", std::map<std::string, int, std::less<>>{{"t:settings", 1}, {"t:session", 1}, {"t:inv", 1}}, host(), [this](const Problem& p) {
            static constexpr const char* kNames[] = {"ACTION_FAILED", "RESULT_MISMATCH", "CALLBACK_FAILED", "CANCEL_HOOK_FAILED", "STALE_COMPLETION", "INVALID_EDIT"};
            add({"problem", kNames[static_cast<std::size_t>(p.kind)], p.site.element, p.message});
            ui->report(p.diagnostic());
        });
        binder = std::make_unique<Binder>(*ui, *scope, converter);
        ui->hooks.inserted = [this](Element& e) { binder->inserted(e); };
        ui->hooks.removing = [this](Element& e) { binder->removing(e); };
        ui->hooks.scrolled = [this](Element& e) { binder->scrolled(e); };
        ui->hooks.bound_write = [this](Element& e, const std::string& target, const Value& v) { binder->written(e, target, v); };
        const auto key = [](const Element* e) { return e == nullptr ? Value() : Value(e->key); };
        binder->row_recycled = [this](Element& row) {
            Array keys;
            for (const AuthoringScope& s : ui->scopes()) if (s.key == row.key || s.key.starts_with(row.key + "/")) keys.emplace_back(s.key);
            std::ranges::sort(keys, {}, [](const Value& v) { return str(v); });
            if (!keys.empty()) add({"scopes", std::move(keys)});
        };
        binder->rows_recycled = [this, key](std::span<const std::pair<Element*, Element*>> rows) {
            Array x, y;
            for (const auto& [row, now] : rows) {
                x.push_back(key(row));
                y.push_back(key(now));
            }
            add({"recycled", std::move(x), std::move(y)});
        };
        binder->selection_changed = [this](const ListBinding& l) {
            const std::string list = l.view().key;
            add({"selected", list, l.selected() == nullptr ? Value() : *l.selected()});
            if (const auto ops = next_select.extract(list); !ops.empty()) for (const Value& op : *ops.mapped().array()) exec(op);
        };
        binder->bind();
    }

    // --- The state, as the generator writes it ---
    std::map<std::string, Value> dump() {
        std::map<std::string, Value> d;
        Array order;
        for (Element* e : ui->elements()) {
            order.emplace_back(e->key);
            Object props, styles, local;
            for (const auto& [name, p] : e->widget.properties) if (const Value* v = e->layer_prop(Layer::kBinding, name)) props.emplace_back(name, *v);
            for (const Binding& b : e->node->bindings) {
                if (!b.target.starts_with("style:")) continue;
                if (const Value* v = e->layer_style(Layer::kBinding, b.target.substr(6)); v != nullptr && Value(styles).field(b.target.substr(6)) == nullptr) styles.emplace_back(b.target.substr(6), *v);
            }
            for (const std::string& t : e->local_targets()) {
                const std::string name = t.substr(t.find(':') + 1);
                local.emplace_back(t, t.starts_with("prop:") ? *e->layer_prop(Layer::kLocal, name) : t.starts_with("style:") ? *e->layer_style(Layer::kLocal, name) : Value(e->has_class(name)));
            }
            Array classes(e->classes.begin(), e->classes.end()), states;
            std::ranges::sort(classes, {}, [](const Value& v) { return str(v); });
            for (const char* s : {"checked", "invalid"}) if (e->states.contains(s)) states.emplace_back(s);
            if (!props.empty() || !styles.empty() || !local.empty() || !classes.empty() || !states.empty()) d["e:" + e->key] = Array{props, styles, local, classes, states};
            for (const Binding& b : e->node->bindings) {
                static constexpr const char* kNames[] = {"ACTIVE", "NULL", "LOADING", "MISSING", "FAILED", "INVALID", "WRITE_ONLY"};
                if (const BindingStatus* s = binder->status(*e, b.target)) d["s:" + e->key + " " + b.target] = std::string(kNames[static_cast<std::size_t>(s->state)]) + ":" + s->detail;
            }
            if (const ListBinding* l = binder->list(*e)) {
                Array rows;
                for (const Element* r : l->rows()) rows.emplace_back(r->key);
                const Value last = rows.empty() ? Value() : *l->item_of(*l->rows().back());
                d["l:" + e->key] = Array{rows, number(l->items().size()), number(l->first_index()), l->selected() == nullptr ? Value() : *l->selected(), l->columns(), l->virtualized(), last,
                    static_cast<double>(e->scroll_y), static_cast<double>(e->max_scroll_y), static_cast<double>(e->rect.height)};
            }
        }
        d["order"] = std::move(order);
        d["counts"] = Array{number(scope->watch_count()), number(binder->bound_elements()), number(binder->cell_watches()), number(scope->generation()), number(scope->pending_calls().size())};
        Array watched, dirty;
        for (const Root& r : roots) if (r.observed) watched.emplace_back(r.name);
        for (const std::string& r : scope->dirty_roots()) dirty.emplace_back(r);
        d["watched"] = std::move(watched);
        d["dirty"] = dirty;
        for (const char* r : {"settings", "tags"}) {
            const DataState now = scope->read(DataPath::parse(r));
            Array staged, conflicts;
            for (const DataPath& p : scope->staged_paths(r)) staged.emplace_back(p.text());
            for (const DataPath& p : scope->conflicts(r)) conflicts.emplace_back(p.text());
            const bool drafted = std::ranges::find(dirty, Value(r)) != dirty.end();
            const std::string* error = scope->last_error(r);
            if (drafted || !staged.empty() || !conflicts.empty() || error != nullptr) d[std::string("draft:") + r] = Array{drafted ? now.value : Value(), staged, conflicts, error == nullptr ? Value() : Value(*error)};
        }
        for (std::size_t i = 0; i < calls.size(); i++) d["c" + std::to_string(i)] = Array{state_name(*calls[i]), calls[i]->result, calls[i]->error};
        std::size_t n = 0;
        for (const Diagnostic& g : ui->diagnostics()) {
            static constexpr const char* kNames[] = {"ERROR", "WARNING", "INFO"};
            d["d" + std::to_string(n++)] = Array{kNames[static_cast<std::size_t>(g.severity)], g.code, g.element, g.message};
        }
        return d;
    }
};

Value expand(const Value& v, const Array& strings) {
    if (const std::string* s = v.string()) return s->starts_with('@') ? strings[static_cast<std::size_t>(std::stoi(s->substr(1)))] : v;
    if (const Array* a = v.array()) {
        Array out;
        for (const Value& x : *a) out.push_back(expand(x, strings));
        return out;
    }
    if (const Object* o = v.object()) {
        Object out;
        for (const Field& f : *o) out.emplace_back(str(expand(f.first, strings)), expand(f.second, strings));
        return out;
    }
    return v;
}

template <typename Fn>
std::string failure(Fn&& fn) {
    try { fn(); } catch (const std::exception& e) { return e.what(); }
    return {};
}

// Paths, types and list diffs on their own.
void replay_units(const Value& units) {
    for (const Value& p : *get(units, "paths").array()) {
        const std::string text = str(at(p, 0));
        if (at(p, 1).array() != nullptr) {
            CHECK(failure([&] { DataPath::parse(text); }) == str(at(at(p, 1), 0)));
            continue;
        }
        const DataPath path = DataPath::parse(text);
        const Value* got = path.evaluate(at(p, 2));
        CHECK(path.text() == str(at(p, 1)) && (got == nullptr ? Array{} : Array{*got}) == *at(p, 4).array());
        Value put;
        if (const std::string problem = failure([&] { put = Array{path.with(at(p, 2), at(p, 3))}; }); !problem.empty()) put = problem;
        CHECK(put == at(p, 5));
    }
    for (const Value& t : *get(units, "types").array()) {
        const DataType type = DataType::read(at(t, 0));
        CHECK(type.describe() == str(at(t, 1)));
        CHECK(type.problem(at(t, 2)) == str(at(t, 3)) && type.problem(at(t, 2), "root") == str(at(t, 4)));
    }
    for (const Value& d : *get(units, "diffs").array()) {
        const auto changes = diff_lists(*at(d, 0).array(), *at(d, 1).array(), str(at(d, 2)));
        const Array& expected = *at(d, 3).array();
        CHECK(changes.has_value() == !(at(at(d, 3), 0) == Value("reset")));
        if (!changes) continue;
        ListChanges read;
        for (const Value& c : expected) read.push_back(ListChange::read(c));
        Array items = *at(d, 0).array();
        CHECK(*changes == read && apply_changes(items, read) && items == *at(d, 1).array());
    }
}

// --- What the trace does not show ---

// One binding in braces, {Array{...}}, is a list of one to GCC and Clang and the inner array to MSVC; `list` says it.
template <typename... Items>
Array list(Items... items) {
    Array out;
    (out.push_back(Value(std::move(items))), ...);
    return out;
}

Value node(const char* id, const char* type, Object props, Array bindings, Array children = {}) {
    for (Value& b : bindings) b = Object{{"target", at(b, 0)}, {"path", at(b, 1)}, {"mode", at(b, 2).is_null() ? Value("to-target") : at(b, 2)}};
    return Object{{"id", id}, {"type", type}, {"props", std::move(props)}, {"style", Object{{"height", 50}, {"flex-shrink", 0}}}, {"bindings", std::move(bindings)}, {"children", std::move(children)}};
}

void open(World& w, const Context& context, Array children) {
    w.roots.push_back({"settings", Object{{"type", Object{{"fields", Object{{"name", "string"}, {"volume", "number"}, {"rowH", "number"}}}}}, {"contract", "t:settings"}, {"commit", "t:settings.apply"}},
        DataState::ready(Object{{"name", "a"}, {"volume", 1}, {"rowH", 10}})});
    w.roots.push_back({"inv", Object{{"type", Object{{"item", "any"}, {"identity", "id"}}}, {"contract", "t:inv"}}, DataState()});
    if (w.held["inv"].empty()) for (int i = 0; i < 40; i++) w.held["inv"].push_back(Object{{"id", i}});
    w.roots[1].state = DataState::ready(w.held["inv"]);
    w.actions = Array{Object{{"id", "t:settings.apply"}, {"contract", "t:settings"}, {"since", 1}, {"params", Object{{"fields", Object{{"value", "any"}, {"changed", Object{{"item", "string"}}}}}}}, {"result", "any"}}};
    w.docs.push_back(read_document(Object{{"id", "d"}, {"document", Object{{"root", node("root", "Box", {}, {}, std::move(children))}}}}));
    w.open(context);
    w.exec(Array{"layout", 200, 50, 1});
}

void direct(const Context& context) {
    const auto path = [](const char* text) { return DataPath::parse(text); };
    const CallSite site{"x", CallSite::Origin::kScript};
    {
        // Drafts: conflicts, a failed apply, edits staged while the commit runs, what the commit is told.
        World w;
        open(w, context, {node("t", "Label", {}, list(Array{"prop:text", "settings.name"})), node("f", "TextField", {}, list(Array{"prop:text", "settings.name", "two-way"}))});
        Element& field = *w.ui->find("f");
        field.write_prop("text", "typing");
        CHECK(w.ui->find("t")->text("text") == "a" && w.scope->dirty_roots().empty());
        w.binder->committed(field, "b");
        CHECK(w.ui->find("t")->text("text") == "b" && field.text("text") == "b" && field.layer_prop(Layer::kLocal, "text") == nullptr);
        CHECK(!w.scope->stage(path("settings.volume"), 5, site) && w.scope->conflicts("settings").empty());
        w.set("settings", DataState::ready(Object{{"name", "c"}, {"volume", 1}, {"rowH", 7}}));
        CHECK(w.scope->conflicts("settings") == std::vector{path("settings.name")});
        CHECK(*w.scope->read(path("settings.rowH")).value.number() == 7 && str(w.scope->read(path("settings.name")).value) == "b");
        w.apply_mode = Object{{"mode", "fail"}};
        CHECK(w.scope->apply("settings", site)->error == "refused" && *w.scope->last_error("settings") == "refused" && w.scope->staged_paths("settings").size() == 2);
        CHECK(get(w.started.back(), "changed") == Value(Array{"settings.name", "settings.volume"}));
        w.apply_mode = Object{{"mode", "later"}};
        const CallPtr call = w.scope->apply("settings", site);
        CHECK(!w.scope->stage(path("settings.volume"), 6, site) && call->pending());
        w.exec(Array{"complete", 1, Object{{"ok", Value()}}});
        CHECK(call->state == ActionCall::State::kSucceeded && w.scope->last_error("settings") == nullptr);
        CHECK(w.scope->staged_paths("settings") == std::vector{path("settings.volume")} && str(w.scope->read(path("settings.name")).value) == "c");
        w.scope->complete(77, Value());  // nobody's
    }
    {
        // An edit inside a staged object counts even where it repeats the source; a to-source target keeps its edit.
        const Value committed = Object{{"n", Object{{"a", 1}, {"b", 2}}}};
        Draft d;
        d.stage(path(".n"), Object{{"a", 5}, {"b", 3}}, committed);
        d.stage(path(".n.a"), 1, committed);
        CHECK(d.staged().size() == 2 && *d.over(committed) == Value(Object{{"n", Object{{"a", 1}, {"b", 3}}}}));
        d.stage(path(".n"), Object{{"b", 2}, {"a", 1}}, committed);
        CHECK(d.staged().empty() && !d.over(committed));
        World w;
        open(w, context, {node("t", "Label", {}, list(Array{"prop:text", "settings.name", "to-source"}))});
        w.ui->find("t")->write_prop("text", "mine");
        CHECK(str(w.scope->read(path("settings.name")).value) == "mine" && w.ui->find("t")->layer_prop(Layer::kLocal, "text") != nullptr);
        w.binder->revert_edits();
        CHECK(w.scope->dirty_roots().empty() && w.ui->find("t")->text("text").empty());
    }
    {
        // One batch: each change is finished, watchers in order, before the next; a watcher may drop a later one.
        World w;
        open(w, context, {});
        std::string seen;
        WatchPtr second;
        const WatchPtr first = w.scope->watch(path("settings.volume"), [&](const DataState& s, const ListChanges&) {
            seen += "a" + std::to_string(num(s.value));
            if (num(s.value) == 4) w.scope->unwatch(second);
        });
        second = w.scope->watch(path("settings"), [&](const DataState& s, const ListChanges&) { seen += "b" + std::to_string(num(get(s.value, "volume"))); });
        const auto volume = [](int n) { return Object{{"root", "settings"}, {"state", Object{{"ready", Object{{"name", "a"}, {"volume", n}, {"rowH", 10}}}}}}; };
        w.scope->changed(Array{volume(2), volume(3), volume(3), Object{{"root", "nobody"}, {"state", "missing"}}, volume(4), volume(5)});
        CHECK(seen == "a2b2a3b3a4a5" && w.scope->watch_count() == 1);
        w.scope->unwatch(first);
        CHECK(w.scope->watch_count() == 0 && !w.root("settings")->observed);
        CHECK(failure([&] { w.scope->watch(path(".x"), {}); }) == "watch needs an absolute path, got .x");
    }
    {
        // A list that stops being virtualized has fewer rows than items; the next change finds out and rebuilds.
        World w;
        open(w, context, {node("list", "ListView", {{"columns", 1}}, {Array{"prop:itemHeight", "settings.rowH"}, Array{"prop:items", "inv"}}, {node("row", "Box", {}, {})})});
        ListBinding& list = *w.binder->list(*w.ui->find("list"));
        CHECK(list.virtualized() && list.rows().size() < 40);
        w.set("settings", DataState::ready(Object{{"name", "a"}, {"volume", 1}, {"rowH", 0}}));
        w.exec(Array{"update", "inv", Object{{"id", 39}, {"new", true}}});
        CHECK(list.rows().size() == 40 && w.ui->diagnostics().back().message.starts_with("list rows out of step (Index 39 out of bounds for length "));
        CHECK(*list.item_of(*list.rows()[39]) == Value(Object{{"id", 39}, {"new", true}}));
    }
    {
        // The host's own changes are replayed, not a diff that ends in the same items. It shows where Java's list is
        // off: spacers left from its virtualized days are not counted when a row moves.
        World w;
        w.held["inv"] = {Object{{"id", "a"}}, Object{{"id", "b"}}, Object{{"id", "c"}}};
        open(w, context, {node("list", "ListView", {}, {Array{"prop:itemHeight", "settings.rowH"}, Array{"prop:items", "inv"}}, {node("row", "Box", {}, {})})});
        w.set("settings", DataState::ready(Object{{"name", "a"}, {"volume", 1}, {"rowH", 0}}));
        w.exec(Array{"move", "inv", 0, 2});
        std::string order;
        for (const ElementPtr& c : w.ui->find("list")->children) order += c->key.substr(5) + " ";
        CHECK(order == "~top v1 v0 v2 ~bottom ");
    }
    {
        // A listener may close the binder in the middle of a refresh, and a script may remove rows.
        World w;
        open(w, context, {node("list", "ListView", {{"itemHeight", 10}}, list(Array{"prop:items", "inv"}), {node("row", "Box", {}, {})})});
        Element& view = *w.ui->find("list");
        w.ui->remove(*w.binder->list(view)->rows()[1]);
        w.binder->sync();
        CHECK(w.binder->list(view)->rows().size() > 2 && !w.binder->list(view)->rows()[1]->removed);
        w.ui->update();
        w.binder->rows_recycled = [&](const auto&) { w.binder->close(); };
        view.scroll_to(0, 200);
        CHECK(w.binder->bound_elements() == 0 && w.scope->watch_count() == 0);
        w.binder->sync();
        view.scroll_to(0, 0);
    }
}

void replay(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(!bytes.empty());
    if (bytes.empty()) return;
    std::size_t cursor = 0;
    const Value packed = decode({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, cursor, kDocumentDepth);
    const Value trace = expand(at(packed, 1), *at(packed, 0).array());
    replay_units(get(trace, "units"));
    std::map<std::string, std::shared_ptr<const Document>> components;
    for (const Field& f : *get(trace, "components").object()) components[f.first] = read_document(f.second);
    Context context;
    context.widgets = WidgetTable::read(get(trace, "widgets"));
    context.component = [&](const std::string& id) { const auto it = components.find(id); return it == components.end() ? nullptr : it->second; };
    direct(context);
    std::size_t number_of_case = 0, steps = 0;
    for (const Value& c : *get(trace, "cases").array()) {
        const std::size_t case_index = number_of_case++;
        World w;
        w.actions = get(get(trace, "host"), "actions");
        w.nodes = get(trace, "nodes");
        for (const Value& r : *get(get(trace, "host"), "roots").array()) {
            w.roots.push_back({str(get(r, "name")), r, DataState::read(get(get(c, "states"), str(get(r, "name"))))});
            if (const Array* items = w.roots.back().state.value.array()) w.held[w.roots.back().name] = *items;
        }
        for (const Value& d : *get(c, "docs").array()) w.docs.push_back(read_document(d));
        std::map<std::string, Value> expected;
        std::string history;
        for (const Value& step : *get(c, "steps").array()) {
            steps++;
            const Value& op = at(step, 0);
            history += "\n    " + show(op).substr(0, 300);
            w.log.clear();
            if (str(at(op, 0)) == "open") w.open(context);
            else w.exec(op);
            for (const Field& f : *at(step, 2).object()) expected.insert_or_assign(f.first, f.second);
            for (const Value& k : *at(step, 3).array()) expected.erase(str(k));
            const auto now = w.dump();
            std::string wrong;
            if (!(Value(w.log) == at(step, 1))) wrong += "\n  log " + show(w.log) + "\n  not " + show(at(step, 1));
            for (const auto& [k, v] : expected) {
                const auto it = now.find(k);
                if (it == now.end() || !(it->second == v)) wrong += "\n  " + k + " " + (it == now.end() ? "is missing" : show(it->second)) + "\n  not " + show(v);
            }
            for (const auto& [k, v] : now) if (!expected.contains(k)) wrong += "\n  extra " + k + " " + show(v);
            if (wrong.empty()) continue;
            std::fprintf(stderr, "FAIL case %zu, after:%s%s\n", case_index, history.c_str(), wrong.substr(0, 6000).c_str());
            failures++;
            break;
        }
    }
    std::printf("ui_data: %zu cases, %zu steps\n", number_of_case, steps);
}
}  // namespace

int main(int argc, char** argv) {
    const std::string here = __FILE__;
    replay(argc > 1 ? argv[1] : here.substr(0, here.find_last_of("/\\") + 1) + "fixtures/ui/data/trace.bin");
    if (failures == 0) std::puts("ui_data: ok");
    return failures == 0 ? 0 : 1;
}
