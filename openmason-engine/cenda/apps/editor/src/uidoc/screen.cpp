#include "uidoc/screen.hpp"

#include "core/log.hpp"
#include "graph.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <regex>
#include <stdexcept>
#include <utility>

#ifdef MASON_EDITOR_PAINT
#include "mason/paint.h"
#include "mason/ui.h"
#endif

namespace mason::editor::uidoc {

// --- The runtime -----------------------------------------------------------------------------------------------------

#ifdef MASON_EDITOR_PAINT

struct Screen::Native {
    Native(Screen& owner, const ui::Value& setup) : screen(owner) {
        if (!paint_problem().empty()) throw std::runtime_error(paint_problem());
        std::vector<std::uint8_t> bytes;
        encode(setup, bytes);
        const mui_host host{this, [](void* user, const char* question, const std::uint8_t* in, std::int64_t length, const std::uint8_t** out) {
                                return static_cast<Native*>(user)->ask(question, in, length, out);
                            }};
        ui = mui_open(bytes.data(), std::ssize(bytes), &host);
        if (ui == nullptr) throw std::runtime_error(mui_last_error());
    }
    ~Native() { mui_close(ui); }
    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    static ui::Value read(const std::uint8_t* bytes, std::int64_t length) {
        if (bytes == nullptr || length <= 0) return {};
        std::size_t at = 0;
        return ui::decode({bytes, static_cast<std::size_t>(length)}, at, ui::kDocumentDepth);
    }

    // Nothing may be thrown through the runtime.
    std::int64_t ask(const char* question, const std::uint8_t* in, std::int64_t length, const std::uint8_t** out) noexcept {
        try {
            const ui::Value v = screen.answer(question, read(in, length));
            if (v.is_null()) return 0;
            answer.clear();
            encode(v, answer);
            *out = answer.data();
            return std::ssize(answer);
        } catch (const std::exception& e) {
            log_error("UI host question '{}' failed: {}", question, e.what());
            return 0;
        }
    }

    static std::int64_t checked(std::int64_t result) {
        if (result == MUI_ERR_ARG) throw std::invalid_argument(mui_last_error());
        if (result < 0) throw std::logic_error(mui_last_error());
        return result;
    }

    ui::Value call(const char* operation, ui::Array arguments) const {
        std::vector<std::uint8_t> in;
        if (!arguments.empty()) encode(std::move(arguments), in);
        const std::uint8_t* out = nullptr;
        const std::int64_t length = checked(mui_call(ui, operation, in.data(), std::ssize(in), &out));
        return read(out, length);
    }
    void frame(double seconds) const { checked(mui_frame(ui, seconds)); }
    void layout(const ui::Metrics& m) const { checked(mui_layout(ui, m.width, m.height, m.ui_scale, m.pixel_ratio)); }
    void paint(mp_surface& surface, float tooltip_scale) const { checked(mui_paint(ui, &surface, tooltip_scale)); }

