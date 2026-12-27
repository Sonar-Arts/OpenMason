// The life of a document's scripts, their calls into Lua, and what settles later.
#include "script_context.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>

// prelude.lua, compiled in (native/ui/CMakeLists.txt).
extern const unsigned char mason_ui_prelude[];
extern const unsigned long mason_ui_prelude_size;

namespace mason::ui {

namespace {

constexpr int kUiApi = 1;
// What on_input hears, before the elements do.
constexpr EventType kRawInput[] = {EventType::kKeyDown, EventType::kKeyUp, EventType::kTextInput, EventType::kNavigate, EventType::kSubmit,
    EventType::kCancel, EventType::kPointerDown, EventType::kPointerUp, EventType::kWheel};

int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool truthy(const Value& v) { return !v.is_null() && (v.boolean() == nullptr || *v.boolean()); }

int as_int(const Value& v) {
    const double* n = v.number();
    if (n == nullptr || std::isnan(*n)) return 0;
    return static_cast<int>(std::clamp<double>(*n, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

ScriptCode code_of(int status, const std::string& message, bool loading) {
    if (status == CL_ERR_DEADLINE) return ScriptCode::kDeadline;
    if (status == CL_ERR_MEM) return ScriptCode::kMemory;
    if (status == CL_ERR_BUDGET) return ScriptCode::kBudget;
    if (status == CL_ERR_SYNTAX) return ScriptCode::kSyntax;
    if (message.contains("not enough memory")) return ScriptCode::kMemory;
    if (message.contains("deadline exceeded")) return ScriptCode::kDeadline;
    if (message.contains("instruction budget")) return ScriptCode::kBudget;
    return loading && !message.contains("stack traceback") ? ScriptCode::kSyntax : ScriptCode::kRuntime;
}

// "watch:12" with prefix "watch:" -> 12.
std::optional<int> numbered(const std::string& origin, std::string_view prefix) {
    return origin.starts_with(prefix) ? std::optional(std::stoi(origin.substr(prefix.size()))) : std::nullopt;
}

}  // namespace

ScriptRuntime::ScriptRuntime(Session& session, ScriptHost host, ScriptOptions options)
    : session_(session), host_(std::move(host)), options_(options) {
    if (!(options.deadline_ms > 0) || options.instruction_budget < 0) throw std::invalid_argument("invalid script limits");
    if (options.graph_debug) debugger_.emplace(*this);
}

ScriptRuntime::~ScriptRuntime() {
    close();
    for (const ContextPtr& c : contexts_) c->converters.clear();  // they hold their context
}

// --- Entries ------------------------------------------------------------------------------------------------------

template <typename Fn>
void ScriptRuntime::enter(Fn&& run) {
    entries_++;
    try {
        run();
    } catch (...) {
        leave();
        throw;
    }
    leave();
}

void ScriptRuntime::leave() {
    if (--entries_ > 0) return;
    if (std::exchange(close_deferred_, false)) {
        reload_deferred_ = false;
        close_now();
    } else if (std::exchange(reload_deferred_, false)) {
        reload();
    } else if (std::exchange(scopes_deferred_, false)) {
        settle();
    }
}

// --- What hosts call -------------------------------------------------------------------------------------------------

void ScriptRuntime::load() {
    session_.ui.hooks.scope_added = [this](const std::string& key, const std::shared_ptr<const Document>& document) {
        queue({ScopeChange::Kind::kAdded, {key}, document});
    };
    session_.ui.hooks.scope_removed = [this](const std::string& key) { queue({ScopeChange::Kind::kRemoved, {key}, nullptr}); };
    session_.scopes_recycled = [this](const std::vector<std::string>& instances) { queue({ScopeChange::Kind::kRecycled, instances, nullptr}); };
    const std::vector<ContextPtr> found = discover();
    if (!found.empty() && api_supported(nullptr)) enter([&] { start(found); });
}

Converters ScriptRuntime::converters() {
    return [this](const std::string& name) -> std::shared_ptr<const Converter> {
        for (const ContextPtr& c : contexts_) if (const auto it = c->converters.find(name); it != c->converters.end()) return it->second;
        return nullptr;
    };
}

void ScriptRuntime::attach() {
    attached_ = true;
    epoch_ = session_.scope == nullptr ? 0 : session_.scope->epoch();
}

void ScriptRuntime::open() {
    if (opened_ || closed()) return;
    enter([&] {
        apply_scope_changes();  // rows the binder built: they open below, in order
        opened_ = true;
        for (std::size_t i = contexts_.size(); i-- > 0 && !close_deferred_ && lua_;) open(*contexts_[i]);
    });
}

void ScriptRuntime::update(double seconds) {
    if (closed()) return;
    time_ += seconds;
    if (!lua_ && scope_changes_.empty()) return;
    const int64_t started = now_ns();
    enter([&] {
        apply_scope_changes();
        if (!lua_) return;
        check_epoch();
        while (!timers_.empty() && timers_.begin()->first.first <= time_) {
            const auto timer = timers_.extract(timers_.begin());
            settlements_.push_back({timer.mapped(), timer.key().second, "ok", {}, generation_});
        }
        deliver(started);
        for (std::size_t i = 0; i < contexts_.size() && !close_deferred_; i++) {
            Context& c = *contexts_[i];
            if (c.has_update && !c.closed) dispatch(c, LuaValues(c.id, kUpdate, seconds), "update", true);
        }
        for (const auto& canvas : buffers_) if (const Element* e = session_.ui.find(canvas->key)) session_.ui.repaint(e->bounds);
    });
    last_update_ns_ = now_ns() - started;
}

void ScriptRuntime::settle() {
    if (closed() || scope_changes_.empty()) return;
    if (entries_ > 0) scopes_deferred_ = true;
    else enter([&] { apply_scope_changes(); });
}

void ScriptRuntime::reload() {
    if (closed()) return;
    if (entries_ > 0) reload_deferred_ = true;
    else enter([&] { reload_now(); });
}

void ScriptRuntime::close() {
    if (closed()) return;
    if (entries_ > 0) close_deferred_ = true;
    else close_now();
}

std::optional<CanvasView> ScriptRuntime::canvas(std::string_view key) const {
    const auto it = canvases_.find(key);
    if (it == canvases_.end()) return std::nullopt;
    const Canvas& c = *it->second;
    return CanvasView{std::span(c.data).first(static_cast<std::size_t>(lua_->cursor(c.buffer))), c.strings, c.textures};
}

std::vector<std::string> ScriptRuntime::modules() const {
    std::vector<std::string> out;
    for (const ContextPtr& c : contexts_) {
        if (c->loaded && !c->module().empty()) out.push_back(c->at_instance(Context::chunk_of(c->module())));
        for (const Graph& g : c->graphs) if (g.loaded) out.push_back(c->at_instance(g.chunk));
    }
    return out;
}

std::map<std::string, std::string> ScriptRuntime::graph_sources() const {
    std::map<std::string, std::string> out;
    for (const ContextPtr& c : contexts_) for (const Graph& g : c->graphs) if (g.loaded) out[c->at_instance(g.id)] = *g.lua;
    return out;
}

std::size_t ScriptRuntime::memory_used() const { return lua_ ? lua_->memory_used() : 0; }
std::size_t ScriptRuntime::memory_peak() const { return lua_ ? lua_->memory_peak() : 0; }

// --- Environments -------------------------------------------------------------------------------------------------------

// One for the screen and one for every component instance, as far as they have code-behind or graphs.
std::vector<ScriptRuntime::ContextPtr> ScriptRuntime::discover() {
    std::vector<ContextPtr> out;
    const auto add = [&](const std::string& scope_key, const std::string& root_key, const std::shared_ptr<const Document>& d) {
        if (d != nullptr && (!d->code_behind.empty() || d->has_graphs)) out.push_back(new_context(scope_key, root_key, d));
    };
    add("", session_.ui.root().key, session_.ui.document());
    const auto& component = session_.ui.context().component;
    for (const Element* e : session_.ui.elements()) if (e->is("Instance") && e->node->instance && component) add(e->key, e->key, component(e->node->instance->component));
    return out;
}

ScriptRuntime::ContextPtr ScriptRuntime::new_context(const std::string& scope_key, const std::string& root_key, std::shared_ptr<const Document> document) {
    return std::make_shared<Context>(Context{this, next_context_++, scope_key, root_key, std::move(document), session_.motion.animator.new_owner()});
}

ScriptRuntime::ContextPtr ScriptRuntime::find(int id) const {
    const auto it = std::ranges::find(contexts_, id, [](const ContextPtr& c) { return c->id; });
    return it == contexts_.end() ? nullptr : *it;
}

ScriptRuntime::ContextPtr ScriptRuntime::live(std::string_view instance) const {
    const auto it = std::ranges::find_if(contexts_, [&](const ContextPtr& c) { return !c->closed && c->scope_key == instance; });
    return it == contexts_.end() ? nullptr : *it;
}

bool ScriptRuntime::api_supported(const Context* c) {
    if (refused_) return false;
    const int api = session_.ui.document()->ui_api;
    refused_ = api > kUiApi;
    if (refused_) {
        report(Severity::kError, ScriptCode::kApiVersion, c, "", "document targets ui API " + std::to_string(api) + "; this host implements "
            + std::to_string(kUiApi) + ": code-behind not run");
    }
    return !refused_;
}

void ScriptRuntime::start(const std::vector<ContextPtr>& found) {
    auto lua = std::make_unique<LuaState>(options_.memory_limit, options_.random_hash_seed ? std::optional<uint32_t>(std::random_device{}()) : std::nullopt,
        options_.instruction_budget, options_.deadline_ms, [this](int context, const std::vector<Value>& sent, LuaValues& out) { run_op(context, sent, out); });
    if (lua->run({reinterpret_cast<const char*>(mason_ui_prelude), mason_ui_prelude_size}, "=prelude.lua") != CL_OK) {
        throw std::runtime_error("ui prelude failed: " + lua->last_error());
    }
    factory_ = lua->function("__cenda_ui_factory");
    dispatch_ = lua->function("__cenda_ui_dispatch");
    lua->run("__cenda_ui_factory = nil __cenda_ui_dispatch = nil", "=prelude");
    if (factory_ <= 0 || dispatch_ <= 0) throw std::runtime_error("ui prelude did not define its entry points");
    lua_ = std::move(lua);
    for (const ContextPtr& c : found) {
        contexts_.push_back(c);
        create(c);
    }
}

void ScriptRuntime::create(const ContextPtr& context) {
    Context& c = *context;
    c.environment = lua_->new_environment();
    if (c.environment <= 0) return report(Severity::kError, ScriptCode::kMemory, &c, "", "cannot create a script environment: " + lua_->last_error());
    lua_->register_host(c.environment, "__h", c.id);
    LuaValues setup(c.id);
    setup.add_ref(c.environment);
    setup.add(Object{{"document", c.document->id}, {"key", c.scope_key}, {"root", c.root_key}});
    if (lua_->call(factory_, setup) != CL_OK) {
        const std::string problem = lua_->last_error();
        return report(Severity::kError, code_of(CL_ERR_RUN, problem, true), &c, "", "script context setup failed: " + problem);
    }
    c.created = true;
    std::optional<std::pair<std::string, std::string>> code;
    if (!c.module().empty()) {
        try {
            code = module(c, c.module());
        } catch (const ModuleError& e) {
            report(Severity::kError, e.code, &c, "", e.what());
        }
    }
    if (code || c.module().empty()) {
        if (code) c.source = code->first;
        const LuaValues call(c.id, kLoad, code ? Value(code->first) : Value(), code ? Value(code->second) : Value(), bind_canvases(c));
        if (const auto hooks = dispatch(c, call, "load", false)) take_hooks(c, *hooks);
    }
    load_graphs(c);
}

void ScriptRuntime::take_hooks(Context& c, const Value& hooks) {
    c.loaded = true;
    const auto has = [&](const char* hook) { const Value* f = hooks.field(hook); return f != nullptr && f->is_true(); };
    c.has_open = has("on_open");
    c.has_close = has("on_close");
    c.script_update = has("update");
    c.has_input = has("on_input");
    c.refresh_update();
}

void ScriptRuntime::open(Context& c) {
    if (c.closed || !c.created) return;
    if (c.loaded) {
        install_input_hook(find(c.id));
        if (c.has_open) dispatch(c, LuaValues(c.id, kOpen), "on_open", true);
    }
    open_graphs(c);
}

// on_close of its graphs, then of its module, which also ends every task: their <close> handlers run while Lua lives.
void ScriptRuntime::close_hooks(Context& c) {
    for (const Graph& g : c.graphs) if (g.loaded && g.has_close) run_graph_hook(c, g, "on_close");
    dispatch(c, LuaValues(c.id, kClose), "on_close", false);
}

void ScriptRuntime::close(Context& c) {
    if (c.created && !c.closed) close_hooks(c);
    if (debugger_) {
        std::erase_if(debugger_->contexts_, [&](const auto& paused) { return paused.second == c.id && debugger_->paused_.erase(paused.first) > 0; });
    }
    release_bindings(c);
    c.closed = true;
    for (const auto& [key, canvas] : c.canvases) {
        canvases_.erase(key);
        std::erase(buffers_, canvas);
    }
    if (c.environment > 0) lua_->release(c.environment);
    c.converters.clear();  // they hold their context
}

// For good, with its animations and what it waits for.
void ScriptRuntime::end(Context& c) {
    session_.motion.animator.clear(c.owner);
    const auto of_c = [&](const auto& x) { return x.context.get() == &c; };
    std::vector<CallPtr> calls;
    std::erase_if(actions_, [&](const auto& a) {
        if (a.second.context.get() != &c) return false;
        calls.push_back(a.second.call);
        return true;
    });
    for (const CallPtr& call : calls) session_.scope->cancel(call);
    std::erase_if(timers_, [&](const auto& t) { return t.second.get() == &c; });
    std::erase_if(settlements_, of_c);
    std::erase_if(animation_events_, of_c);
    c.live.clear();
    close(c);
}

void ScriptRuntime::release_bindings(Context& c) {
    for (const auto& [id, h] : c.handlers) session_.input.events.off(h.key, h.registration);
    c.handlers.clear();
    for (const auto& [id, w] : c.watches) session_.scope->unwatch(w);
    c.watches.clear();
    std::erase_if(signal_listeners_, [&](const SignalListener& l) { return l.context.get() == &c; });
    c.signals.clear();
    remove_input_hook(c);
    std::erase_if(watch_changes_, [&](const WatchChange& w) { return w.context.get() == &c; });
}

void ScriptRuntime::install_input_hook(const ContextPtr& c) {
    if (!c->has_input || !c->input_hooks.empty()) return;
    const Element* root = session_.ui.find(c->root_key);
    if (root == nullptr) return;
    for (const EventType t : kRawInput) {
        c->input_hooks.push_back(session_.input.events.on(*root, t, [c](Event& e) { if (c->runtime != nullptr) c->runtime->on_input(c, e); }, true));
    }
}

void ScriptRuntime::remove_input_hook(Context& c) {
    for (const int id : std::exchange(c.input_hooks, {})) session_.input.events.off(c.root_key, id);
}

// --- Canvases -------------------------------------------------------------------------------------------------------------

// Gives every canvas this environment draws, and has none yet, its buffer: {element: the name of its global}.
Value ScriptRuntime::bind_canvases(Context& c) {
    Object out;
    for (const Element* e : session_.ui.elements()) {
        if (!e->is("Canvas") || !c.in_scope(e->key) || owner_of(e->key) != &c || c.canvases.contains(e->key)) continue;
        const double* capacity = e->prop("capacity").number();
        const auto canvas = std::make_shared<Canvas>(Canvas{e->key});
        canvas->data.resize(static_cast<std::size_t>(std::clamp(capacity == nullptr ? 32768.0 : *capacity, 64.0, 4194304.0)));
        const std::string global = "__cv" + std::to_string(next_canvas_++);
        canvas->buffer = lua_->bind_buffer(c.environment, global, canvas->data);
        c.canvases[e->key] = canvas;
        buffers_.push_back(canvas);
        canvases_[e->key] = canvas;
        session_.ui.repaint(e->bounds);
        out.emplace_back(e->key, global);
    }
    return out;
}

// The innermost environment around an element.
ScriptRuntime::Context* ScriptRuntime::owner_of(std::string_view key) const {
    Context* best = nullptr;
    for (const ContextPtr& c : contexts_) {
        if (!c->closed && c->in_scope(key) && (best == nullptr || c->scope_key.size() > best->scope_key.size())) best = c.get();
    }
    return best;
}

// --- Component instances that come and go ------------------------------------------------------------------------------------

void ScriptRuntime::queue(ScopeChange change) {
    if (closed_) return;
    scope_changes_.push_back(std::move(change));
    if (entries_ > 0) scopes_deferred_ = true;
}

void ScriptRuntime::apply_scope_changes() {
    std::set<std::string> fresh;
    for (std::size_t n = 0; n < kMaxScopeChanges && !closed() && !scope_changes_.empty(); n++) {
        const ScopeChange change = std::move(scope_changes_.front());
        scope_changes_.pop_front();
        for (const std::string& key : change.instances) {
            const ContextPtr c = change.kind == ScopeChange::Kind::kAdded ? nullptr : live(key);
            if (change.kind == ScopeChange::Kind::kAdded) {
                if (add_scope(key, change.document)) fresh.insert(key);
            } else if (c != nullptr && change.kind == ScopeChange::Kind::kRemoved) {
                end(*c);
                std::erase(contexts_, c);
            } else if (c != nullptr && !fresh.contains(key)) {
                restart(c);
            }
        }
    }
    if (scope_changes_.empty()) scopes_deferred_ = false;
}

bool ScriptRuntime::add_scope(const std::string& key, const std::shared_ptr<const Document>& document) {
    if (key.empty() || session_.ui.find(key) == nullptr || (document->code_behind.empty() && !document->has_graphs) || live(key) != nullptr) return false;
    const ContextPtr c = new_context(key, key, document);
    if (!lua_) {  // the first scripts of a document that had none
        if (!api_supported(c.get())) return false;
        start({c});
    } else {
        contexts_.push_back(c);
        create(c);
    }
    if (opened_ && !c->closed) open(*c);
    return true;
}

// The next item of a list row must not see anything of the last one: a new environment takes the old one's place.
void ScriptRuntime::restart(const ContextPtr& old) {
    end(*old);
    const ContextPtr c = new_context(old->scope_key, old->root_key, old->document);
    *std::ranges::find(contexts_, old) = c;
    create(c);
    if (opened_ && !c->closed) open(*c);
}

// --- Reload and close ------------------------------------------------------------------------------------------------------------

void ScriptRuntime::reload_now() {
    scope_changes_.clear();  // discover() sees the tree as it is now
    scopes_deferred_ = false;
    generation_++;
    cancel_pending();
    for (const ContextPtr& c : contexts_) session_.motion.animator.clear(c->owner);
    if (lua_) {
        for (const ContextPtr& c : contexts_) {
            release_bindings(*c);
            dispatch(*c, LuaValues(c->id, kCancelAll), "reload", false);
        }
    }
    const std::vector<ContextPtr> found = discover();
    if (!lua_) {
        if (found.empty()) return;
        start(found);
        if (std::exchange(opened_, false)) open();
        return;
    }
    std::vector<ContextPtr> old = contexts_, next;
    for (const ContextPtr& f : found) {
        const auto same = std::ranges::find_if(old, [&](const ContextPtr& c) { return c->scope_key == f->scope_key && c->module() == f->module(); });
        next.push_back(same == old.end() ? f : *same);
        if (same == old.end()) continue;
        old.erase(same);
        next.back()->document = f->document;
        if (next.back()->environment <= 0) create(next.back());
        else reload(*next.back());
    }
    for (const ContextPtr& gone : old) close(*gone);
    contexts_ = std::move(next);
    for (const ContextPtr& c : std::vector(contexts_)) {
        if (c->created || c->environment != 0) continue;
        create(c);
        if (opened_) open(*c);
    }
}

void ScriptRuntime::reload(Context& c) {
    reload_module(c);
    load_graphs(c);
    if (opened_) open_graphs(c);
}

// The environment and so its globals stay; on_reload, else on_open, takes the document up again.
void ScriptRuntime::reload_module(Context& c) {
    const auto run = [&](const Value& source, const Value& chunk, const Value& canvases) {
        const auto hooks = dispatch(c, LuaValues(c.id, kReload, source, chunk, canvases), "load", true);
        if (hooks) take_hooks(c, *hooks);
        return hooks.has_value();
    };
    if (c.module().empty()) {
        run({}, {}, bind_canvases(c));
        return;
    }
    std::pair<std::string, std::string> code;
    try {
        code = module(c, c.module());
    } catch (const ModuleError& e) {
        report(Severity::kError, e.code, &c, "", std::string(e.what()) + " (the previous version keeps running)");
        if (!c.source) return;
        code = {*c.source, Context::chunk_of(c.module())};
    }
    bool runs = run(code.first, code.second, bind_canvases(c));
    if (runs) c.source = code.first;
    else if (c.source && *c.source != code.first) runs = run(*c.source, Context::chunk_of(c.module()), Object());  // so that its handlers come back
    if (runs) install_input_hook(find(c.id));
}

void ScriptRuntime::close_now() {
    if (closed_) return;
    if (lua_) {
        // The close counts as requested already: a script asking for it again from on_close gets nothing more.
        entries_++;
        close_deferred_ = true;
        for (const ContextPtr& c : contexts_) if (c->created && !c->closed) close_hooks(*c);
        entries_--;
        close_deferred_ = false;
    }
    closed_ = true;
    session_.ui.hooks.scope_added = nullptr;
    session_.ui.hooks.scope_removed = nullptr;
    session_.scopes_recycled = nullptr;
    scope_changes_.clear();
    cancel_pending();
    for (const ContextPtr& c : contexts_) {
        session_.motion.animator.clear(c->owner);
        release_bindings(*c);
        c->closed = true;
        c->runtime = nullptr;
    }
    canvases_.clear();
    lua_.reset();
    buffers_.clear();
}

// --- Calls into Lua -----------------------------------------------------------------------------------------------------------------

std::optional<Value> ScriptRuntime::dispatch(Context& c, const LuaValues& arguments, const Origin& origin, bool journaled) {
    if (!lua_) return std::nullopt;
    const int64_t started = now_ns();
    if (journaled) begin_journal();
    std::array<Value, 4> results;
    const int status = lua_->call(dispatch_, arguments, &results);
    calls_++;
    call_ns_ += now_ns() - started;
    if (status == CL_OK && truthy(results[0])) {
        if (journaled) end_journal(true);
        return std::move(results[1]);
    }
    const std::string message = status != CL_OK ? lua_->last_error() : results[1].string() == nullptr ? "script error" : *from_lua(results[1]).string();
    if (journaled) end_journal(false);
    const Value& culprit = results[2];
    fail(c, status, message, culprit.number() != nullptr ? Origin(as_int(culprit)) : culprit.string() != nullptr ? Origin(*culprit.string()) : origin);
    return std::nullopt;
}

void ScriptRuntime::fail(Context& c, int status, const std::string& message, const Origin& origin) {
    last_failure_ = message;
    const std::string* hook = std::get_if<std::string>(&origin);
    const ScriptCode code = code_of(status, message, hook != nullptr && *hook == "load");
    const auto h = hook != nullptr ? c.handlers.end() : c.handlers.find(std::get<int>(origin));
    report(Severity::kError, code, &c, h == c.handlers.end() ? std::string() : h->second.key, message);
    disable(c, origin, code);
    if (code == ScriptCode::kMemory) lua_->collect_garbage();
}

// So that it does not fail again every frame.
void ScriptRuntime::disable(Context& c, const Origin& origin, ScriptCode code) {
    if (closed_ || c.closed) return;
    std::string what;
    if (const int* id = std::get_if<int>(&origin)) {
        if (const auto h = c.handlers.extract(*id)) {
            session_.input.events.off(h.mapped().key, h.mapped().registration);
            what = "the " + std::string(name(h.mapped().type)) + " handler on " + h.mapped().key;
        }
        if (const auto l = std::ranges::find_if(signal_listeners_, [&](const SignalListener& s) { return s.context.get() == &c && s.id == *id; }); l != signal_listeners_.end()) {
            what = "the '" + l->signal + "' signal handler on " + l->instance;
            signal_listeners_.erase(l);
            c.signals.erase(*id);
        }
        if (!what.empty()) drop(c, *id, "handler");
    } else {
        const std::string& hook = std::get<std::string>(origin);
        if (hook == "update") {
            c.script_update = false;
            c.refresh_update();
            drop(c, 0, "update");
            what = "update(dt)";
        } else if (const auto graph = numbered(hook, "graph-update:")) {
            for (Graph& g : c.graphs) {
                if (g.index != *graph) continue;
                g.has_update = false;
                what = "the update event of graph " + g.id;
            }
            c.refresh_update();
            drop(c, *graph, "graph-update");
        } else if (const auto custom = numbered(hook, "custom:")) {
            drop(c, *custom, "handler");
            what = "a custom event handler";
        } else if (hook == "on_input") {
            c.has_input = false;
            remove_input_hook(c);
            what = "on_input";
        } else if (const auto watch = numbered(hook, "watch:")) {
            if (const auto w = c.watches.extract(*watch)) session_.scope->unwatch(w.mapped());
            drop(c, *watch, "watch");
            what = "the watch callback";
        } else if (hook.starts_with("converter:")) {
            c.disabled_converters.insert(hook.substr(10));
            what = "converter " + hook.substr(10);
        }
    }
    if (what.empty()) return;
    report(Severity::kWarning, ScriptCode::kHandlerDisabled, &c, "", what + " was disabled after a " + std::string(name(code))
        + " error; the screen keeps its last good state");
}

void ScriptRuntime::drop(const Context& c, int id, const char* what) { lua_->call(dispatch_, LuaValues(c.id, kDropHandler, id, what)); }

void ScriptRuntime::on_event(const ContextPtr& c, int handler, Event& e) {
    if (closed() || c->closed) return;
    const auto h = c->handlers.find(handler);
    enter([&] {
        struct Restore {
            std::string& slot;
            std::string outer;
            ~Restore() { slot = std::move(outer); }
        } const restore{current_element_, std::exchange(current_element_, h == c->handlers.end() ? std::string() : h->second.key)};
        const LuaValues call(c->id, kEvent, handler, event_value(e, session_.ui.metrics().scale()));
        if (const auto flags = dispatch(*c, call, handler, true)) apply_flags(e, as_int(*flags));
    });
}

void ScriptRuntime::on_input(const ContextPtr& c, Event& e) {
    if (closed() || c->closed || !c->has_input) return;
    enter([&] {
        const auto consumed = dispatch(*c, LuaValues(c->id, kInput, event_value(e, session_.ui.metrics().scale())), "on_input", true);
        if (!consumed || !truthy(*consumed)) return;
        e.stop();
        e.prevent();
    });
}

// At once, to everyone listening on that component instance.
void ScriptRuntime::signal(const std::string& instance, const std::string& signal_name, const Value& arguments) {
    const std::vector<SignalListener> now = signal_listeners_;
    for (const SignalListener& l : now) {
        if (l.instance != instance || l.signal != signal_name || l.context->closed) continue;
        if (std::ranges::none_of(signal_listeners_, [&](const SignalListener& s) { return s.context == l.context && s.id == l.id; })) continue;
        dispatch(*l.context, LuaValues(l.context->id, kSignal, l.id, arguments), l.id, true);
    }
}

Value ScriptRuntime::convert(Context& c, const std::string& converter, bool back, const Value& value) {
    std::optional<Value> result;
    pure_++;
    enter([&] {
        try {
            result = dispatch(c, LuaValues(c.id, kConvert, converter, back, value), "converter:" + converter, false);
        } catch (...) {
            pure_--;
            throw;
        }
        pure_--;
    });
    if (!result) throw std::runtime_error(kIllegalState + last_failure_.substr(0, last_failure_.find('\n')));
    try {
        return from_lua(*result);
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument(std::string(kIllegalArgument) + e.what());
    }
}

// --- The journal ---------------------------------------------------------------------------------------------------------------------

void ScriptRuntime::journal(const Element& e, std::function<void(Element&)> undo) {
    undo_with([this, key = e.key, undo = std::move(undo)] { if (Element* now = session_.ui.find(key)) undo(*now); });
}

void ScriptRuntime::end_journal(bool keep) {
    const std::size_t mark = journal_marks_.back();
    journal_marks_.pop_back();
    if (keep) {
        if (journal_marks_.empty()) journal_.clear();
        return;
    }
    while (journal_.size() > mark) {
        const std::function<void()> undo = std::move(journal_.back());
        journal_.pop_back();
        undo();
    }
}

// --- What settles later ----------------------------------------------------------------------------------------------------------------

// The world was left: nobody waits for anything from it any more. Handlers, watches and the modules' state stay.
void ScriptRuntime::check_epoch() {
    if (!attached_ || session_.scope == nullptr || session_.scope->epoch() == epoch_) return;
    epoch_ = session_.scope->epoch();
    generation_++;
    cancel_pending();
    for (const ContextPtr& c : contexts_) if (c->created && !c->closed) dispatch(*c, LuaValues(c->id, kCancelAll), "world change", false);
    report(Severity::kInfo, ScriptCode::kTaskCancelled, nullptr, "", "the host changed worlds: waiting tasks were cancelled");
}

// Results may lead to more (a task that waits again, a watch that acts): a few rounds take them along, the rest comes next
// frame. So does all of it once this frame spent the deadline, which each single call may.
void ScriptRuntime::deliver(int64_t started) {
    const auto budget = static_cast<int64_t>(options_.deadline_ms * 1e6);
    for (int round = 0; round < 8; round++) {
        if (settlements_.empty() && animation_events_.empty() && watch_changes_.empty()) return;
        if (round > 0 && now_ns() - started > budget) return;
        for (std::size_t n = settlements_.size(); n-- > 0;) {
            if (settlements_.empty()) return;
            const Settlement s = std::move(settlements_.front());
            settlements_.pop_front();
            if (closed()) return;
            s.context->live.erase(s.token);
            if (s.generation != generation_ || s.context->closed) continue;
            if (std::string_view(s.status) == "cancelled") {
                report(Severity::kInfo, ScriptCode::kTaskCancelled, s.context.get(), "", "an awaited call was cancelled; its task ends");
            }
            dispatch(*s.context, LuaValues(s.context->id, kSettle, token_value(s.token), s.status, s.value), "task", true);
        }
        for (std::size_t n = animation_events_.size(); n-- > 0;) {
            if (animation_events_.empty()) return;
            const AnimationEvent e = std::move(animation_events_.front());
            animation_events_.pop_front();
            if (closed()) return;
            if (e.generation != generation_ || e.context->closed) continue;
            dispatch(*e.context, LuaValues(e.context->id, kAnimationEvent, token_value(e.token), e.name), "anim:" + std::to_string(e.token), true);
        }
        for (const WatchChange& w : std::exchange(watch_changes_, {})) {
            if (closed()) return;
            if (w.context->closed || !w.context->watches.contains(w.id)) continue;
            dispatch(*w.context, LuaValues(w.context->id, kWatch, w.id, w.state.value, state_name(w.state)), "watch:" + std::to_string(w.id), true);
        }
    }
}

void ScriptRuntime::cancel_pending() {
    if (debugger_) {
        debugger_->paused_.clear();
        debugger_->contexts_.clear();
    }
    const auto running = actions_;
    for (const auto& [token, a] : running) session_.scope->cancel(a.call);
    actions_.clear();
    timers_.clear();
    for (const ContextPtr& c : contexts_) c->live.clear();
    settlements_.clear();
    animation_events_.clear();
    watch_changes_.clear();
}

void ScriptRuntime::add_timer(Context& c, int64_t token, double seconds) {
    c.live.insert(token);
    timers_.emplace(std::pair(time_ + std::max(0.0, seconds), token), find(c.id));
}

Listener ScriptRuntime::animation_listener(const ContextPtr& c) {
    return [c, generation = generation_](int64_t token, Signal signal, const std::string& event) {
        ScriptRuntime* r = c->runtime;
        if (r == nullptr || r->generation_ != generation) return;
        if (signal == Signal::kEvent) r->animation_events_.push_back({c, token, event, generation});
        else r->settlements_.push_back({c, token, signal == Signal::kStopped ? "stopped" : "ok", {}, generation});
    };
}

void ScriptRuntime::settle_paused(int context, int64_t token) {
    if (const ContextPtr c = find(context); c != nullptr && !closed_ && !c->closed) settlements_.push_back({c, token, "ok", {}, generation_});
}

}  // namespace mason::ui
