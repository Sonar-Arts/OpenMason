// The Lua code-behind of one open document (docs/ui-program/ui-scripting.md) and its compiled behaviour graphs
// (ui-graphs.md section 7): one sandboxed state per document, one environment for the screen's module and one for that
// of every component instance.
//
// The host drives it next to the session, in this order:
//   load, Session::bind with converters(), attach, open;
//   each frame Session::advance, update, Session::layout, settle, and Session::update again when that changed something;
//   Session::reload, reload;   close, Session::close.
// It must live as long as the session. Everything runs on the session's thread, inside those calls and inside input.
//
// Nothing a script does gets out: an error, a missed deadline or a spent budget takes back what the failing call wrote
// and started, disables what failed and is reported.
#pragma once

#include "session.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mason::ui {

class LuaState;
struct LuaValues;

struct ScriptOptions {
    std::size_t memory_limit = std::size_t{16} << 20;
    double deadline_ms = 100;        // of Lua time in one call
    int64_t instruction_budget = 0;  // per call, exact; 0: off, as it doubles what a call costs
    bool graph_debug = false;        // graphs come compiled with trace calls: there is a debugger
    bool random_hash_seed = false;   // for documents the host did not write; else pairs() repeats from run to run
};

// What only the host can do. Whatever is unset does nothing; what one throws, the script gets as an error.
struct ScriptHost {
    // The source of a shared script the document declares; none when it cannot be resolved.
    std::function<std::optional<std::string>(const std::string& id)> script;
    // The document's graphs in order, compiled: [{id, lua, problems: [{severity: "error" | "warning" | "info", node,
    // message}]}]; no `lua` when it has errors. "info" is about the graph as a whole.
    std::function<Value(const Document& document)> graphs;
    std::function<void(const std::string& id, const Value& options)> play_sound;
    std::function<bool(const std::string& target, const Value& arguments)> navigate;  // false: there is no such target
    std::function<void()> request_close;  // may close this runtime: it waits for the running script
    std::function<void(Diagnostic::Severity, const std::string& line)> log;  // errors, warnings, and what scripts print
};

enum class ScriptCode {
    kUnavailable, kApiVersion, kSyntax, kRuntime, kDeadline, kMemory, kBudget, kHandlerDisabled, kModuleNotFound, kUndeclaredModule,
    kBinaryScript, kUnknownApi, kTaskCancelled, kGraphInvalid,
};
std::string_view name(ScriptCode code);  // "HANDLER_DISABLED"

struct ScriptDiagnostic {
    Diagnostic::Severity severity = Diagnostic::Severity::kError;
    ScriptCode code = ScriptCode::kRuntime;
    std::string chunk;  // "pause.lua", "stonebreak:ui/scripts/common", "behaviors.graph.lua"
    int line = 0;       // 0: unknown
    std::string element, message;  // the message may go on with a traceback
    std::string node;   // the graph node it comes from: "behaviors#count", "behaviors#fn:f/print"

    std::string text() const;  // in one line
};

// Reads "chunk:12:" at the start of a Lua message.
std::optional<std::pair<std::string, int>> location_of(std::string_view message);
// Why `source` is not valid Lua, as "chunk:line: message"; empty when it is.
std::string script_error(std::string_view source, const std::string& chunk);

struct ConsoleEntry {
    double time;
    Diagnostic::Severity level;
    std::string source, message;
};

// What a canvas shows this frame; stays valid until its script runs again.
struct CanvasView {
    std::span<const float> floats;
    std::span<const std::string> strings, textures;  // what commands name by index
};

class ScriptRuntime;

// Debug-compiled graphs: what ran, with which values, and breakpoints. A node is named as in the source map.
class GraphDebugger {
public:
    struct Hit {
        double time = 0;  // of the last one
        int64_t count = 0;
    };
    struct Paused {
        std::string graph, node, context;
    };

    explicit GraphDebugger(ScriptRuntime& runtime) : runtime_(runtime) {}

    std::set<std::string, std::less<>> breakpoints;    // "graph#node"; they only pause where a script may wait
    std::map<std::string, Hit, std::less<>> hits;      // by "graph#node"
    std::map<std::string, Value, std::less<>> values;  // the last one, by "graph#node.port"
    std::deque<std::string> trace;                     // recent hits, oldest first
    std::size_t trace_limit = 200;

    const std::map<int64_t, Paused>& paused() const { return paused_; }  // by the token to resume
    bool resume(int64_t token);  // goes on in the next update
    void resume_all();
    void clear_history();

private:
    friend class ScriptRuntime;
    ScriptRuntime& runtime_;
    std::map<int64_t, Paused> paused_;
    std::map<int64_t, int> contexts_;  // of the paused tasks
};

class ScriptRuntime {
public:
    static constexpr std::size_t kMaxHandles = 4096;       // unsettled ones of one environment: actions, timers, animations
    static constexpr std::size_t kMaxWatches = 1024;
    static constexpr std::size_t kMaxHandlers = 4096;
    static constexpr std::size_t kMaxScopeChanges = 1024;  // applied at once; the others wait for the next occasion