    Screen& screen;
    mui_instance* ui = nullptr;
    std::vector<std::uint8_t> answer;  // valid until the next question
};

#else

struct Screen::Native {
    Native(Screen&, const ui::Value&) { throw std::runtime_error(paint_problem()); }
    ui::Value call(const char*, const ui::Array&) const { return {}; }
    void frame(double) const {}
    void layout(const ui::Metrics&) const {}
    void paint(mp_surface&, float) const {}
};

#endif

// --- Values ------------------------------------------------------------------------------------------------------------

namespace {

const ui::Value kNothing;
constexpr const char* kSeverities[] = {"ERROR", "WARNING", "INFO"};

const ui::Value& member(const ui::Value& v, std::string_view key) {
    const ui::Value* f = v.field(key);
    return f == nullptr ? kNothing : *f;
}
const ui::Array& items(const ui::Value& v) {
    static const ui::Array kNone;
    return v.array() == nullptr ? kNone : *v.array();
}
const ui::Value& item(const ui::Value& v, std::size_t i) { return i < items(v).size() ? items(v)[i] : kNothing; }
const ui::Object& fields(const ui::Value& v) {
    static const ui::Object kNone;
    return v.object() == nullptr ? kNone : *v.object();
}
std::string text(const ui::Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
double number(const ui::Value& v) { return v.number() == nullptr ? 0 : *v.number(); }
float real(const ui::Value& v) { return static_cast<float>(number(v)); }
template <typename Int = std::int64_t>
Int whole(const ui::Value& v) { return static_cast<Int>(number(v)); }
ui::Value value_of(std::int64_t n) { return static_cast<double>(n); }
ui::Value value_of(float f) { return static_cast<double>(f); }

std::vector<std::string> texts(const ui::Value& v) {
    std::vector<std::string> out;
    for (const ui::Value& s : items(v)) out.push_back(text(s));
    return out;
}
ui::Rect rect_of(const ui::Value& v) { return items(v).size() != 4 ? ui::Rect{} : ui::Rect{real(item(v, 0)), real(item(v, 1)), real(item(v, 2)), real(item(v, 3))}; }
ui::ValueMap map_of(const ui::Value& v) { return {fields(v).begin(), fields(v).end()}; }
ui::Diagnostic::Severity severity_of(const ui::Value& v) {
    const std::string s = text(v);
    return static_cast<ui::Diagnostic::Severity>(s == kSeverities[0] ? 0 : s == kSeverities[1] ? 1 : 2);
}

ui::ComputedStyle style_of(const ui::Value& v) {
    ui::ComputedStyle out{map_of(member(v, "values")), map_of(member(v, "customs")), {}};
    for (const ui::Value& t : items(member(v, "transitions"))) {
        ui::RecordReader r(&t, {}, nullptr);
        ui::Transition made{r.text("property"), number(member(t, "duration")), number(member(t, "delay")), ui::read_easing(r), {}};
        out.transitions.emplace(made.property, made);
    }
    return out;
}

ui::Value wire(const author::Archive& a) {
    const auto parts = [](const auto& all, auto&& write) {
        ui::Object out;
        for (const auto& [id, part] : all) out.emplace_back(id, write(part, ui::Form::kFull));
        return out;
    };
    ui::Object scripts;
    for (const auto& [id, source] : a.scripts) scripts.emplace_back(id, source);
    ui::Array shared, graphs;
    for (const author::Dependency& d : a.dependencies.rows) if (d.kind == ui::DependencyKind::kScript) shared.emplace_back(d.id);
    for (const auto& [id, graph] : a.graphs) graphs.emplace_back(id);
    return ui::Object{{"id", a.manifest.document_id}, {"kind", a.manifest.is_component ? "component" : "screen"}, {"document", ui::write_content(a.document, ui::Form::kFull)},
                      {"styles", parts(a.styles, [](const ui::Sheet& s, ui::Form f) { return ui::write_sheet(s, f); })},
                      {"animations", parts(a.animations, [](const ui::Clip& c, ui::Form f) { return ui::write_clip(c, f); })},
                      {"stateMachines", parts(a.state_machines, [](const ui::StateMachine& m, ui::Form f) { return ui::write_state_machine(m, f); })},
                      {"scripts", std::move(scripts)}, {"scriptDependencies", std::move(shared)}, {"graphs", std::move(graphs)}, {"uiApi", a.manifest.ui_api}};
}

// Whether the whole text is what the pattern says, or what is wrong with the pattern.
ui::Value matches(const std::string& pattern, const std::string& s) {
    const auto wide = [](const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())).wstring(); };
    try {
        return std::regex_match(wide(s), std::wregex(wide(pattern)));
    } catch (const std::regex_error& e) {
        return e.what();
    }
}

void index(const ui::Node& n, std::map<std::string, const ui::Node*, std::less<>>& by_id) {
    by_id.try_emplace(n.id, &n);
    for (const auto& c : n.children) index(*c, by_id);
    if (n.instance) for (const auto& [slot, list] : n.instance->slots) for (const auto& c : list) index(*c, by_id);
}

std::uint64_t next_serial() {
    static std::atomic<std::uint64_t> last = 0;
    return ++last;
}

}  // namespace

