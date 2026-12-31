// The host's side of the data contract against a recording of the Java UiHost it was ported from: random operations on
// cells, collections, documents, actions and the queue, with every answer, exception, log line, and everything the
// documents heard, in order. Then what a recording cannot show.
//   ui_host_data [recording]      another, larger one
#include "host_data.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <thread>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

thread_local std::string thread_name = "main";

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
const Array& items(const Value& v) {
    static const Array kNone;
    return v.array() == nullptr ? kNone : *v.array();
}
std::string str(const Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
int num(const Value& v) { return v.number() == nullptr ? 0 : static_cast<int>(*v.number()); }
Value number(auto n) { return static_cast<double>(n); }
std::string upper(std::string s) {
    for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}
std::vector<uint8_t> bytes_of(const Value& v) {
    std::vector<uint8_t> out;
    encode(v, out);
    return out;
}

constexpr std::string_view kOrigins[] = {"binding", "script", "graph", "host"};

struct Doc {
    std::unique_ptr<Scope> scope;
    std::map<int, WatchPtr> watches;
};

// What the recorder did, on the native host.
struct World {
    const Value &cells, &lists, &actions;
    std::shared_ptr<HostData> host;
    std::vector<std::shared_ptr<HostSource>> sources;
    std::vector<std::unique_ptr<Doc>> docs;
    std::vector<Array> problems;
    std::set<std::pair<std::size_t, std::string>> reported;
    Array events;
    std::map<int, Value> tasks;
    std::map<std::int64_t, std::pair<std::int64_t, Value>> completions;  // task -> call, outcome
    struct Running { int id = 0, hooks = 0; };
    std::map<std::int64_t, Running> running;                  // by the host's number of the call
    std::vector<std::optional<std::int64_t>> started;         // none: ended at once, or its result is known
    std::map<std::size_t, std::string> shown;
    Value behaviour;
    int calls = 0;
    std::int64_t last_completion = 1'000'000;

    World(const Value& recording, const Value& declared) : cells(at(recording, 0)), lists(at(recording, 1)), actions(at(recording, 2)) {
        HostData::Callbacks c;
        c.start = [this](const Value& call) { return handle(call); };
        c.cancel = [this](std::int64_t call) { return cancelled(call); };
        c.validate = [this](const Value& edit) {
            event({get(edit, "path"), get(edit, "value"), get(edit, "draft")}, "validate");
            return get(edit, "value") == Value(13) ? Value("unlucky") : Value();
        };
        c.run = [this](std::int64_t task) {
            if (const auto done = completions.extract(task)) {
                running.erase(done.mapped().first);
                return host->complete(done.mapped().first, done.mapped().second);
            }
            event({number(task)}, "task");
            nested(tasks.at(static_cast<int>(task)));
        };
        c.log = [this](Diagnostic::Severity s, const std::string& line) { event({s == Diagnostic::Severity::kError ? "ERROR" : "WARN", line}, "log"); };
        c.thread_name = [] { return thread_name; };
        host = std::make_shared<HostData>(std::move(c));
        for (const Value& s : items(declared)) {
            const bool cell = str(at(s, 0)) == "cell";
            sources.push_back(std::make_shared<HostSource>(at(cell ? cells : lists, static_cast<std::size_t>(num(at(s, 1)))), cell ? std::optional(DataState::ready(at(s, 2))) : std::nullopt));
        }
    }

    void event(const Array& rest, const char* kind) {
        Array all;  // built from the front: GCC 13 takes an insert there for one past the end
        all.reserve(rest.size() + 1);
        all.emplace_back(kind);
        for (const Value& v : rest) all.push_back(v);
        events.emplace_back(std::move(all));
    }
    void nested(const Value& ops) {
        for (const Value& o : items(ops)) {
            Array answer;
            answer.push_back(run(o));
            event(answer, "nested");
        }
    }

    Value run(const Value& op) {
        const auto failed = [](const char* kind, const std::exception& e) { return Array{kind, e.what()}; };
        try {
            Array out{"ok"};
            out.push_back(exec(op));
            return out;
        } catch (const ActionError& e) {
            return failed("action", e);
        } catch (const std::out_of_range& e) {
            return failed("range", e);
        } catch (const std::invalid_argument& e) {
            return failed("arg", e);
        } catch (const std::logic_error& e) {
            return failed("state", e);
        }
    }

    bool is_list(const HostSource& s) const { return std::ranges::find(items(lists), s.type()) != items(lists).end(); }
    HostSource& source(const Value& op) { return *sources[static_cast<std::size_t>(num(at(op, 1)))]; }
    Doc& doc(const Value& op) { return *docs[static_cast<std::size_t>(num(at(op, 1)))]; }

    Value exec(const Value& op) {
        const std::string what = str(at(op, 0));
        static constexpr std::string_view kNeedDocument[] = {"renew", "watch", "unwatch", "read", "stage", "revert", "apply", "invoke"};
        if (std::ranges::find(kNeedDocument, what) != std::end(kNeedDocument) && doc(op).scope->closed()) return "closed";
        if (what == "set" || what == "post") {
            HostSource& s = source(op);
            const Value state = is_list(s) ? Value(Object{{"ready", items(get(at(op, 2), "ready"))}}) : at(op, 2);  // the recorder took nothing for no list
            if (what == "set") s.set(bytes_of(state));
            else s.post(bytes_of(state));
        } else if (what == "insert") {
            source(op).insert(at(op, 2).is_null() ? std::nullopt : std::optional(num(at(op, 2))), at(op, 3));
        } else if (what == "update") {
            source(op).update(at(op, 2));
        } else if (what == "remove") {
            return source(op).remove(str(at(op, 2)));
        } else if (what == "move") {
            source(op).move(num(at(op, 2)), num(at(op, 3)));
        } else if (what == "task") {
            tasks[num(at(op, 1))] = at(op, 2);
            host->post(num(at(op, 1)));
        } else if (what == "repost") {
            host->post(num(at(op, 1)));
        } else if (what == "drain") {
            return host->drain();
        } else if (what == "thread") {
            Value out;
            std::thread([&] {
                thread_name = "other";
                out = run(at(op, 1));
            }).join();
            return out;
        } else if (what == "epoch") {
            host->advance_epoch(str(at(op, 1)));
        } else if (what == "open") {
            std::optional<std::map<std::string, int, std::less<>>> declared;
            if (!at(op, 1).is_null()) {
                declared.emplace();
                if (const Object* o = at(op, 1).object()) for (const auto& [id, version] : *o) declared->emplace(id, num(version));
            }
            const std::size_t n = docs.size();
            Doc& d = *docs.emplace_back(std::make_unique<Doc>());
            problems.emplace_back();
            d.scope = std::make_unique<Scope>("t:doc" + std::to_string(n), std::move(declared), data_host(host, d.scope),
                [this, n](const Problem& p) {
                    if (const auto [it, added] = reported.emplace(n, show(Array{p.diagnostic().code, p.site.element, p.message})); !added) return;  // a document lists a finding once
                    problems[n].push_back(Array{p.site.element, p.message});
                });
        } else if (what == "close") {
            doc(op).scope->close();
            doc(op).watches.clear();
        } else if (what == "renew") {
            doc(op).scope->renew(str(at(op, 2)));
        } else if (what == "watch") {
            const auto fired = std::make_shared<int>(0);
            WatchPtr w = doc(op).scope->watch(DataPath::parse(str(at(op, 3))), [this, fired, id = at(op, 2), fires = at(op, 4)](const DataState& state, const ListChanges& changes) {
                static constexpr const char* kKinds[] = {"insert", "remove", "update", "move"};
                Array edits;
                for (const ListChange& c : changes) {
                    Array e;  // filled one by one: GCC 13 sees the third past an array of two
                    e.push_back(kKinds[static_cast<int>(c.kind)]);
                    e.push_back(c.index);
                    if (c.kind == ListChange::Kind::kMove) e.emplace_back(c.to);
                    else if (c.kind != ListChange::Kind::kRemove) e.push_back(c.item);
                    edits.emplace_back(std::move(e));
                }
                event({id, state.wire(), std::move(edits)}, "watched");
                ++*fired;
                for (const Value& f : items(fires)) if (num(at(f, 0)) == *fired) event({run(at(f, 1))}, "nested");
            });
            const bool seen = w != nullptr;
            if (seen) doc(op).watches[num(at(op, 2))] = std::move(w);
            return seen;
        } else if (what == "unwatch") {
            if (const auto w = doc(op).watches.extract(num(at(op, 2)))) doc(op).scope->unwatch(w.mapped());
        } else if (what == "read") {
            return doc(op).scope->read(DataPath::parse(str(at(op, 2)))).wire();
        } else if (what == "stage") {
            const auto problem = doc(op).scope->stage(DataPath::parse(str(at(op, 2))), at(op, 3), {"field", CallSite::Origin::kBinding});
            return problem ? Value(*problem) : Value();
        } else if (what == "revert") {
            doc(op).scope->cancel_edits();
        } else if (what == "apply") {
            behaviour = at(op, 3);
            return called(op, doc(op).scope->apply(str(at(op, 2)), {"apply", CallSite::Origin::kHost}));
        } else if (what == "invoke") {
            behaviour = at(op, 6);
            const auto origin = std::ranges::find(kOrigins, str(at(op, 5))) - std::begin(kOrigins);
            return called(op, doc(op).scope->invoke(str(at(op, 2)), at(op, 3), {str(at(op, 4)), static_cast<CallSite::Origin>(origin)}));
        } else if (what == "complete") {
            const auto index = static_cast<std::size_t>(num(at(op, 1)));
            if (index >= started.size()) return {};  // its handler was never run
            const auto call = std::exchange(started[index], std::nullopt);
            if (!call) return {};
            const std::string failed = str(at(op, 2));
            completions[++last_completion] = {*call, failed.empty() ? Value(Object{{"ok", at(op, 3)}}) : Value(Object{{"failed", "java.lang.IllegalStateException: " + failed}, {"message", failed}})};
            host->post(last_completion);
        } else if (what == "root") {
            host->add_root(str(at(op, 1)), sources[static_cast<std::size_t>(num(at(op, 2)))], str(at(op, 3)), num(at(op, 4)), at(op, 5).is_null() ? std::nullopt : std::optional(str(at(op, 5))));
        } else if (what == "action") {
            const Value& a = at(actions, static_cast<std::size_t>(num(at(op, 1))));
            host->add_action(str(at(a, 0)), num(at(a, 1)), at(a, 2));
        } else if (what == "offer") {
            host->offer(str(at(op, 1)), num(at(op, 2)));
        } else if (what == "provider") {
            host->offer_provider(str(at(op, 1)), num(at(op, 2)));
        } else if (what == "describe") {
            Array out;
            out.push_back(host->describe());
            out.emplace_back(host->revision());
            return out;
        } else {
            throw std::runtime_error("unknown operation " + what);
        }
        return {};
    }

    static Value name(const ActionCall& c) {
        static constexpr const char* kStates[] = {"PENDING", "SUCCEEDED", "FAILED", "CANCELLED", "REJECTED"};
        return kStates[static_cast<int>(c.state)];
    }
    static Value error(const ActionCall& c) { return c.pending() || c.state == ActionCall::State::kSucceeded ? Value() : Value(c.error); }

    Value called(const Value& op, const CallPtr& call) {
        if (call == nullptr) return {};
        const int id = calls++;
        if (call->pending()) doc(op).scope->when_settled(call, [this, id](const ActionCall& c) { event({id, name(c), c.result, error(c)}, "settled"); });
        return Array{id, name(*call), call->result, error(*call)};
    }

    Value handle(const Value& call) {
        const Value b = std::exchange(behaviour, Value());
        const int id = static_cast<int>(started.size());
        const auto host_call = static_cast<std::int64_t>(*get(call, "call").number());
        started.emplace_back();
        event({id, get(call, "args"), get(call, "document"), get(call, "element"), upper(str(get(call, "origin"))), get(call, "generation")}, "start");
        running[host_call] = {id, num(get(b, "hooks"))};
        nested(get(b, "ops"));
        const std::string how = str(get(b, "how")), n = std::to_string(id);
        if (how == "later") {
            started[static_cast<std::size_t>(id)] = host_call;
            return {};
        }
        running.erase(host_call);
        if (how == "throw") return Object{{"threw", "java.lang.IllegalStateException: thrown " + n}, {"message", "thrown " + n}};
        if (how == "fail") return Object{{"failed", "java.lang.IllegalArgumentException: failed " + n}, {"message", "failed " + n}};
        return Object{{"ok", how == "none" ? Value() : get(b, "value")}};
    }

    Value cancelled(std::int64_t call) {
        const auto it = running.find(call);
        if (it == running.end()) return {};
        const auto [id, hooks] = it->second;
        it->second.hooks = 0;
        Array failed;
        for (int i = 0; i < hooks; i++) {
            event({id, i}, "hook");
            if (i == 1) failed.emplace_back("java.lang.IllegalStateException: hook " + std::to_string(id));
        }
        return failed;
    }

    Value all_problems() {
        Array out;
        for (std::size_t i = 0; i < problems.size(); i++) {
            for (Value& p : std::exchange(problems[i], {})) {
                Array one{number(i)};
                one.push_back(std::move(p));
                out.emplace_back(std::move(one));
            }
        }
        return out;
    }
    Value changes() {
        Array out;
        for (std::size_t i = 0; i < sources.size(); i++) {
            const HostSource& s = *sources[i];
            Array state{s.state().wire(), number(s.observers())};
            if (is_list(s) && !(Value(s.items()) == s.state().value)) state.emplace_back(s.items());  // failed, or an item got lost
            const Value now = std::move(state);
            if (std::string text = show(now); text != shown[i]) {
                shown[i] = std::move(text);
                Array one{number(i)};
                one.push_back(now);
                out.emplace_back(std::move(one));
            }
        }
        return out;
    }
};

// With MASON_UI_REFREEZE=<file> every step that differs is listed, and the recording is written there with what the host does now.
void replay(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const std::vector<char> raw((std::istreambuf_iterator<char>(in)), {});
    CHECK(!raw.empty());
    if (raw.empty()) return;
    std::size_t read = 0;
    const Value recording = decode({reinterpret_cast<const uint8_t*>(raw.data()), raw.size()}, read, kDocumentDepth);
    const char* refrozen = std::getenv("MASON_UI_REFREEZE");
    Array now;
    std::size_t steps = 0, wrong = 0;
    for (const Value& scenario : items(at(recording, 3))) {
        World w(recording, at(scenario, 0));
        Array answers;
        for (const Value& step : items(at(scenario, 1))) {
            w.events.clear();
            Array got;
            got.push_back(at(step, 0));
            got.push_back(w.run(at(step, 0)));
            got.emplace_back(std::move(w.events));
            got.push_back(w.all_problems());
            got.push_back(w.changes());
            std::string differs;
            for (std::size_t part = 1; part < got.size(); part++) {
                const std::string want = show(at(step, part)), have = show(got[part]);
                static constexpr const char* kParts[] = {"", "answer", "events", "problems", "sources"};
                if (want != have) differs += std::string("\n  ") + kParts[part] + "\n    want " + want + "\n    got  " + have;
            }
            steps++;
            if (!differs.empty()) {
                wrong++;
                std::printf("%s scenario %zu step %zu %s%s\n", refrozen == nullptr ? "FAIL" : "CHANGED", now.size(), answers.size(), show(got[0]).c_str(), differs.c_str());
            }
            answers.emplace_back(std::move(got));
            if (!differs.empty() && refrozen == nullptr) break;  // what follows is wrong for the same reason
        }
        now.emplace_back(Array{at(scenario, 0), std::move(answers)});
        if (refrozen == nullptr && wrong >= 5) break;
    }
    std::printf("%zu scenarios, %zu steps, %zu differ\n", now.size(), steps, wrong);
    if (refrozen == nullptr) {
        failures += static_cast<int>(wrong);
        return;
    }
    const std::vector<uint8_t> out = bytes_of(Array{at(recording, 0), at(recording, 1), at(recording, 2), std::move(now)});
    std::ofstream(refrozen, std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

std::shared_ptr<HostData> plain_host(std::vector<std::string>* log = nullptr) {
    HostData::Callbacks c;
    c.start = [](const Value&) { return Value(); };
    c.cancel = [](std::int64_t) { return Value(); };
    c.validate = [](const Value&) { return Value(); };
    c.run = [](std::int64_t) {};
    c.log = [log](Diagnostic::Severity, const std::string& line) { if (log != nullptr) log->push_back(line); };
    c.thread_name = [] { return thread_name; };
    return std::make_shared<HostData>(std::move(c));
}

// Four producers and a UI thread that drains: nothing is lost, and the last post is what shows.
void posts_from_threads() {
    const auto host = plain_host();
    const auto cell = std::make_shared<HostSource>("int", DataState::ready(0));
    host->add_root("n", cell, "t:one", 1, {});
    host->drain();
    std::atomic<int> running = 4;
    std::vector<std::thread> producers;
    for (int t = 0; t < 4; t++) {
        producers.emplace_back([&, t] {
            for (int i = 0; i < 2000; i++) cell->post(bytes_of(Object{{"ready", t * 10'000 + i}}));
            running--;
        });
    }
    while (running > 0) host->drain();
    for (std::thread& p : producers) p.join();
    host->drain();
    CHECK(num(cell->state().value) % 10'000 == 1999);
    CHECK(host->drain() == 0);
    cell->post(bytes_of(Object{{"ready", 7}}));
    CHECK(host->drain() == 1);
    CHECK(cell->state().value == Value(7));
}

// A document that goes without saying goodbye, and a host that goes before its sources.
void lifetimes() {
    std::vector<std::string> log;
    auto host = plain_host(&log);
    const auto cell = std::make_shared<HostSource>("int", DataState::ready(0));
    host->add_root("n", cell, "t:one", 1, {});
    {
        std::unique_ptr<Scope> scope;
        scope = std::make_unique<Scope>("t:doc", std::nullopt, data_host(host, scope), [](const Problem&) {});
        int heard = 0;
        const WatchPtr w = scope->watch(DataPath::parse("n"), [&](const DataState&, const ListChanges&) { heard++; });
        CHECK(cell->observers() == 1);
        cell->set(bytes_of(Object{{"ready", 1}}));
        cell->set(bytes_of(Object{{"ready", 1}}));
        CHECK(heard == 1);
    }
    CHECK(cell->observers() == 0);
    host->advance_epoch("left");
    host->complete(1, {});
    host.reset();
    cell->set(bytes_of(Object{{"ready", 2}}));  // nobody's any more: anybody may
    bool refused = false;
    try {
        cell->post(bytes_of(Object{{"ready", 3}}));
    } catch (const std::logic_error&) {
        refused = true;
    }
    CHECK(refused);
    CHECK(log.empty());
}

Value ready(Value v) { return Object{{"ready", std::move(v)}}; }

// Documents that watch the root "n" of one host and react to what they hear.
struct Watchers {
    struct One {
        std::unique_ptr<Scope> scope;
        WatchPtr watch;
        Array items;                                    // of a list: the edits it heard, applied one by one
        std::function<void(const Value& state)> react;  // after it was written down
    };

    std::vector<std::string> log;
    std::shared_ptr<HostData> host = plain_host(&log);
    std::shared_ptr<HostSource> source;
    std::map<std::string, One> all;
    std::string heard;  // "A1 B1 ": who heard what, over all documents

    explicit Watchers(std::shared_ptr<HostSource> s) : source(std::move(s)) {
        host->add_root("n", source, "t:one", 1, {});
        for (const char* name : {"A", "B", "C"}) join(name);
    }
    void join(const std::string& name) {
        One& one = all[name];
        if (one.scope == nullptr) one.scope = std::make_unique<Scope>("t:" + name, std::nullopt, data_host(host, one.scope), [](const Problem&) {});
        one.watch = one.scope->watch(DataPath::parse("n"), [this, &one, name](const DataState& state, const ListChanges& edits) {
            if (state.value.array() == nullptr) {
                heard += name + java_text(*state.value.number()).substr(0, 1) + " ";
            } else {
                CHECK(apply_changes(one.items, edits));
                CHECK(Value(one.items) == state.value);  // each edit against the list it was made on
                heard += name + std::to_string(one.items.size()) + " ";
            }
            if (one.react) one.react(state.value);
        });
        one.items = one.watch->last.value.array() == nullptr ? Array() : *one.watch->last.value.array();
    }
    void leave(const std::string& name) { all[name].scope->unwatch(all[name].watch); }
    Value read(const std::string& name) { return all[name].scope->read(DataPath::parse("n")).value; }
    void set(int n) { source->set(bytes_of(ready(n))); }
    std::string take() { return std::exchange(heard, {}); }
};

std::shared_ptr<HostSource> number_cell() { return std::make_shared<HostSource>("int", DataState::ready(0)); }

// A document that changes what it hears of: everybody hears every change, in the order they were made.
void changes_made_while_hearing() {
    {
        Watchers w(number_cell());
        w.all["A"].react = [&](const Value& v) {
            if (!(v == Value(1))) return;
            w.set(2);
            CHECK(w.read("A") == w.source->state().value);  // who sets and then reads sees the new value
        };
        w.set(1);
        CHECK(w.take() == "A1 B1 C1 A2 B2 C2 ");
        w.all["B"].react = [&](const Value& v) {
            if (!(v == Value(1))) return;
            w.set(3);
            CHECK(w.read("B") == w.source->state().value);
        };
        w.set(1);
        CHECK(w.take() == "A1 B1 C1 A2 B2 C2 A3 B3 C3 ");
        CHECK(w.source->state().value == Value(3));
        w.set(4);
        CHECK(w.take() == "A4 B4 C4 ");  // nothing is left over
    }
    {  // one that fails does not stop the others, whichever change it is
        Watchers w(number_cell());
        w.all["A"].react = [&](const Value& v) { if (v == Value(1)) w.set(2); };
        w.all["B"].react = [](const Value&) { throw std::runtime_error("no"); };
        w.set(1);
        CHECK(w.take() == "A1 B1 C1 A2 B2 C2 ");
        CHECK(w.log.size() == 2 && w.log[0] == "UI data listener failed: no");
    }
    {  // a list, edited twice while the first edit is on its way
        const auto item = [](const char* id) { return Value(Object{{"id", id}}); };
        const Value type = Object{{"item", Object{{"fields", Object{{"id", "string"}}}, {"nullable", false}}}, {"identity", "id"}, {"nullable", false}};
        Watchers w(std::make_shared<HostSource>(type, std::nullopt));
        w.all["A"].react = [&, once = false](const Value&) mutable { if (!std::exchange(once, true)) w.source->insert(0, item("y")); };
        w.all["B"].react = [&, once = false](const Value&) mutable {
            if (std::exchange(once, true)) return;
            w.source->remove("x");
            w.source->insert({}, item("z"));
            w.source->move(0, 1);
        };
        w.source->insert(0, item("x"));
        CHECK(w.take() == "A1 B1 C1 A2 B2 C2 A1 B1 C1 A2 B2 C2 A2 B2 C2 ");
        CHECK(w.log.empty());
        for (const char* name : {"A", "B", "C"}) CHECK(Value(w.all[name].items) == w.source->state().value);
    }
}

// Who leaves hears nothing more; who comes hears what is made after the state it was given.
void leaving_and_joining_while_hearing() {
    Watchers w(number_cell());
    w.all["A"].react = [&](const Value& v) { if (v == Value(1)) w.set(2); };
    w.all["B"].react = [&](const Value& v) {
        if (!(v == Value(1))) return;
        w.leave("C");
        w.join("D");
        CHECK(w.read("D") == Value(2));  // the change B itself has not heard of yet
    };
    w.set(1);
    CHECK(w.take() == "A1 B1 A2 B2 ");
    w.set(3);
    CHECK(w.take() == "A3 B3 D3 ");
    w.join("C");
    w.all["B"].react = [&](const Value& v) { if (v == Value(1)) w.leave("C"), w.join("C"); };  // gone and back is new
    w.set(1);
    CHECK(w.take() == "A1 B1 D1 A2 B2 D2 ");
    w.set(3);
    CHECK(w.take() == "A3 B3 D3 C3 ");
}

void a_move_that_does_not_fit() {
    const auto host = plain_host();
    const Value type = Object{{"item", Object{{"fields", Object{{"id", "int"}}}, {"nullable", false}}}, {"identity", "id"}, {"nullable", false}};
    const auto list = std::make_shared<HostSource>(type, std::nullopt);
    host->add_root("n", list, "t:one", 1, {});
    for (int i = 0; i < 3; i++) list->insert({}, Object{{"id", i}});
    const Value before = list->state().value;
    for (const auto& [from, to, wrong] : {std::array{0, 3, 3}, std::array{1, -1, -1}, std::array{3, 0, 3}}) {
        std::string message;
        try {
            list->move(from, to);
        } catch (const std::out_of_range& e) {
            message = e.what();
        }
        CHECK(message == "Index " + std::to_string(wrong) + " out of bounds for length 3");
        CHECK(Value(list->items()) == before);
        CHECK(list->state().value == before);
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::string here = __FILE__;
    replay(argc > 1 ? argv[1] : here.substr(0, here.find_last_of("/\\") + 1) + "fixtures/ui/host_data/trace.bin");
    posts_from_threads();
    lifetimes();
    changes_made_while_hearing();
    leaving_and_joining_while_hearing();
    a_move_that_does_not_fit();
    if (failures == 0) std::printf("ui_host_data: OK\n");
    return failures == 0 ? 0 : 1;
}