    // Throws std::invalid_argument for limits that make no sense.
    ScriptRuntime(Session& session, ScriptHost host, ScriptOptions options = {});
    ~ScriptRuntime();
    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    void load();    // the modules' top level, where they declare converters
    Converters converters();  // those the scripts declared; null for other names
    void attach();  // scripts may use the session's data, actions and focus from here on
    void open();    // on_open: components first, then the screen
    void update(double seconds);
    void settle();  // starts and stops the scripts of component instances that came, went or show another item
    void reload();  // swaps in the modules of the session's document; one that does not compile keeps its last version
    void close();   // on_close, then everything ends. During a script's call this and reload wait until it returned.

    bool scripted() const { return lua_ != nullptr; }
    bool closed() const { return closed_ || close_deferred_; }  // or about to
    const std::deque<ScriptDiagnostic>& diagnostics() const { return diagnostics_; }  // the last 200
    const std::deque<ConsoleEntry>& console() const { return console_; }  // the last 500
    int console_revision() const { return console_revision_; }  // changes with it
    void clear_console();
    GraphDebugger* debugger() { return debugger_ ? &*debugger_ : nullptr; }
    std::optional<CanvasView> canvas(std::string_view key) const;  // none: no script draws it

    double time() const { return time_; }  // since load
    std::vector<std::string> modules() const;  // what runs: "chunk" or "chunk@instance"
    std::map<std::string, std::string> graph_sources() const;  // the Lua of running graphs by "id" or "id@instance"
    std::size_t memory_used() const;
    std::size_t memory_peak() const;
    std::size_t pending() const { return actions_.size() + timers_.size() + settlements_.size(); }  // awaited
    int64_t calls() const { return calls_; }  // into Lua, and the time they took
    int64_t call_ns() const { return call_ns_; }
    int64_t last_update_ns() const { return last_update_ns_; }

private:
    friend class GraphDebugger;
    struct Context;  // one environment
    struct Canvas;
    using ContextPtr = std::shared_ptr<Context>;
    using Severity = Diagnostic::Severity;
    using Origin = std::variant<int, std::string>;  // what ran: a handler, or a hook by name

    // --- Lifecycle (script.cpp) ---
    template <typename Fn>
    void enter(Fn&& run);  // one more call on the stack that may run Lua
    void leave();          // the last one does what waited for it
    void close_now();
    void reload_now();
    void check_epoch();
    std::vector<ContextPtr> discover();
    ContextPtr new_context(const std::string& scope_key, const std::string& root_key, std::shared_ptr<const Document> document);
    void start(const std::vector<ContextPtr>& found);
    bool api_supported(const Context* c);
    void create(const ContextPtr& c);
    void open(Context& c);
    void close_hooks(Context& c);
    void close(Context& c);
    void end(Context& c);
    void restart(const ContextPtr& old);
    void reload(Context& c);
    void reload_module(Context& c);
    void take_hooks(Context& c, const Value& hooks);
    void release_bindings(Context& c);
    void install_input_hook(const ContextPtr& c);
    void remove_input_hook(Context& c);
    Value bind_canvases(Context& c);
    Context* owner_of(std::string_view key) const;
    ContextPtr find(int id) const;
    ContextPtr live(std::string_view instance) const;

    struct ScopeChange {
        enum class Kind { kAdded, kRemoved, kRecycled } kind;
        std::vector<std::string> instances;
        std::shared_ptr<const Document> document;
    };
    void queue(ScopeChange change);
    void apply_scope_changes();
    bool add_scope(const std::string& key, const std::shared_ptr<const Document>& document);

    // --- Graphs (script_graphs.cpp) ---
    struct Graph;
    void load_graphs(Context& c);
    std::vector<Graph> compiled_graphs(Context& c);
    void run_graph_hook(Context& c, const Graph& g, const char* hook);
    void open_graphs(Context& c);
    std::string graph_node_at(const Context& c, std::string_view text) const;  // of the first graph frame in a traceback

    // --- Calls into Lua (script.cpp) ---
    // What came after the leading `ok`, as sent; none when it failed: reported, taken back, the culprit disabled.
    std::optional<Value> dispatch(Context& c, const LuaValues& arguments, const Origin& origin, bool journaled);
    void fail(Context& c, int status, const std::string& message, const Origin& origin);
    void disable(Context& c, const Origin& origin, ScriptCode code);
    void drop(const Context& c, int id, const char* what);
    void on_event(const ContextPtr& c, int handler, Event& e);
    void on_input(const ContextPtr& c, Event& e);
    void signal(const std::string& instance, const std::string& name, const Value& arguments);
    Value convert(Context& c, const std::string& name, bool back, const Value& value);

    // What the running call wrote and started, to take back when it fails. Calls nest.
    void undo_with(std::function<void()> undo) { if (!journal_marks_.empty()) journal_.push_back(std::move(undo)); }
    void journal(const Element& e, std::function<void(Element&)> undo);
    void begin_journal() { journal_marks_.push_back(journal_.size()); }
    void end_journal(bool keep);