// --- Making it -----------------------------------------------------------------------------------------------------------

ui::ScriptOptions script_limits(const author::Archive& document) {
    const bool canvas = std::ranges::find(document.manifest.features, author::feature::kCanvas) != document.manifest.features.end();
    return {.memory_limit = std::size_t{canvas ? 32U : 4U} << 20, .deadline_ms = 50, .instruction_budget = 0, .graph_debug = false, .random_hash_seed = true};
}

Screen::Screen(ArchivePtr document, ScreenOptions options)
    : serial_(next_serial()), document_(std::move(document)), options_(std::move(options)),
      assets_(std::make_unique<AssetsInUse>(document_, options_.sources, options_.textures)) {
    open();
}

Screen::Screen(std::shared_ptr<const author::SbuiArchive> exported, ScreenOptions options)
    : serial_(next_serial()), document_(exported, &exported->source), options_(std::move(options)),
      assets_(std::make_unique<AssetsInUse>(exported, options_.sources, options_.textures)) {
    open();
}

void Screen::open() {
    native_ = std::make_unique<Native>(*this, ui::Object{{"document", wire(*document_)}, {"widgets", options_.widgets.is_null() ? widget_table() : options_.widgets}, {"theme", ui::Array()}, {"pixelGrid", 1}, {"hostMeasures", false}});
    const Typeface& face = options_.look.typeface ? options_.look.typeface : tool_typeface();
    if (face) call("house_typeface", {face->address()});
    ui::Array drawn;
    for (const std::string& type : options_.look.provider_widgets) drawn.emplace_back(type);
    call("provider_widgets", std::move(drawn));
    if (!options_.fixtures) return;

    // The modules' top level declares converters, which the bindings ask for; on_open wants data.
    if (options_.scripts) {
        ui::ScriptOptions limits = options_.script_limits.value_or(script_limits(*document_));
        limits.graph_debug = options_.graph_debug;
        scripts_ = true;
        call("scripts_load", {static_cast<double>(limits.memory_limit), limits.deadline_ms, value_of(limits.instruction_budget), limits.graph_debug, limits.random_hash_seed});
    }
    options_.fixtures->connect({[this](const ui::Value& batch) { call("data_changed", {batch}); },
                                [this](std::int64_t token, const ui::Value& outcome) { call("complete", {value_of(token), outcome}); }});
    ui::Object contracts;
    std::map<std::string, int> versions;
    for (const author::HostRequirement& h : document_->manifest.host_apis) versions[h.id] = std::max(versions[h.id], h.version);
    for (const auto& [id, version] : versions) contracts.emplace_back(id, version);
    call("bind", {std::move(contracts)});
    if (scripts_) call("scripts_open");
}

Screen::~Screen() {
    try {
        if (scripts_) call("scripts_close");
        call("cancel_interactions", {"screen_closed"});
        call("close");
    } catch (const std::exception& e) {
        log_warning("Closing a UI document: {}", e.what());
    }
    if (options_.fixtures) options_.fixtures->connect({});
}

ui::Value Screen::call(const char* operation, ui::Array arguments) { return native_->call(operation, std::move(arguments)); }

ui::ReloadReport Screen::reload(ArchivePtr document) {
    document_ = std::move(document);
    nodes_.clear();
    const ui::Value report = call("reload", {wire(*document_)});
    if (scripts_) call("scripts_reload");
    return {texts(item(report, 0)), texts(item(report, 1)), texts(item(report, 2))};
}

// --- What the runtime asks -------------------------------------------------------------------------------------------------

ui::Value Screen::answer(std::string_view question, const ui::Value& about) {
    if (question == "image") return assets_->image(text(item(about, 0)), text(item(about, 1)));
    if (question == "typeface") {
        const Typeface face = assets_->typeface(text(item(about, 0)), text(item(about, 1)));
        return face ? ui::Value(face->address()) : ui::Value();
    }
    if (question == "draw") return draw(about);
    if (question == "component") {
        const ArchivePtr a = assets_->component(text(about));
        return a ? wire(*a) : ui::Value();
    }
    if (question == "stylesheet") {
        const SheetPtr s = assets_->sheet(text(about));
        return s ? ui::write_sheet(*s, ui::Form::kFull) : ui::Value();
    }
    if (question == "sprite_pivot") {
        const auto pivot = assets_->pivot(text(about));
        return pivot ? ui::Value(ui::Array{pivot->first, pivot->second}) : ui::Value();
    }
    if (question == "eligible") {
        const Element e = element(about);
        return e && eligible_ && eligible_(e);
    }
    if (question == "matches") return matches(text(item(about, 0)), text(item(about, 1)));
    thread_local std::string copied;  // without a clipboard: only documents see it
    if (question == "copy") {
        if (options_.clipboard.write) options_.clipboard.write(text(about));
        else copied = text(about);
        return {};
    }
    if (question == "paste") return options_.clipboard.read ? options_.clipboard.read() : copied;
    if (question == "script") {
        const auto source = assets_->script(text(about));
        return source ? ui::Value(*source) : ui::Value();
    }
    if (question == "graphs") return graphs(text(about));
    const auto asked = [&](std::string what) {
        if (options_.request) options_.request(what);
        return static_cast<bool>(options_.request);
    };
    if (question == "sound") return asked("ui.sound(" + text(item(about, 0)) + ")"), ui::Value();
    if (question == "navigate") return asked("ui.navigate(" + text(item(about, 0)) + ")");
    if (question == "request_close") return asked("ui.close()"), ui::Value();
    if (question == "script_log") {
        const std::string level = text(item(about, 0)), line = text(item(about, 1));
        if (level == "ERROR") log_error("{}", line);
        else if (level == "WARNING") log_warning("{}", line);
        else log_info("{}", line);
        return {};
    }
    return options_.fixtures && Fixtures::answers(question) ? options_.fixtures->answer(question, about) : ui::Value();
}

// Nothing: it is drawn; "unknown"; or [what went wrong].
ui::Value Screen::draw(const ui::Value& what) {
    if (!options_.look.draw || surface_ == nullptr) return "unknown";
    const std::string kind = text(item(what, 0)), name = text(item(what, 1));
    using Kind = HostDrawing::Kind;
    const Element e = element(item(what, 2));
    HostDrawing d{kind == "provider" ? Kind::provider : kind == "surface" ? Kind::surface : kind == "symbol" ? Kind::symbol : Kind::widget, name, e, rect_of(item(what, 3)), real(item(what, 4)),
                  whole<std::uint32_t>(item(what, 5)), whole<std::uint32_t>(item(what, 6)), *surface_};
    if (d.kind == Kind::widget) d.draw_provider = [&] { call("draw_provider", {item(what, 2)}); };
    try {
        return options_.look.draw(d) ? ui::Value() : ui::Value("unknown");
    } catch (const std::exception& problem) {
        return ui::Array{problem.what()};
    }
}

// The document's graphs as Lua: [{id, lua, problems: [{severity, node, message}]}].
ui::Value Screen::graphs(const std::string& document) {
    const ArchivePtr a = document == document_->manifest.document_id ? document_ : assets_->component(document);
    if (a == nullptr) return {};
    const author::GraphEnvironment env = author::graph_environment(*a, assets_->source());
    ui::Array out;
    for (const auto& [id, graph] : a->graphs) {
        const author::CompiledGraph c = author::compile_graph(graph, env, options_.graph_debug);
        ui::Array problems;
        for (const author::GraphDiagnostic& d : c.diagnostics) {
            if (d.severity == ui::Finding::Severity::kInfo) continue;
            problems.push_back(ui::Object{{"severity", d.is_error() ? "error" : "warning"}, {"node", author::location(id, d)}, {"message", std::string(d.code) + ": " + d.message}});
        }
        ui::Object made{{"id", id}, {"problems", std::move(problems)}};
        if (c.lua) made.emplace_back("lua", *c.lua);
        out.push_back(std::move(made));
    }
    return out;
}

// --- Elements ----------------------------------------------------------------------------------------------------------------