    // --- What settles later (script.cpp) ---
    int64_t new_token() { return next_token_++; }
    void deliver(int64_t started);
    void cancel_pending();
    Listener animation_listener(const ContextPtr& c);
    void add_timer(Context& c, int64_t token, double seconds);
    void settle_paused(int context, int64_t token);

    // --- Reporting (script_report.cpp) ---
    void report(Severity severity, ScriptCode code, const Context* c, const std::string& element, const std::string& message);
    void record(const Context* c, ScriptDiagnostic d);
    void print(Severity level, std::string source, std::string message);

    // --- What scripts ask for (script_ops.cpp) ---
    struct Args;
    struct Op;
    static const std::map<std::string_view, Op>& ops();
    void run_op(int context, const std::vector<Value>& sent, LuaValues& out);
    Element& element(const Context& c, const std::string& key);  // throws for one it may not reach
    std::vector<Element*> query(const Context& c, const Args& a, bool first);
    void set_prop(const Context& c, const Args& a);
    void clear_prop(Element& e, const std::string& property);
    void journal_prop(const Element& e, const std::string& property);
    void write_style(Element& e, const std::string& property, const Value& value);  // null clears
    template <typename Wanted>
    void change_class(const Context& c, const Args& a, Wanted&& wanted);
    void set_enabled(Element& e, bool on);
    void on(const ContextPtr& c, const Args& a);
    void off(Context& c, int id);
    void emit(const Context& c, const Args& a);
    Scope& scope() const;  // throws for an unbound document
    CallSite site(const Context& c, const Value* traceback) const;
    void watch(const ContextPtr& c, const Args& a);
    void unwatch(Context& c, int id);
    void admit_handle(const Context& c) const;  // throws past the limit
    int64_t invoke(const ContextPtr& c, const Args& a);
    void declare_converter(const ContextPtr& c, const Args& a);
    int64_t animate(const ContextPtr& c, const Args& a, int64_t (ScriptRuntime::*begin)(const ContextPtr&, const Args&));
    void own_animation(Context& c, int64_t token);
    std::string clock_of(const Value& options);
    int64_t tween(const ContextPtr& c, const Args& a);
    int64_t play(const ContextPtr& c, const Args& a);
    std::vector<int64_t> animations(const Context& c, const Args& a) const;
    std::pair<std::string, std::string> module(const Context& c, const std::string& name);  // source and chunk name
    Canvas& own_canvas(const Context& c, const Args& a);
    std::optional<int64_t> trace_hit(const Context& c, const Args& a);

    Session& session_;
    const ScriptHost host_;
    const ScriptOptions options_;
    std::optional<GraphDebugger> debugger_;
    std::unique_ptr<LuaState> lua_;
    int factory_ = 0, dispatch_ = 0;
    std::vector<ContextPtr> contexts_;
    int next_context_ = 1, next_canvas_ = 1;
    std::map<std::string, std::shared_ptr<Canvas>, std::less<>> canvases_;  // what the painter reads
    std::vector<std::shared_ptr<Canvas>> buffers_;  // every one bound, for as long as its context lives

    bool attached_ = false, opened_ = false, closed_ = false, refused_ = false;
    int entries_ = 0;  // on the stack
    int pure_ = 0;     // converters among them
    bool close_deferred_ = false, reload_deferred_ = false, scopes_deferred_ = false;
    std::deque<ScopeChange> scope_changes_;
    std::string current_element_;  // whose handler runs
    std::string last_failure_;

    struct Action {
        ContextPtr context;
        CallPtr call;
    };
    struct Settlement {
        ContextPtr context;
        int64_t token;
        const char* status;
        Value value;
        int64_t generation;
    };
    struct AnimationEvent {
        ContextPtr context;
        int64_t token;
        std::string name;
        int64_t generation;
    };
    struct WatchChange {
        ContextPtr context;
        int id;
        DataState state;
    };
    int64_t generation_ = 0, next_token_ = 1, epoch_ = 0;
    double time_ = 0;
    std::map<int64_t, Action> actions_;  // still running
    std::map<std::pair<double, int64_t>, ContextPtr> timers_;  // by due time, then token
    std::deque<Settlement> settlements_;
    std::deque<AnimationEvent> animation_events_;
    std::vector<WatchChange> watch_changes_;  // one per watch, in the order they first changed

    struct SignalListener {
        std::string instance, signal;
        ContextPtr context;
        int id;
    };
    std::vector<SignalListener> signal_listeners_;

    std::vector<std::function<void()>> journal_;
    std::vector<std::size_t> journal_marks_;

    std::deque<ScriptDiagnostic> diagnostics_;
    std::deque<ConsoleEntry> console_;
    int console_revision_ = 0;
    int64_t calls_ = 0, call_ns_ = 0, last_update_ns_ = 0;
};

}  // namespace mason::ui