Element Screen::element(const ui::Value& handle) {
    if (handle.number() == nullptr) return {};
    std::weak_ptr<const Element::About>& known = known_[whole(handle)];
    std::shared_ptr<const Element::About> about = known.lock();
    if (about == nullptr) {
        const ui::Value v = call("about", {handle});
        about = std::make_shared<const Element::About>(Element::About{this, number(handle), text(member(v, "key")), text(member(v, "id")), text(member(v, "name")), text(member(v, "type")), text(member(v, "component"))});
        known = about;
        if (known_.size() > sweep_at_) {
            std::erase_if(known_, [](const auto& k) { return k.second.expired(); });
            sweep_at_ = std::max<std::size_t>(256, 2 * known_.size());
        }
    }
    return Element(std::move(about));
}

std::vector<Element> Screen::elements(const ui::Value& handles) {
    std::vector<Element> out;
    out.reserve(items(handles).size());
    for (const ui::Value& h : items(handles)) out.push_back(element(h));
    return out;
}

Element Screen::root() { return element(call("root")); }
Element Screen::find(std::string_view key) { return element(call("find", {key})); }
std::vector<Element> Screen::elements() { return elements(call("elements")); }
std::vector<Element> Screen::select(const std::string& selector) { return elements(call("select", {selector})); }
Element Screen::hit(float x, float y) { return element(call("hit", {value_of(x), value_of(y)})); }

Element Screen::hit_design(float x, float y, std::function<bool(const Element&)> eligible) {
    eligible_ = std::move(eligible);
    const Element found = element(call("hit_design", {value_of(x), value_of(y)}));
    eligible_ = nullptr;
    return found;
}

const ui::Node* Screen::node(const Element& e) {
    const auto [known, added] = nodes_.try_emplace(e.component());
    if (added) if (const ArchivePtr a = e.component().empty() ? document_ : assets_->component(e.component())) index(*a->document.root, known->second);
    const auto it = known->second.find(e.id());
    return it == known->second.end() ? nullptr : it->second;
}

StyleTrace Screen::trace(const Element& e) {
    const ui::Value v = e.call("trace");
    StyleTrace out;
    for (const ui::Value& r : items(member(v, "rules"))) {
        out.rules.push_back({text(member(r, "sheet")), whole<int>(member(r, "index")), text(member(r, "selector")), whole<int>(member(r, "specificity")), whole<int>(member(r, "rank")), map_of(member(r, "style"))});
    }
    static constexpr const char* kLayers[] = {"RULE", "INLINE", "OVERRIDE", "BINDING", "LOCAL", "ANIMATION"};
    for (const auto& [property, w] : fields(member(v, "winners"))) {
        const auto layer = std::ranges::find(kLayers, text(member(w, "layer"))) - std::begin(kLayers);
        const ui::Value& rule = member(w, "rule");
        out.winners.emplace(property, StyleTrace::Winner{static_cast<StyleTrace::Layer>(layer), rule.is_null() ? -1 : whole<int>(rule), member(w, "value")});
    }
    return out;
}

bool StyleTrace::contributes(int rule) const {
    return std::ranges::any_of(winners, [&](const auto& w) { return w.second.rule == rule; });
}
bool StyleTrace::overridden(int rule, std::string_view property) const {
    const auto it = winners.find(property);
    return it != winners.end() && it->second.rule != rule;
}

// --- Frames ------------------------------------------------------------------------------------------------------------------

void Screen::look_again() {
    if (std::exchange(assets_seen_, assets_->revision()) != assets_->revision()) call("assets_changed");
}
void Screen::set_metrics(const ui::Metrics& m) {
    metrics_ = m;
    call("metrics", {value_of(m.width), value_of(m.height), value_of(m.ui_scale), value_of(m.pixel_ratio)});
}
void Screen::update() {
    look_again();
    call("update");
}
void Screen::layout(const ui::Metrics& m) {
    metrics_ = m;
    look_again();
    native_->layout(m);
}
void Screen::frame(double seconds) { native_->frame(seconds); }
void Screen::advance_clock(double seconds) { call("advance", {seconds}); }
double Screen::clock() { return number(call("clock", {"ui"})); }
bool Screen::animating() { return item(call("animations"), 3).is_true(); }
bool Screen::needs_update() { return call("needs_update").is_true(); }
ui::Rect Screen::take_dirty_region() { return rect_of(call("dirty_region")); }
void Screen::paint(mp_surface& surface, float tooltip_scale) {
    mp_surface* const before = std::exchange(surface_, &surface);
    try {
        native_->paint(surface, tooltip_scale);
    } catch (...) {
        surface_ = before;
        throw;
    }
    surface_ = before;
}
void Screen::set_subpixel_animation(bool on) { call("subpixel_animation", {on}); }
void Screen::set_preferences(bool reduced_motion, float text_scale) { call("preferences", {reduced_motion, value_of(text_scale)}); }

// --- Input --------------------------------------------------------------------------------------------------------------------

void Screen::tick(double seconds) { call("input_tick", {seconds}); }
void Screen::sync_input() { call("input_sync"); }
bool Screen::pointer_move(float x, float y) { return call("pointer_move", {value_of(x), value_of(y)}).is_true(); }
void Screen::pointer_leave() { call("pointer_leave"); }
bool Screen::pointer_down(float x, float y, int button, int mods) { return call("pointer_down", {value_of(x), value_of(y), button, mods}).is_true(); }
bool Screen::pointer_up(float x, float y, int button, int mods) { return call("pointer_up", {value_of(x), value_of(y), button, mods}).is_true(); }
bool Screen::wheel(float x, float y, float dx, float dy, int mods) { return call("wheel", {value_of(x), value_of(y), value_of(dx), value_of(dy), mods}).is_true(); }
bool Screen::key(int key, int action, int mods) { return action == 0 ? key_up(key, mods) : key_down(key, mods, action == 2); }
bool Screen::key_down(int key, int mods, bool repeat) { return call("key_down", {key, mods, repeat}).is_true(); }
bool Screen::key_up(int key, int mods) { return call("key_up", {key, mods}).is_true(); }
bool Screen::type(char32_t character) { return call("type", {static_cast<double>(character)}).is_true(); }
bool Screen::type(const std::string& s) { return call("type", {s}).is_true(); }
void Screen::window_focus_lost() { call("cancel_interactions", {"window_focus_lost"}); }
Element Screen::focused() { return element(item(call("focus_state"), 0)); }
Element Screen::active_modal() { return element(item(call("focus_state"), 2)); }
Element Screen::captured() { return element(member(call("input_state"), "captured")); }
Element Screen::last_click() { return element(member(call("input_state"), "clicked")); }
bool Screen::dragging() { return member(call("drag"), "current").is_true(); }
bool Screen::focus(const Element& e) { return e.call("focus", {"program"}).is_true(); }

// --- Animation -----------------------------------------------------------------------------------------------------------------

std::uint64_t Screen::new_owner() { return whole<std::uint64_t>(call("new_owner")); }

std::int64_t Screen::play(std::uint64_t owner, const ui::Clip& clip, const ui::PlayOptions& o) {
    ui::Object options{{"clock", o.clock}, {"speed", o.speed}, {"blend", o.blend}, {"fill", o.fill == ui::Fill::kRelease ? "release" : "hold"}, {"at", o.at}, {"restart", o.restart}, {"add", o.add}};
    if (o.loop) options.emplace_back("loop", ui::word(*o.loop));
    return whole(call("play", {static_cast<double>(owner), ui::write_clip(clip, ui::Form::kFull), "", std::move(options), 0}));
}
bool Screen::seek(std::int64_t token, double seconds) { return call("seek", {value_of(token), seconds}).is_true(); }
bool Screen::playing(std::int64_t token) { return call("running", {value_of(token)}).is_true(); }
double Screen::elapsed(std::int64_t token) {
    const ui::Value v = call("elapsed", {value_of(token)});
    return v.number() == nullptr ? NAN : *v.number();
}
bool Screen::stop(std::int64_t token, ui::StopMode mode) {
    static constexpr const char* kModes[] = {"hold", "end", "release"};
    return call("stop", {value_of(token), kModes[static_cast<int>(mode)]}).is_true();
}
void Screen::release_held(std::uint64_t owner, std::int64_t keep) { call("release_held", {static_cast<double>(owner), value_of(keep)}); }
void Screen::clear_animations(std::uint64_t owner) { call("clear_animations", {static_cast<double>(owner)}); }

// --- What it reports ------------------------------------------------------------------------------------------------------------

std::vector<ui::Diagnostic> Screen::diagnostics() {
    std::vector<ui::Diagnostic> out;
    const ui::Value all = call("diagnostics");  // by name: older compilers let go of it before the loop runs
    for (const ui::Value& d : items(all)) out.push_back({severity_of(item(d, 0)), text(item(d, 1)), text(item(d, 2)), text(item(d, 3))});
    return out;
}
void Screen::report(const ui::Diagnostic& d) {
    call("report", {kSeverities[static_cast<int>(d.severity)], d.code, d.element, d.message});
}

Screen::ScriptState Screen::script_state() {
    if (!scripts_) return {};
    const ui::Value v = call("scripts");
    const auto count = [&](const char* key) { return whole(member(v, key)); };
    return {member(v, "scripted").is_true(), number(member(v, "time")), texts(member(v, "modules")), count("memory"), count("memoryPeak"), count("pending"), count("calls"), count("callNanos"),
            count("lastUpdateNanos"), whole<int>(member(v, "consoleRevision"))};
}

std::vector<ScriptDiagnostic> Screen::script_diagnostics() {
    std::vector<ScriptDiagnostic> out;
    if (!scripts_) return out;
    const ui::Value all = call("script_diagnostics");
    for (const ui::Value& d : items(all)) {
        out.push_back({severity_of(item(d, 0)), text(item(d, 1)), text(item(d, 2)), whole<int>(item(d, 3)), text(item(d, 4)), text(item(d, 5)), text(item(d, 6))});
    }
    return out;
}

ScriptDiagnostic ScriptDiagnostic::of(const ui::ScriptDiagnostic& d) { return {d.severity, std::string(ui::name(d.code)), d.chunk, d.line, d.element, d.message, d.node}; }

std::string ScriptDiagnostic::location() const { return line > 0 ? chunk + ":" + std::to_string(line) : chunk; }

std::string ScriptDiagnostic::headline() const {
    std::string first = message.substr(0, message.find('\n'));
    if (const std::string place = location() + ": "; line > 0 && first.starts_with(place)) first.erase(0, place.size());
    return first;
}

std::string ScriptDiagnostic::text() const {
    const std::string where = location();
    return std::string(kSeverities[static_cast<int>(severity)]) + " " + code + (where.empty() ? "" : " " + where) + (node.empty() ? "" : " (node " + node + ")")
           + (element.empty() ? "" : " [" + element + "]") + ": " + headline();
}

std::vector<ui::ConsoleEntry> Screen::console() {
    std::vector<ui::ConsoleEntry> out;
    if (!scripts_) return out;
    const ui::Value all = call("script_console");
    for (const ui::Value& e : items(all)) out.push_back({number(item(e, 0)), severity_of(item(e, 1)), text(item(e, 2)), text(item(e, 3))});
    return out;
}
void Screen::clear_console() { if (scripts_) call("clear_console"); }

std::map<std::string, std::string> Screen::graph_lua() {
    std::map<std::string, std::string> out;
    const ui::Value all = scripts_ ? call("graph_sources") : ui::Value();
    for (const auto& [id, lua] : fields(all)) out.emplace(id, text(lua));
    return out;
}

Screen::GraphDebug Screen::graph_debug() {
    GraphDebug out;
    if (!has_debugger()) return out;
    const ui::Value v = call("graph_debug");
    for (std::string& node : texts(member(v, "breakpoints"))) out.breakpoints.insert(std::move(node));
    for (const auto& [node, hit] : fields(member(v, "hits"))) out.hits[node] = {number(item(hit, 0)), whole(item(hit, 1))};
    out.values = map_of(member(v, "values"));
    out.trace = texts(member(v, "trace"));
    for (const ui::Value& p : items(member(v, "paused"))) out.paused.push_back({whole(item(p, 0)), text(item(p, 1)), text(item(p, 2)), text(item(p, 3))});
    return out;
}
void Screen::set_breakpoint(const std::string& node, bool on) { if (has_debugger()) call("breakpoint", {node, on}); }
bool Screen::resume(std::int64_t token) { return has_debugger() && call("graph_resume", {value_of(token)}).is_true(); }
void Screen::resume_all() { if (has_debugger()) call("graph_resume_all"); }
void Screen::clear_graph_history() { if (has_debugger()) call("graph_clear"); }

// --- One element ------------------------------------------------------------------------------------------------------------------

ui::Value Element::call(const char* operation, ui::Array more) const {
    more.insert(more.begin(), about_->handle);
    return about_->screen->call(operation, std::move(more));
}
ui::Value Element::fact(const char* name) const { return call("fact", {name}); }

bool Element::alive() const { return call("alive").is_true(); }
Element Element::parent() const { return about_->screen->element(fact("parent")); }
std::vector<Element> Element::children() const { return about_->screen->elements(fact("children")); }
ui::Rect Element::rect() const { return rect_of(fact("rect")); }
ui::Rect Element::layout_rect() const { return rect_of(fact("layoutRect")); }
ui::Rect Element::bounds() const { return rect_of(fact("paintBounds")); }
Element::Scroll Element::scroll() const {
    const ui::Value v = fact("scroll");
    return {real(item(v, 0)), real(item(v, 1)), real(item(v, 2)), real(item(v, 3))};
}
void Element::scroll_to(float x, float y) const { call("scroll_to", {value_of(x), value_of(y)}); }
void Element::scroll_into_view() const { call("scroll_into_view"); }
bool Element::visible() const { return fact("visible").is_true(); }
bool Element::collapsed() const { return fact("collapsed").is_true(); }
bool Element::enabled() const { return fact("enabledInHierarchy").is_true(); }
std::vector<std::string> Element::classes() const { return texts(fact("classes")); }
std::vector<std::string> Element::states() const { return texts(fact("states")); }
bool Element::has_state(std::string_view state) const { return std::ranges::contains(states(), state) || (state == "disabled" && !enabled()); }
void Element::set_state(const std::string& state, bool on) const { call("set_state", {state, on}); }
ui::Value Element::prop(const std::string& property) const { return call("prop", {property}); }
std::string Element::text(const std::string& property) const { return uidoc::text(prop(property)); }
ui::ComputedStyle Element::style() const { return style_of(call("style")); }
ui::ComputedStyle Element::base_style() const { return style_of(call("base_style")); }
ui::Value Element::layer_prop(const char* layer, const std::string& property) const { return call("layer_prop", {layer, property}); }
ui::Value Element::layer_style(const char* layer, const std::string& property) const { return call("layer_style", {layer, property}); }
bool Element::write_prop(const std::string& property, const ui::Value& value) const { return call("write", {"prop", property, value}).is_true(); }
bool Element::write_style(const std::string& property, const ui::Value& value) const { return call("write", {"style", property, value}).is_true(); }
void Element::clear_style(const std::string& property) const { call("put_style", {"local", property}); }
bool Element::bound(const std::string& target) const { return !call("binding_mode", {target}).is_null(); }

std::optional<ui::BindingStatus> Element::binding(const std::string& target) const {
    const ui::Value v = about_->screen->fixtures() == nullptr ? ui::Value() : call("binding_status", {target});
    if (v.is_null()) return std::nullopt;
    static constexpr const char* kStates[] = {"ACTIVE", "NULL", "LOADING", "MISSING", "FAILED", "INVALID", "WRITE_ONLY"};
    const auto state = std::ranges::find(kStates, uidoc::text(item(v, 0))) - std::begin(kStates);
    return ui::BindingStatus{static_cast<ui::BindingStatus::State>(state), uidoc::text(item(v, 1))};
}

}  // namespace mason::editor::uidoc
