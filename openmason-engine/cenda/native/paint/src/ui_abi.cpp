// mason/ui.h over the runtime: one document with everything it needs, the operations a host has on it by name, and
// what it asks its host. Decoding, dispatch, and keeping exceptions inside; no rule of the runtime lives here.
#include "mason/ui.h"

#include "budgets.hpp"
#include "fields.hpp"
#include "host_data.hpp"
#include "json.hpp"
#include "input_gate.hpp"
#include "script.hpp"
#include "session.hpp"
#include "ui_host/imported_document.hpp"
#include "ui_host/log.hpp"
#include "ui_host/widgets.hpp"
#include "ui_paint.hpp"
#include "vocabulary.hpp"
#include "ui_data_abi.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <unordered_map>
#include <utility>

using namespace mason::ui;
using mason::paint::guarded;
namespace host = mason::ui::host;
namespace author = mason::ui::author;

namespace {

// --- Values ---------------------------------------------------------------------------------------------------------

Value read(const uint8_t* bytes, int64_t length, int depth = kDocumentDepth) {
    if (bytes == nullptr || length <= 0) return {};
    std::size_t at = 0;
    return decode({bytes, static_cast<std::size_t>(length)}, at, depth);
}

const Value& member(const Value& v, std::string_view key) {
    static const Value kNone;
    const Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}

ValueMap map_of(const Value& v) {
    ValueMap out;
    if (const Object* o = v.object()) for (const auto& [key, value] : *o) out.emplace(key, value);
    return out;
}

Value value_of(float f) { return std::isnan(f) ? Value() : Value(static_cast<double>(f)); }
Value value_of(int64_t n) { return static_cast<double>(n); }
Value value_of(std::size_t n) { return static_cast<double>(n); }
Value value_of(const Rect& r) { return Array{value_of(r.x), value_of(r.y), value_of(r.width), value_of(r.height)}; }
using mason::ui::value_of;
template <typename Strings>
Value list_of_text(const Strings& s) { return Array(s.begin(), s.end()); }
const char* severity_name(Diagnostic::Severity s) {
    static constexpr const char* kNames[] = {"ERROR", "WARNING", "INFO"};
    return kNames[static_cast<int>(s)];
}
Value value_of(const Diagnostic& d) { return Array{severity_name(d.severity), d.code, d.element, d.message}; }
Value value_of(const ComputedStyle& s) {
    static constexpr const char* kCurves[] = {"linear", "ease-in", "ease-out", "ease-in-out", "step"};
    Array transitions;
    for (const auto& [property, t] : s.transitions) {
        Object o{{"property", property}, {"duration", t.duration}, {"delay", t.delay}, {"easing", kCurves[static_cast<int>(t.easing.curve)]}};
        if (t.easing.bezier) o.emplace_back("bezier", Array(t.easing.bezier->begin(), t.easing.bezier->end()));
        transitions.push_back(std::move(o));
    }
    return Object{{"values", value_of(s.values)}, {"customs", value_of(s.customs)}, {"transitions", std::move(transitions)}};
}

// What a host may name by the wire word of an enum.
template <typename E, std::size_t N>
E named(const std::string& word, const std::pair<const char*, E> (&words)[N]) {
    for (const auto& [name, value] : words) if (word == name) return value;
    throw std::invalid_argument("not one of the known words: " + word);
}
Layer layer_of(const std::string& s) {
    return named<Layer>(s, {{"override", Layer::kOverride}, {"binding", Layer::kBinding}, {"local", Layer::kLocal}, {"animation", Layer::kAnimation}});
}
Device device_of(const std::string& s) {
    return named<Device>(s, {{"mouse", Device::kMouse}, {"keyboard", Device::kKeyboard}, {"gamepad", Device::kGamepad}, {"program", Device::kProgram}});
}
Fill fill_of(const std::string& s) { return s == "release" ? Fill::kRelease : Fill::kHold; }

Action action_of(const std::string& id) {
    const auto a = action_named(id);
    if (!a) throw std::invalid_argument("no action " + id);
    return *a;
}
template <typename E>
E by_name(const std::string& word, int count) {
    for (int i = 0; i < count; i++) if (name(static_cast<E>(i)) == word) return static_cast<E>(i);
    throw std::invalid_argument("not one of the known words: " + word);
}

// The arguments of a call: an array, read by position. Throws std::invalid_argument for what does not fit.
struct Args {
    const Value& value;

    std::size_t size() const { return value.array() == nullptr ? 0 : value.array()->size(); }
    const Value& at(std::size_t i) const {
        static const Value kNone;
        return i < size() ? (*value.array())[i] : kNone;
    }
    double number(std::size_t i) const {
        const double* n = at(i).number();
        if (n == nullptr) throw std::invalid_argument("argument " + std::to_string(i) + " is not a number");
        return *n;
    }
    float real(std::size_t i) const { return static_cast<float>(number(i)); }
    int whole(std::size_t i) const { return static_cast<int>(number(i)); }
    int64_t token(std::size_t i) const { return static_cast<int64_t>(number(i)); }
    bool flag(std::size_t i) const { return at(i).is_true(); }
    const std::string& text(std::size_t i) const {
        const std::string* s = at(i).string();
        if (s == nullptr) throw std::invalid_argument("argument " + std::to_string(i) + " is not a string");
        return *s;
    }
};

// Who called.
class Host {
public:
    Host(mui_ask callback, void* user) : ask_(callback), user_(user) {}
    explicit Host(const mui_host* host) : Host(host == nullptr ? nullptr : host->ask, host == nullptr ? nullptr : host->user) {}

    Value ask(const char* question, const Value& about) const {
        if (ask_ == nullptr) return {};
        std::vector<uint8_t> in;
        encode(about, in);
        const uint8_t* out = nullptr;
        const int64_t length = ask_(user_, question, in.data(), static_cast<int64_t>(in.size()), &out);
        return read(out, length);
    }

    // The host's own content, by path.
    host::ReadContent content() const {
        return [*this](const std::string& path) -> std::optional<author::Bytes> {
            const Value v = ask("read", path);
            if (v.string() != nullptr) return author::Bytes(*v.string());
            if (const std::string* why = member(v, "failed").string()) throw author::IoFailure(*why);
            return std::nullopt;
        };
    }

private:
    mui_ask ask_;
    void* user_;
};

// Where a document's components, sheets, pictures and fonts come from.
struct Surroundings {
    std::function<std::shared_ptr<const Document>(const std::string& id)> component;
    std::function<std::shared_ptr<const Sheet>(const std::string& id)> sheet;
    std::function<Value(const std::string& component, const std::string& reference)> image, typeface;
    std::function<std::optional<std::pair<double, double>>(const std::string& reference)> sprite_pivot;
};

}  // namespace

// --- A document -------------------------------------------------------------------------------------------------------

struct mui_document {
    host::ImportedPtr imported;
};

struct mui_instance {
    // The host has everything the document refers to.
    mui_instance(const Value& setup, const mui_host* callbacks)
        : mui_instance(callbacks, nullptr, read_document(member(setup, "document")),
                       WidgetTable::read(setup.field("widgets") == nullptr ? host::widget_table() : member(setup, "widgets")), setup) {}
    // The document finds it itself.
    mui_instance(std::shared_ptr<host::RunningDocument> document, const Value& setup, const mui_host* callbacks)
        : mui_instance(callbacks, document, host::runtime_document(*document->imported().document()), WidgetTable::read(host::widget_table()), setup) {}

private:
    mui_instance(const mui_host* callbacks, std::shared_ptr<host::RunningDocument> own, std::shared_ptr<const Document> document, WidgetTable widgets, const Value& setup)
        : host(callbacks), running(std::move(own)), found(surroundings()), assets_seen(running == nullptr ? 0 : running->assets().revision()),
          assets([this](const std::string& component, const std::string& reference) { return found.image(component, reference); },
                 [this](const std::string& component, const std::string& reference) { return found.typeface(component, reference); }),
          texts(assets, [this](const Element& e, std::string_view property) {
              return property == "placeholder" ? placeholder_text(e, session.l10n) : label_text(e, session.l10n);
          }),
          session(std::move(document), context(std::move(widgets), setup), input_host()),
          painter(session.ui, assets, texts, paint_host()) {}

public:
    Host host;
    std::shared_ptr<host::RunningDocument> running;  // null: opened with mui_open
    bool trust_derived = false;                      // the graphs its export compiled are the host's own
    Surroundings found;
    int assets_seen;  // the state of the assets that was painted last
    Assets assets;
    Texts texts;
    Session session;
    std::unique_ptr<ScriptRuntime> scripts;  // null: a document without code-behind support
    Painter painter;
    UpdateStats last_update;      // of the last mui_layout
    std::vector<uint8_t> result;  // of the last mui_call
    Budgets budgets;
    std::unique_ptr<FrameMonitor> monitor;  // null: nobody asked
    InputGate input_gate;

    // Hosts name elements by number: an element that was never handed out has none, one that left the tree keeps its
    // own but answers nothing any more.
    double handle(Element& e) {
        const auto [it, added] = handles_.try_emplace(&e);
        if (added || it->second.second.lock().get() != &e) {
            it->second = {++last_handle_, e.weak_from_this()};
            elements_[last_handle_] = e.weak_from_this();
            if (elements_.size() > sweep_at_) sweep();
            return static_cast<double>(last_handle_);
        }
        return static_cast<double>(it->second.first);
    }
    Value handle(Element* e) { return e == nullptr ? Value() : Value(handle(*e)); }
    Value handle(const ElementPtr& e) { return handle(e.get()); }
    template <typename Elements>
    Value handles(const Elements& list) {
        Array out;
        for (const auto& e : list) out.push_back(handle(*e));
        return out;
    }
    ElementPtr find(const Value& handle) const {
        const double* n = handle.number();
        const auto it = n == nullptr ? elements_.end() : elements_.find(static_cast<int64_t>(*n));
        ElementPtr e = it == elements_.end() ? nullptr : it->second.lock();
        return e == nullptr || e->removed ? nullptr : e;
    }
    Element& element(const Args& a, std::size_t i) const {
        const ElementPtr e = find(a.at(i));
        if (e == nullptr) throw std::invalid_argument("the element is not in the document any more");
        return *e;  // the tree holds it
    }
    std::shared_ptr<DragSession> drag(int id) const {
        for (const auto& d : drags_) if (d->id == id) return d;
        return nullptr;
    }
    // Hosts may read a drag after its end; the last few are kept for that.
    Value drag_value(const std::shared_ptr<DragSession>& d) {
        if (d == nullptr) return {};
        if (drag(d->id) == nullptr) {
            drags_.push_back(d);
            if (drags_.size() > 16) drags_.erase(drags_.begin());
        }
        static constexpr const char* kOutcomes[] = {"IN_PROGRESS", "DROPPED", "CANCELLED"};
        return Object{{"id", d->id}, {"source", handle(d->source)}, {"payload", d->payload}, {"device", name(d->device)}, {"acceptor", handle(d->acceptor)},
            {"dropTarget", handle(d->drop_target)}, {"outcome", kOutcomes[static_cast<int>(d->outcome)]},
            {"reason", d->cancel_reason ? Value(name(*d->cancel_reason)) : Value()}, {"current", d->current()}};
    }
    // A call the host made itself: it hears of the end ("settled") unless that came at once.
    Value call_value(const CallPtr& call) {
        if (call == nullptr) return {};
        const int64_t id = ++last_call_;
        if (call->pending()) {
            calls_[id] = call;
            session.scope->when_settled(call, [this, id](const ActionCall& c) {
                calls_.erase(id);
                host.ask("settled", Array{static_cast<double>(id), state_name(c), c.result, c.error});
            });
        }
        return Array{static_cast<double>(id), state_name(*call), call->result, call->error};
    }
    CallPtr pending_call(int64_t id) const {
        const auto it = calls_.find(id);
        return it == calls_.end() ? nullptr : it->second;
    }
    std::map<int64_t, WatchPtr> watches;  // the host's own, by its numbers

    // References may lead elsewhere now, a component that was loaded brought its own: everything is asked for again.
    void look_again() {
        if (running == nullptr || std::exchange(assets_seen, running->assets().revision()) == running->assets().revision()) return;
        assets.forget();
        session.ui.remeasure_all();
    }
    // The same document, or a component of it, as Lua of its graphs.
    Value graphs(const std::string& document_id) const {
        const host::ArchivePtr a = running->by_id(document_id);
        if (a == nullptr) return {};
        return host::graph_code(*a, running->assets().source(), {scripts_debug, trust_derived ? running->imported().exported().get() : nullptr});
    }
    bool scripts_debug = false;

    // What the monitor learns: once a host frame, and of each layout. The time scripts took to load and open is no frame's.
    void frame_done() {
        if (monitor == nullptr) return;
        if (scripts == nullptr || scripts->closed()) {
            lua_before_.reset();
            monitor->scripts(0, 0);
        } else {
            const int64_t now = scripts->call_ns();
            monitor->scripts(now - lua_before_.value_or(now), static_cast<int64_t>(scripts->memory_used()));
            lua_before_ = now;
        }
        report_overruns();
    }
    void layout_done(std::chrono::steady_clock::time_point start, const UpdateStats& stats) {
        if (monitor == nullptr || !stats.laid_out) return;
        const auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);
        monitor->layout(took.count(), static_cast<int>(session.ui.elements().size()));
        report_overruns();
    }
    void tree_replaced() { if (monitor != nullptr) monitor->cold_start(); }

    // An event reached a handler of the host.
    void tell(int handler, Event& e) {
        const auto [local_x, local_y] = e.local();
        const float scale = session.ui.metrics().scale();
        const Value answer = host.ask("event", Object{{"handler", handler}, {"type", name(e.type)}, {"time", e.time}, {"target", handle(e.target)},
            {"current", handle(e.current)}, {"phase", name(e.phase)}, {"x", value_of(e.x)}, {"y", value_of(e.y)}, {"localX", value_of(local_x)},
            {"localY", value_of(local_y)}, {"scale", value_of(scale)}, {"button", e.button}, {"buttons", e.buttons}, {"mods", e.mods}, {"clicks", e.clicks},
            {"dx", value_of(e.dx)}, {"dy", value_of(e.dy)}, {"device", name(e.device)}, {"key", e.key}, {"repeat", e.repeat},
            {"action", e.action ? Value(name(*e.action)) : Value()}, {"text", e.text}, {"previous", e.previous}, {"composition", static_cast<int>(e.composition)},
            {"cursor", e.cursor}, {"related", handle(e.related)}, {"reason", name(e.reason)}, {"drag", drag_value(e.drag)}, {"payload", e.payload},
            {"stopped", e.stopped}, {"prevented", e.prevented}});
        if (member(answer, "accept").is_true()) e.accept_drop();
        if (const Value* payload = answer.field("payload")) e.start_drag(*payload);
        if (member(answer, "stop").is_true()) e.stop();
        if (member(answer, "stopNow").is_true()) e.stop_now();
        if (member(answer, "prevent").is_true()) e.prevent();
        if (const std::string* failed = member(answer, "failed").string()) throw std::runtime_error(*failed);
    }

private:
    static const char* state_name(const ActionCall& c) {
        static constexpr const char* kStates[] = {"PENDING", "SUCCEEDED", "FAILED", "CANCELLED", "REJECTED"};
        return kStates[static_cast<int>(c.state)];
    }

    Surroundings surroundings() {
        if (running == nullptr) {
            return {[this](const std::string& id) {
                        const Value v = host.ask("component", id);
                        return v.is_null() ? nullptr : read_document(v);
                    },
                    [this](const std::string& id) {
                        const Value v = host.ask("stylesheet", id);
                        return v.is_null() ? nullptr : read_sheet(v);
                    },
                    [this](const std::string& component, const std::string& reference) { return host.ask("image", Array{component, reference}); },
                    [this](const std::string& component, const std::string& reference) { return host.ask("typeface", Array{component, reference}); },
                    [this](const std::string& reference) -> std::optional<std::pair<double, double>> {
                        const Value v = host.ask("sprite_pivot", reference);
                        const Args p{v};
                        return p.size() == 2 ? std::optional(std::pair(p.number(0), p.number(1))) : std::nullopt;
                    }};
        }
        return {[this](const std::string& id) {
                    const host::ArchivePtr a = running->assets().component(id);
                    return a == nullptr ? nullptr : host::runtime_document(*a);
                },
                [this](const std::string& id) { return running->assets().sheet(id); },
                [this](const std::string& component, const std::string& reference) { return running->assets().image(component, reference); },
                [this](const std::string& component, const std::string& reference) {
                    const host::Typeface face = running->assets().typeface(component, reference);
                    return face == nullptr ? Value() : Value(face->address());
                },
                [this](const std::string& reference) { return running->assets().pivot(reference); }};
    }

    Context context(WidgetTable widgets, const Value& setup) {
        Context c;
        c.widgets = std::move(widgets);
        if (const Array* theme = member(setup, "theme").array()) for (const Value& s : *theme) c.theme.push_back(read_sheet(s));
        c.pixel_grid = static_cast<float>(number(setup, "pixelGrid", 1));
        c.component = found.component;
        c.sheet = found.sheet;
        c.sprite_pivot = found.sprite_pivot;
        if (member(setup, "hostMeasures").is_true()) {
            c.measure = [this](const Element& e, float w, MeasureMode wm, float h, MeasureMode hm, float scale) {
                const Value v = host.ask("measure", Array{handle(const_cast<Element&>(e)), value_of(w), static_cast<int>(wm), value_of(h), static_cast<int>(hm), value_of(scale)});
                const Args size{v};
                return size.size() == 2 ? Size{size.real(0), size.real(1)} : Size{};
            };
            c.baseline = [this](const Element& e, float w, float h, float scale) {
                const Value v = host.ask("baseline", Array{handle(const_cast<Element&>(e)), value_of(w), value_of(h), value_of(scale)});
                return v.number() == nullptr ? h : static_cast<float>(*v.number());
            };
        } else {
            c.measure = [this](const Element& e, float w, MeasureMode wm, float h, MeasureMode hm, float scale) { return texts.measure(e, w, wm, h, hm, scale); };
            c.baseline = [this](const Element& e, float w, float h, float scale) { return texts.baseline(e, w, h, scale); };
        }
        return c;
    }

    InputHost input_host() {
        InputHost h;
        h.text_line = [this](const Element& e) { return texts.text_line(e, session.ui.metrics().scale()); };
        h.matches = [this](const std::string& pattern, const std::string& text) {
            const Value v = host.ask("matches", Array{pattern, text});
            if (const std::string* problem = v.string()) throw std::invalid_argument(*problem);
            return v.is_true();
        };
        h.read_clipboard = [this] {
            const Value v = host.ask("paste", {});
            return v.string() == nullptr ? std::string() : *v.string();
        };
        h.write_clipboard = [this](const std::string& text) { host.ask("copy", text); };
        return h;
    }

    // Null: done. "unknown", or [the problem].
    HostAnswer draw(const char* question, const HostDraw& d, std::string& problem) {
        static constexpr const char* kKinds[] = {"provider", "surface", "symbol", "widget"};
        const Value answer = host.ask(question, Array{kKinds[static_cast<int>(d.kind)], d.name, handle(const_cast<Element&>(d.element)), value_of(d.rect),
            value_of(d.scale), static_cast<double>(d.color), static_cast<double>(d.shadow)});
        if (answer.is_null()) return HostAnswer::kDone;
        const Args failure{answer};
        if (failure.size() == 0) return HostAnswer::kUnknown;
        problem = failure.text(0);
        return HostAnswer::kFailed;
    }

    PaintHost paint_host() {
        PaintHost h;
        h.draw = [this](mp_surface&, const HostDraw& d, std::string& problem) { return draw("draw", d, problem); };
        h.prepare = [this](const HostDraw& d, std::string& problem) { return draw("prepare", d, problem); };
        h.field = [this](const Element& e, const TextFieldGeometry& g, const TextLine& line) -> std::optional<FieldState> {
            const auto field = session.input.existing_text_field(&e);
            if (field == nullptr) return std::nullopt;
            const TextEdit& edit = field->edit;
            FieldState s;
            s.shown = field->shown();
            s.scroll_x = field->scroll_x(g, line);
            if (e.has_state("focus") && edit.has_selection()) {
                s.selection_start = field->shown_text_index(edit.selection_start());
                s.selection_end = field->shown_text_index(edit.selection_end());
            }
            s.composing = edit.composing();
            if (s.composing) {
                s.preedit_start = field->shown_text_index(edit.caret());
                s.preedit_end = s.preedit_start + edit.preedit_length();
            }
            if (field->caret_visible(session.input.settings.caret_blink, session.ui.reduced_motion())) s.caret = field->shown_caret();
            return s;
        };
        h.canvas = [this](const Element& e) -> std::optional<CanvasCommands> {
            const auto view = scripts == nullptr ? std::nullopt : scripts->canvas(e.key);
            return view ? std::optional(CanvasCommands{view->floats, view->strings, view->textures}) : std::nullopt;
        };
        return h;
    }

    void report_overruns() { for (Diagnostic& d : monitor->take_findings()) session.ui.report(std::move(d)); }

    void sweep() {
        std::erase_if(elements_, [](const auto& e) { return e.second.expired(); });
        std::erase_if(handles_, [](const auto& h) { return h.second.second.expired(); });
        sweep_at_ = std::max<std::size_t>(256, 2 * elements_.size());
    }

    std::unordered_map<const Element*, std::pair<int64_t, std::weak_ptr<Element>>> handles_;
    std::unordered_map<int64_t, std::weak_ptr<Element>> elements_;
    int64_t last_handle_ = 0;
    std::size_t sweep_at_ = 256;
    std::vector<std::shared_ptr<DragSession>> drags_;
    std::map<int64_t, CallPtr> calls_;
    int64_t last_call_ = 0;
    std::optional<int64_t> lua_before_;  // the time in Lua at the end of the last frame
};

// --- Operations ---------------------------------------------------------------------------------------------------------

namespace {

using Op = Value (*)(mui_instance&, const Args&);

// What a host reads of an element that changes on its own.
Value fact(mui_instance& m, Element& e, const std::string& name) {
    if (name == "rect") return value_of(e.rect);
    if (name == "layoutRect") return value_of(e.layout_rect);
    if (name == "paintBounds") return value_of(e.bounds);
    if (name == "scroll") return Array{value_of(e.scroll_x), value_of(e.scroll_y), value_of(e.max_scroll_x), value_of(e.max_scroll_y)};
    if (name == "scrolls") return e.scroll_container();
    if (name == "visible") return e.visible();
    if (name == "collapsed") return e.collapsed();
    if (name == "enabledInHierarchy") return e.enabled_in_hierarchy();
    if (name == "states") return list_of_text(e.states);
    if (name == "classes") return list_of_text(e.classes);
    if (name == "children") return m.handles(e.children);
    if (name == "parent") return m.handle(e.parent_element());
    throw std::invalid_argument("no fact " + name);
}

// What styled the element: matching rules, lowest precedence first, then for each property who won.
Value trace(Instance& ui, Element& e) {
    Array rules;
    std::map<std::string, Value, std::less<>> winners;
    for (const Match& m : match_rules(e, ui.sheets())) {
        const Rule& rule = m.binding->sheet->source->rules[m.rule];
        for (const auto& [property, value] : rule.style) winners[property] = Object{{"layer", "RULE"}, {"rule", value_of(rules.size())}, {"value", value}};
        rules.push_back(Object{{"sheet", m.binding->sheet->id}, {"index", value_of(m.rule)}, {"selector", rule.selector}, {"specificity", m.specificity},
            {"rank", m.binding->rank}, {"style", value_of(rule.style)}});
    }
    const auto over = [&](const char* layer, const std::string& property, const Value* v) {
        if (v != nullptr) winners[property] = Object{{"layer", layer}, {"value", *v}};
    };
    for (const auto& [property, value] : e.node->style) over("INLINE", property, &value);
    for (const auto& [name, layer] : {std::pair("OVERRIDE", Layer::kOverride), std::pair("BINDING", Layer::kBinding), std::pair("LOCAL", Layer::kLocal), std::pair("ANIMATION", Layer::kAnimation)}) {
        for (const auto& [property, value] : e.layer_styles(layer)) over(name, property, &value);
    }
    return Object{{"rules", std::move(rules)}, {"winners", value_of(winners)}};
}

Value update_stats(const UpdateStats& s) { return Array{s.styles, s.records, s.remeasured, s.rects, s.laid_out}; }

PlayOptions play_options(const Value& v) {
    PlayOptions o;
    if (const std::string* clock = member(v, "clock").string()) o.clock = *clock;
    o.speed = number(v, "speed", 1);
    o.loop = from_word<Loop>(text(v, "loop"));
    o.blend = number(v, "blend", 0);
    o.fill = fill_of(text(v, "fill"));
    o.at = number(v, "at", 0);
    o.restart = !v.field("restart") || member(v, "restart").is_true();
    o.add = member(v, "add").is_true();
    return o;
}

TweenOptions tween_options(const Value& v) {
    TweenOptions o;
    o.delay = number(v, "delay", 0);
    if (const std::string* clock = member(v, "clock").string()) o.clock = *clock;
    o.fill = fill_of(text(v, "fill"));
    o.from = map_of(member(v, "from"));
    o.add = member(v, "add").is_true();
    return o;
}

// 0: nobody listens.
Listener listener(mui_instance& m, int64_t id) {
    if (id == 0) return {};
    return [&m, id](int64_t token, Signal signal, const std::string& event) {
        static constexpr const char* kSignals[] = {"event", "finished", "stopped"};
        m.host.ask("animation", Array{value_of(id), value_of(token), kSignals[static_cast<int>(signal)], event});
    };
}

DataHost data_host(const Host& host) {
    DataHost d;
    d.root = [&host](const std::string& name) { return host.ask("root", name); };
    d.action = [&host](const std::string& id) { return host.ask("action", id); };
    d.state = [&host](const std::string& root, bool observe) { return host.ask("state", Array{root, observe}); };
    d.unobserve = [&host](const std::string& root) { host.ask("unobserve", root); };
    d.validate = [&host](const Value& edit) { return host.ask("validate", edit); };
    d.start = [&host](const Value& call) { return host.ask("start", call); };
    d.cancel = [&host](int64_t token) { return host.ask("cancel", value_of(token)); };
    return d;
}

ScriptHost script_host(const mui_instance& m) {
    ScriptHost h;
    const Host& host = m.host;
    if (m.running != nullptr) {
        h.script = [&m](const std::string& id) { return m.running->assets().script(id); };
        h.graphs = [&m](const Document& d) { return m.graphs(d.id); };
    } else {
        h.script = [&host](const std::string& id) -> std::optional<std::string> {
            const Value v = host.ask("script", id);
            return v.string() == nullptr ? std::nullopt : std::optional(*v.string());
        };
        h.graphs = [&host](const Document& d) { return host.ask("graphs", d.id); };
    }
    h.play_sound = [&host](const std::string& id, const Value& options) { host.ask("sound", Array{id, options}); };
    h.navigate = [&host](const std::string& target, const Value& arguments) { return host.ask("navigate", Array{target, arguments}).is_true(); };
    h.request_close = [&host] { host.ask("request_close", {}); };
    h.log = [&host](Diagnostic::Severity level, const std::string& line) { host.ask("script_log", Array{severity_name(level), line}); };
    return h;
}

std::vector<author::HostRequirement> declared_hosts(const mui_instance& m) {
    if (m.running == nullptr) throw std::logic_error("only a document of mui_open_document knows its contracts");
    return m.running->imported().document()->manifest.host_apis;
}

ScriptRuntime& scripts_of(const mui_instance& m) {
    if (m.scripts == nullptr) throw std::logic_error("the document's scripts are not loaded");
    return *m.scripts;
}
GraphDebugger& debugger_of(const mui_instance& m) {
    GraphDebugger* d = scripts_of(m).debugger();
    if (d == nullptr) throw std::logic_error("graphs were not compiled for debugging");
    return *d;
}

// The host's converter: its result type, and whether it converts back.
Converters converters_of(const Host& host) {
    return [&host](const std::string& name) -> std::shared_ptr<const Converter> {
        const Value v = host.ask("converter", name);
        if (v.is_null()) return nullptr;
        const auto way = [&host, name](bool back) {
            return [&host, name, back](const Value& in) -> std::optional<Value> {
                const Value out = host.ask("convert", Array{name, back, in});
                if (const std::string* failed = member(out, "failed").string()) throw std::runtime_error(*failed);
                const Value* value = out.field("value");
                return value == nullptr ? std::nullopt : std::optional(*value);
            };
        };
        return std::make_shared<const Converter>(Converter{DataType::read(member(v, "result")), way(false), member(v, "back").is_true() ? way(true) : Converter::Function()});
    };
}

std::optional<std::map<std::string, int, std::less<>>> contracts_of(const Value& v) {
    if (v.is_null()) return std::nullopt;
    std::map<std::string, int, std::less<>> out;
    if (const Object* o = v.object()) for (const auto& [id, version] : *o) out.emplace(id, version.number() == nullptr ? 1 : static_cast<int>(*version.number()));
    return out;
}

Value value_of(const BindingStatus& s) {
    static constexpr const char* kStates[] = {"ACTIVE", "NULL", "LOADING", "MISSING", "FAILED", "INVALID", "WRITE_ONLY"};
    return Array{kStates[static_cast<int>(s.state)], s.detail};
}

Value value_of(const DataState& s) {
    switch (s.kind) {
        case DataState::Kind::kReady: return Object{{"ready", s.value}};
        case DataState::Kind::kLoading: return "loading";
        case DataState::Kind::kFailed: return Object{{"failed", s.message}};
        default: return "missing";
    }
}
Value value_of(const ListChange& c) {
    switch (c.kind) {
        case ListChange::Kind::kInsert: return Array{"insert", c.index, c.item};
        case ListChange::Kind::kRemove: return Array{"remove", c.index};
        case ListChange::Kind::kUpdate: return Array{"update", c.index, c.item};
        default: return Array{"move", c.index, c.to};
    }
}
Value paths(const std::vector<DataPath>& list) {
    Array out;
    for (const DataPath& p : list) out.push_back(p.text());
    return out;
}
CallSite site_of(const Args& a, std::size_t i) {
    using Origin = CallSite::Origin;
    return {a.text(i), named<Origin>(a.text(i + 1), {{"BINDING", Origin::kBinding}, {"SCRIPT", Origin::kScript}, {"GRAPH", Origin::kGraph}, {"HOST", Origin::kHost}})};
}
// A call that does not fit the contract: {error: its code, message}.
template <typename Fn>
Value checked(Fn&& fn) {
    try {
        return fn();
    } catch (const ActionError& e) {
        return Object{{"error", e.code}, {"message", e.what()}};
    }
}

Scope& scope_of(const mui_instance& m) {
    if (m.session.scope == nullptr) throw std::logic_error("the document is not bound to a host");
    return *m.session.scope;
}
Binder& binder_of(const mui_instance& m) {
    if (m.session.binder == nullptr) throw std::logic_error("the document is not bound to a host");
    return *m.session.binder;
}
ListBinding& list_of(const mui_instance& m, const Args& a) {
    ListBinding* list = binder_of(m).list(m.element(a, 0));
    if (list == nullptr) throw std::invalid_argument("no list");
    return *list;
}

Value value_of(const AccessibleNode& n) {
    Array children;
    for (const AccessibleNode& c : n.children) children.push_back(value_of(c));
    return Object{{"key", n.key}, {"role", n.role}, {"name", n.name}, {"description", n.description}, {"value", n.value}, {"states", list_of_text(n.states)},
        {"bounds", value_of(n.bounds)}, {"hints", list_of_text(n.hints)}, {"children", std::move(children)}};
}

const std::unordered_map<std::string_view, Op>& operations() {
    static const std::unordered_map<std::string_view, Op> kOps = {
        // The tree.
        {"root", [](mui_instance& m, const Args&) -> Value { return m.handle(m.session.ui.root()); }},
        {"find", [](mui_instance& m, const Args& a) -> Value { return m.handle(m.session.ui.find(a.text(0))); }},
        {"elements", [](mui_instance& m, const Args&) -> Value { return m.handles(m.session.ui.elements()); }},
        {"select", [](mui_instance& m, const Args& a) -> Value { return m.handles(m.session.ui.select(a.text(0))); }},
        {"alive", [](mui_instance& m, const Args& a) -> Value { return m.find(a.at(0)) != nullptr; }},
        {"about", [](mui_instance& m, const Args& a) -> Value {  // what never changes
            const Element& e = m.element(a, 0);
            return Object{{"key", e.key}, {"id", e.node->id}, {"name", e.node->name}, {"type", e.node->type}, {"component", e.component_id}, {"depth", e.component_depth}};
        }},
        {"fact", [](mui_instance& m, const Args& a) -> Value { return fact(m, m.element(a, 0), a.text(1)); }},
        {"insert", [](mui_instance& m, const Args& a) -> Value { return m.handle(m.session.ui.insert(m.element(a, 0), a.whole(1), read_node(a.at(2)))); }},
        {"remove", [](mui_instance& m, const Args& a) -> Value { m.session.ui.remove(m.element(a, 0)); return {}; }},
        {"scopes", [](mui_instance& m, const Args&) -> Value {
            Array out;
            for (const AuthoringScope& s : m.session.ui.scopes()) out.push_back(Array{s.key, s.document->id});
            return out;
        }},
        {"reload", [](mui_instance& m, const Args& a) -> Value {
            m.assets.forget();
            const ReloadReport r = m.session.reload(read_document(a.at(0)));
            m.tree_replaced();
            return Array{list_of_text(r.kept), list_of_text(r.dropped), list_of_text(r.added)};
        }},
        // One element's layers. A missing value clears.
        {"prop", [](mui_instance& m, const Args& a) -> Value { return m.element(a, 0).prop(a.text(1)); }},
        {"base_prop", [](mui_instance& m, const Args& a) -> Value { return m.element(a, 0).base_prop(a.text(1)); }},
        {"params", [](mui_instance& m, const Args& a) -> Value { return m.element(a, 0).component_params; }},
        {"style", [](mui_instance& m, const Args& a) -> Value { return value_of(m.element(a, 0).computed); }},
        {"base_style", [](mui_instance& m, const Args& a) -> Value { return value_of(m.element(a, 0).base); }},
        {"write", [](mui_instance& m, const Args& a) -> Value {  // as a script writes: false when refused
            Element& e = m.element(a, 0);
            const std::string &kind = a.text(1), &name = a.text(2);
            if (kind == "prop") return e.write_prop(name, a.at(3));
            if (kind == "style") return e.write_style(name, a.at(3));
            if (kind == "class") return e.write_class(name, a.flag(3));
            throw std::invalid_argument("not a target: " + kind);
        }},
        {"put_prop", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).set_prop(layer_of(a.text(1)), a.text(2), a.size() > 3 ? &a.at(3) : nullptr); return {}; }},
        {"put_style", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).set_style(layer_of(a.text(1)), a.text(2), a.size() > 3 ? &a.at(3) : nullptr); return {}; }},
        {"clear_class", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).set_class(Layer::kLocal, a.text(1), std::nullopt); return {}; }},
        {"layer_prop", [](mui_instance& m, const Args& a) -> Value { const Value* v = m.element(a, 0).layer_prop(layer_of(a.text(1)), a.text(2)); return v == nullptr ? Value() : *v; }},
        {"layer_style", [](mui_instance& m, const Args& a) -> Value { const Value* v = m.element(a, 0).layer_style(layer_of(a.text(1)), a.text(2)); return v == nullptr ? Value() : *v; }},
        {"local_targets", [](mui_instance& m, const Args& a) -> Value { return list_of_text(m.element(a, 0).local_targets()); }},
        {"binding_mode", [](mui_instance& m, const Args& a) -> Value {
            const auto mode = m.element(a, 0).binding_mode(a.text(1));
            return mode ? Value(static_cast<int>(*mode)) : Value();
        }},
        {"set_state", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).set_state(a.text(1), a.flag(2)); return {}; }},
        {"set_enabled", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).set_enabled(a.flag(1)); return {}; }},
        {"scroll_to", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).scroll_to(a.real(1), a.real(2)); return {}; }},
        {"scroll_into_view", [](mui_instance& m, const Args& a) -> Value { m.element(a, 0).scroll_into_view(); return {}; }},
        {"trace", [](mui_instance& m, const Args& a) -> Value { return trace(m.session.ui, m.element(a, 0)); }},
        // Findings.
        {"diagnostics", [](mui_instance& m, const Args&) -> Value {
            Array out;
            for (const Diagnostic& d : m.session.ui.diagnostics()) out.push_back(value_of(d));
            return out;
        }},
        {"report", [](mui_instance& m, const Args& a) -> Value {
            using Severity = Diagnostic::Severity;
            m.session.ui.report({named<Severity>(a.text(0), {{"ERROR", Severity::kError}, {"WARNING", Severity::kWarning}, {"INFO", Severity::kInfo}}), a.text(1), a.text(2), a.text(3)});
            return {};
        }},
        // Updating by hand; mui_frame and mui_layout do all of it in order.
        {"metrics", [](mui_instance& m, const Args& a) -> Value { m.session.ui.set_metrics({a.real(0), a.real(1), a.real(2), a.real(3)}); return {}; }},
        {"preferences", [](mui_instance& m, const Args& a) -> Value {
            m.session.ui.set_reduced_motion(a.flag(0));
            if (std::exchange(m.texts.text_scale, a.real(1)) != a.real(1)) m.session.ui.remeasure_all();
            return {};
        }},
        {"house_typeface", [](mui_instance& m, const Args& a) -> Value {
            const auto* object = reinterpret_cast<const mp_object*>(static_cast<uintptr_t>(a.number(0)));
            const auto* face = mason::paint::get<sk_sp<SkTypeface>>(object);
            m.texts.set_typeface(face == nullptr ? nullptr : *face);
            m.session.ui.remeasure_all();
            return {};
        }},
        {"assets_changed", [](mui_instance& m, const Args&) -> Value { m.assets.forget(); m.session.ui.remeasure_all(); return {}; }},
        {"pointer", [](mui_instance& m, const Args& a) -> Value { m.session.ui.set_pointer(a.size() == 2 ? a.real(0) : NAN, a.size() == 2 ? a.real(1) : NAN); return {}; }},
        {"subpixel_animation", [](mui_instance& m, const Args& a) -> Value { m.session.ui.set_subpixel_animation(a.flag(0)); return {}; }},
        {"update", [](mui_instance& m, const Args&) -> Value {
            const auto start = std::chrono::steady_clock::now();
            m.look_again();
            const UpdateStats stats = m.session.update();
            m.layout_done(start, stats);
            return update_stats(stats);
        }},
        {"last_update", [](mui_instance& m, const Args&) -> Value { return update_stats(m.last_update); }},
        {"needs_update", [](mui_instance& m, const Args&) -> Value { return m.session.ui.needs_update(); }},
        {"resolve_styles", [](mui_instance& m, const Args&) -> Value { return m.session.ui.resolve_styles(); }},
        {"dirty_region", [](mui_instance& m, const Args&) -> Value { return value_of(m.session.ui.take_dirty_region()); }},
        {"pixel_grid", [](mui_instance& m, const Args&) -> Value { return value_of(m.session.ui.pixel_grid()); }},
        {"ghost_shown", [](mui_instance& m, const Args&) -> Value { return m.session.ui.pointer_ghost_shown(); }},
        {"known_state", [](mui_instance& m, const Args& a) -> Value { return m.session.ui.known_state(a.text(0)); }},
        {"paint_order", [](mui_instance& m, const Args&) -> Value {
            Array out;
            for (const PaintEntry& e : m.session.ui.paint_order()) out.push_back(Array{m.handle(*e.root), e.layer});
            return out;
        }},
        {"hit", [](mui_instance& m, const Args& a) -> Value { return m.handle(m.session.ui.hit(a.real(0), a.real(1))); }},
        {"hit_design", [](mui_instance& m, const Args& a) -> Value {  // the topmost the host finds eligible, whatever its picking mode
            return m.handle(m.session.ui.hit_if(a.real(0), a.real(1), [&m](const Element& e) { return m.host.ask("eligible", m.handle(const_cast<Element&>(e))).is_true(); }));
        }},
        {"accessibility", [](mui_instance& m, const Args& a) -> Value {
            return value_of(accessibility_tree(m.session.ui, m.session.l10n, m.session.input.focus.focused(), m.session.input.actions, device_of(a.text(0))));
        }},
        {"accessible_role", [](mui_instance& m, const Args& a) -> Value { return accessible_role(m.element(a, 0)); }},
        {"accessible_name", [](mui_instance& m, const Args& a) -> Value { return accessible_name(m.element(a, 0), m.session.l10n); }},
        {"label_text", [](mui_instance& m, const Args& a) -> Value { return label_text(m.element(a, 0), m.session.l10n); }},
        // Localization.
        {"catalog", [](mui_instance& m, const Args& a) -> Value {
            std::map<std::string, std::string> messages;
            if (const Object* o = a.at(1).object()) for (const auto& [key, text] : *o) if (text.string() != nullptr) messages.emplace(key, *text.string());
            m.session.l10n.set_catalog(a.text(0), messages);
            return {};
        }},
        {"locale", [](mui_instance& m, const Args& a) -> Value { m.session.l10n.set_locale(a.text(0)); m.session.l10n.set_pseudo(a.flag(1)); return {}; }},
        // Time.
        {"advance", [](mui_instance& m, const Args& a) -> Value { m.session.advance(a.number(0)); return {}; }},
        {"clock", [](mui_instance& m, const Args& a) -> Value { return m.session.motion.clocks.now(a.text(0)); }},
        {"clock_advance", [](mui_instance& m, const Args& a) -> Value { m.session.motion.clocks.advance(a.text(0), a.number(1)); return {}; }},
        {"clock_set", [](mui_instance& m, const Args& a) -> Value { m.session.motion.clocks.set(a.text(0), a.number(1)); return {}; }},
        {"clock_define", [](mui_instance& m, const Args& a) -> Value { m.session.motion.clocks.define(a.text(0)); return {}; }},
        // Animation. Owners are numbers the host picks with "new_owner"; listeners are its own numbers.
        {"new_owner", [](mui_instance& m, const Args&) -> Value { return static_cast<double>(m.session.motion.animator.new_owner()); }},
        {"tween", [](mui_instance& m, const Args& a) -> Value {  // owner, key, targets, seconds, easing, options, listener
            RecordReader easing(&a.at(4), {}, nullptr);
            return value_of(m.session.motion.animator.tween(static_cast<Animator::Owner>(a.token(0)), a.text(1), map_of(a.at(2)), a.number(3), read_easing(easing), tween_options(a.at(5)), listener(m, a.token(6))));
        }},
        {"play", [](mui_instance& m, const Args& a) -> Value {  // owner, clip, component instance, options, listener
            return value_of(m.session.motion.animator.play(static_cast<Animator::Owner>(a.token(0)), read_clip(a.at(1)), a.text(2), play_options(a.at(3)), listener(m, a.token(4))));
        }},
        {"stop", [](mui_instance& m, const Args& a) -> Value {
            return m.session.motion.animator.stop(a.token(0), named<StopMode>(a.text(1), {{"hold", StopMode::kHold}, {"end", StopMode::kEnd}, {"release", StopMode::kRelease}}));
        }},
        {"seek", [](mui_instance& m, const Args& a) -> Value { return m.session.motion.animator.seek(a.token(0), a.number(1)); }},
        {"set_speed", [](mui_instance& m, const Args& a) -> Value { return m.session.motion.animator.set_speed(a.token(0), a.number(1)); }},
        {"elapsed", [](mui_instance& m, const Args& a) -> Value { const double t = m.session.motion.animator.elapsed(a.token(0)); return std::isnan(t) ? Value() : Value(t); }},
        {"running", [](mui_instance& m, const Args& a) -> Value { return m.session.motion.animator.running(a.token(0)); }},
        {"release", [](mui_instance& m, const Args& a) -> Value { m.session.motion.animator.release(a.text(0), a.text(1)); return {}; }},
        {"release_held", [](mui_instance& m, const Args& a) -> Value { m.session.motion.animator.release_held(static_cast<Animator::Owner>(a.token(0)), a.token(1)); return {}; }},
        {"clear_animations", [](mui_instance& m, const Args& a) -> Value { m.session.motion.animator.clear(static_cast<Animator::Owner>(a.token(0))); return {}; }},
        {"animations", [](mui_instance& m, const Args&) -> Value {
            const Animator& n = m.session.motion.animator;
            return Array{value_of(n.active()), value_of(n.transitions()), value_of(n.channels()), n.animating() || m.session.sprite_changes()};
        }},
        {"machine_set", [](mui_instance& m, const Args& a) -> Value { return value_of(m.session.motion.machines.set(a.text(0), a.text(1), a.text(2), listener(m, a.token(3)))); }},
        {"machine_state", [](mui_instance& m, const Args& a) -> Value { const std::string* s = m.session.motion.machines.state(a.text(0), a.text(1)); return s == nullptr ? Value() : Value(*s); }},
        // Input. Each answers whether the document took it.
        {"pointer_move", [](mui_instance& m, const Args& a) -> Value { return m.session.input.pointer_move(a.real(0), a.real(1)); }},
        {"pointer_leave", [](mui_instance& m, const Args&) -> Value { m.session.input.pointer_leave(); return {}; }},
        {"pointer_down", [](mui_instance& m, const Args& a) -> Value { return m.session.input.pointer_down(a.real(0), a.real(1), a.whole(2), a.whole(3)); }},
        {"pointer_up", [](mui_instance& m, const Args& a) -> Value { return m.session.input.pointer_up(a.real(0), a.real(1), a.whole(2), a.whole(3)); }},
        {"wheel", [](mui_instance& m, const Args& a) -> Value { return m.session.input.wheel(a.real(0), a.real(1), a.real(2), a.real(3), a.whole(4)); }},
        {"key_down", [](mui_instance& m, const Args& a) -> Value { return m.session.input.key_down(a.whole(0), a.whole(1), a.flag(2)); }},
        {"key_up", [](mui_instance& m, const Args& a) -> Value { return m.session.input.key_up(a.whole(0), a.whole(1)); }},
        {"type", [](mui_instance& m, const Args& a) -> Value {
            if (const double* code_point = a.at(0).number()) return m.session.input.text(static_cast<char32_t>(*code_point));
            return m.session.input.text(a.text(0));
        }},
        {"compose", [](mui_instance& m, const Args& a) -> Value { return m.session.input.composition(static_cast<CompositionPhase>(a.whole(0)), a.text(1), a.whole(2)); }},
        {"gamepad", [](mui_instance& m, const Args& a) -> Value { return m.session.input.gamepad(a.whole(0), a.flag(1)); }},
        {"perform", [](mui_instance& m, const Args& a) -> Value { return m.session.input.perform(action_of(a.text(0)), device_of(a.text(1)), a.flag(2)); }},
        {"input_tick", [](mui_instance& m, const Args& a) -> Value { m.session.input.tick(a.number(0)); return {}; }},
        {"input_sync", [](mui_instance& m, const Args&) -> Value { m.session.input.sync(); return {}; }},
        {"input_state", [](mui_instance& m, const Args&) -> Value {
            const Input& in = m.session.input;
            return Object{{"time", in.events.now}, {"x", value_of(in.pointer_x())}, {"y", value_of(in.pointer_y())}, {"buttons", in.held_buttons()}, {"mods", in.modifiers()},
                {"device", name(in.last_device())}, {"captured", m.handle(in.captured())}, {"clicked", m.handle(in.last_click())}};
        }},
        {"input_settings", [](mui_instance& m, const Args& a) -> Value {
            m.session.input.settings = {a.number(0), a.real(1), a.real(2), a.real(3), a.number(4), a.number(5), a.number(6), a.number(7)};
            return {};
        }},
        {"action_map", [](mui_instance& m, const Args& a) -> Value { m.session.input.actions = ActionMap::read(a.at(0)); return {}; }},
        {"cancel_interactions", [](mui_instance& m, const Args& a) -> Value { m.session.input.cancel_interactions(by_name<CancelReason>(a.text(0), 8)); return {}; }},
        {"capture_pointer", [](mui_instance& m, const Args& a) -> Value { return m.session.input.capture_pointer(m.element(a, 0)); }},
        {"release_pointer", [](mui_instance& m, const Args&) -> Value { m.session.input.release_pointer(); return {}; }},
        // Handlers of the host: "event" is asked for each.
        {"listen", [](mui_instance& m, const Args& a) -> Value {  // element, type, trickle down?, the host's number: positive
            const int id = a.whole(3);
            m.session.input.events.on_as(-id, m.element(a, 0), by_name<EventType>(a.text(1), kEventTypes), [&m, id](Event& e) { m.tell(id, e); }, a.flag(2));
            return {};
        }},
        {"unlisten", [](mui_instance& m, const Args& a) -> Value {
            m.session.input.events.off_as(-a.whole(3), m.element(a, 0).key, by_name<EventType>(a.text(1), kEventTypes), a.flag(2));
            return {};
        }},
        // Focus and what opens over the document.
        {"focus", [](mui_instance& m, const Args& a) -> Value { return m.session.input.focus.focus(m.element(a, 0), device_of(a.text(1))); }},
        {"blur", [](mui_instance& m, const Args& a) -> Value { m.session.input.focus.blur(device_of(a.text(0))); return {}; }},
        {"navigate", [](mui_instance& m, const Args& a) -> Value { return m.session.input.focus.navigate(action_of(a.text(0)), device_of(a.text(1))); }},
        {"focus_state", [](mui_instance& m, const Args&) -> Value {
            const Focus& f = m.session.input.focus;
            return Array{m.handle(f.focused()), f.visible(), m.handle(f.active_modal())};
        }},
        {"tab_order", [](mui_instance& m, const Args&) -> Value { return m.handles(m.session.input.focus.tab_order()); }},
        {"open_modal", [](mui_instance& m, const Args& a) -> Value { m.session.input.focus.open(m.element(a, 0), ScopeKind::kModal); return {}; }},
        {"open_popup", [](mui_instance& m, const Args& a) -> Value {  // element, anchor or nil, the host's number for its end or 0
            const int id = a.whole(2);
            std::function<void(DismissReason)> dismissed;
            if (id != 0) dismissed = [&m, id](DismissReason reason) { m.host.ask("dismissed", Array{id, name(reason)}); };
            m.session.input.focus.open(m.element(a, 0), ScopeKind::kPopup, m.find(a.at(1)).get(), std::move(dismissed));
            return {};
        }},
        {"show_popup", [](mui_instance& m, const Args& a) -> Value { m.session.input.show_popup(m.element(a, 0)); return {}; }},
        {"dismiss_popup", [](mui_instance& m, const Args& a) -> Value { return m.session.input.dismiss_popup(m.element(a, 0), by_name<DismissReason>(a.text(1), 6)); }},
        {"close_scope", [](mui_instance& m, const Args& a) -> Value { m.session.input.focus.close(m.element(a, 0)); return {}; }},
        {"scope_open", [](mui_instance& m, const Args& a) -> Value { return m.session.input.focus.scope_of(m.element(a, 0)) != nullptr; }},
        {"tooltip", [](mui_instance& m, const Args&) -> Value {
            const auto& t = m.session.input.tooltips.current();
            if (!t) return {};
            return Object{{"target", m.handle(t->target)}, {"text", t->text}, {"anchor", value_of(t->anchor)}, {"x", value_of(t->x)}, {"y", value_of(t->y)}, {"fromFocus", t->from_focus}};
        }},
        {"text_field", [](mui_instance& m, const Args& a) -> Value {
            const auto f = m.session.input.text_field(&m.element(a, 0));
            if (f == nullptr) return {};
            return Object{{"text", utf8(f->edit.text())}, {"caret", value_of(f->edit.caret())}, {"selectionStart", value_of(f->edit.selection_start())},
                {"selectionEnd", value_of(f->edit.selection_end())}, {"composing", f->edit.composing()}, {"shown", utf8(f->shown())}, {"shownCaret", value_of(f->shown_caret())},
                {"focused", f->focused()}, {"caretVisible", f->caret_visible(m.session.input.settings.caret_blink, m.session.ui.reduced_motion())}};
        }},
        {"select_text", [](mui_instance& m, const Args& a) -> Value {
            if (const auto f = m.session.input.text_field(&m.element(a, 0))) f->edit.select(static_cast<std::size_t>(a.number(1)), static_cast<std::size_t>(a.number(2)));
            return {};
        }},
        // Drag and drop.
        {"drag", [](mui_instance& m, const Args& a) -> Value { return m.drag_value(a.size() == 0 ? m.session.input.drag.session() : m.drag(a.whole(0))); }},
        {"start_drag", [](mui_instance& m, const Args& a) -> Value { return m.drag_value(m.session.input.start_drag(m.element(a, 0), a.at(1), device_of(a.text(2)))); }},
        {"cancel_drag", [](mui_instance& m, const Args& a) -> Value { m.session.input.drag.cancel(by_name<CancelReason>(a.text(0), 8)); return {}; }},
        // Host data and actions.
        {"bind", [](mui_instance& m, const Args& a) -> Value { {  // the scripts' converters come first
            const Converters own = converters_of(m.host), theirs = m.scripts == nullptr ? Converters() : m.scripts->converters();
            m.session.bind(data_host(m.host), contracts_of(a.at(0)), [own, theirs](const std::string& name) {
                std::shared_ptr<const Converter> c = theirs ? theirs(name) : nullptr;
                return c != nullptr ? c : own(name);
            });
            return {};
        }}},
        // The document's own contracts, to a host whose data is native (mason/ui_data.h): nothing is asked for any more.
        {"bind_host", [](mui_instance& m, const Args& a) -> Value {  // the address of a mud_host
            const auto* data = reinterpret_cast<const mud_host*>(static_cast<std::uintptr_t>(a.number(0)));
            std::map<std::string, int, std::less<>> declared;
            for (const author::HostRequirement& h : declared_hosts(m)) declared[h.id] = std::max(declared[h.id], h.version);
            m.session.bind(data_host(data->data, m.session.scope), std::move(declared), [&m](const std::string& name) {
                const Converters scripts = m.scripts == nullptr ? Converters() : m.scripts->converters();
                return scripts ? scripts(name) : nullptr;
            });
            return {};
        }},
        {"data_changed", [](mui_instance& m, const Args& a) -> Value { scope_of(m).changed(a.at(0)); return {}; }},
        {"complete", [](mui_instance& m, const Args& a) -> Value { scope_of(m).complete(a.token(0), a.at(1)); return {}; }},
        {"advance_epoch", [](mui_instance& m, const Args& a) -> Value { scope_of(m).advance_epoch(a.text(0)); return {}; }},
        {"lists_sync", [](mui_instance& m, const Args&) -> Value { binder_of(m).sync(); return {}; }},
        {"revert_edits", [](mui_instance& m, const Args&) -> Value { binder_of(m).revert_edits(); return {}; }},
        // The scope for code instead of a binding or script. Sites are an element key and an origin.
        {"read", [](mui_instance& m, const Args& a) -> Value { return value_of(scope_of(m).read(DataPath::parse(a.text(0)))); }},
        {"type_of", [](mui_instance& m, const Args& a) -> Value { const DataType* t = scope_of(m).type_of(DataPath::parse(a.text(0))); return t == nullptr ? Value() : Value(t->describe()); }},
        {"undeclared", [](mui_instance& m, const Args& a) -> Value { return scope_of(m).undeclared(DataPath::parse(a.text(0))); }},
        {"require_declared", [](mui_instance& m, const Args& a) -> Value {
            return checked([&]() -> Value { scope_of(m).require_declared(DataPath::parse(a.text(0)), site_of(a, 1)); return {}; });
        }},
        {"watch", [](mui_instance& m, const Args& a) -> Value {  // path, the host's number
            const int64_t id = a.token(1);
            m.watches[id] = scope_of(m).watch(DataPath::parse(a.text(0)), [&m, id](const DataState& state, const ListChanges& changes) {
                Array edits;
                for (const ListChange& c : changes) edits.push_back(value_of(c));
                m.host.ask("watched", Array{value_of(id), value_of(state), std::move(edits)});
            });
            return {};
        }},
        {"unwatch", [](mui_instance& m, const Args& a) -> Value {
            const auto watch = m.watches.extract(a.token(0));
            if (watch && watch.mapped() != nullptr) scope_of(m).unwatch(watch.mapped());
            return {};
        }},
        {"invoke", [](mui_instance& m, const Args& a) -> Value { return checked([&]() -> Value { return m.call_value(scope_of(m).invoke(a.text(0), a.at(1), site_of(a, 2))); }); }},
        {"cancel_call", [](mui_instance& m, const Args& a) -> Value { if (const CallPtr c = m.pending_call(a.token(0))) scope_of(m).cancel(c); return {}; }},
        {"stage", [](mui_instance& m, const Args& a) -> Value { const auto problem = scope_of(m).stage(DataPath::parse(a.text(0)), a.at(1), site_of(a, 2)); return problem ? Value(*problem) : Value(); }},
        {"apply_edits", [](mui_instance& m, const Args& a) -> Value { return checked([&]() -> Value { return m.call_value(scope_of(m).apply(a.text(0), site_of(a, 1))); }); }},
        {"apply_all_edits", [](mui_instance& m, const Args& a) -> Value {
            Array out;
            for (const CallPtr& c : scope_of(m).apply_all(site_of(a, 0))) out.push_back(m.call_value(c));
            return out;
        }},
        {"cancel_edits", [](mui_instance& m, const Args& a) -> Value {
            if (a.size() == 0) scope_of(m).cancel_edits();
            else if (a.size() == 1) scope_of(m).cancel_edits(a.text(0));
            else scope_of(m).cancel_edits(a.text(0), DataPath::parse(a.text(1)));
            return {};
        }},
        {"dirty_roots", [](mui_instance& m, const Args&) -> Value { return list_of_text(scope_of(m).dirty_roots()); }},
        {"staged_paths", [](mui_instance& m, const Args& a) -> Value { return paths(scope_of(m).staged_paths(a.text(0))); }},
        {"edit_conflicts", [](mui_instance& m, const Args& a) -> Value { return paths(scope_of(m).conflicts(a.text(0))); }},
        {"edit_error", [](mui_instance& m, const Args& a) -> Value { const std::string* e = scope_of(m).last_error(a.text(0)); return e == nullptr ? Value() : Value(*e); }},
        {"scope", [](mui_instance& m, const Args&) -> Value { return Array{static_cast<double>(scope_of(m).generation()), scope_of(m).closed()}; }},
        {"renew", [](mui_instance& m, const Args& a) -> Value { scope_of(m).renew(a.text(0)); return {}; }},
        {"pending_actions", [](mui_instance& m, const Args&) -> Value {
            Array out;
            for (const CallPtr& c : scope_of(m).pending_calls()) out.push_back(c->spec->id);
            return out;
        }},
        {"watch_count", [](mui_instance& m, const Args&) -> Value { return Array{value_of(scope_of(m).watch_count()), value_of(binder_of(m).cell_watches()), value_of(binder_of(m).bound_elements())}; }},
        {"binding_status", [](mui_instance& m, const Args& a) -> Value { const BindingStatus* s = binder_of(m).status(m.element(a, 0), a.text(1)); return s == nullptr ? Value() : value_of(*s); }},
        {"is_list", [](mui_instance& m, const Args& a) -> Value { return binder_of(m).list(m.element(a, 0)) != nullptr; }},
        {"list", [](mui_instance& m, const Args& a) -> Value {
            const ListBinding& list = list_of(m, a);
            return Object{{"rows", m.handles(list.rows())}, {"items", list.items()}, {"virtualized", list.virtualized()}, {"columns", list.columns()},
                {"first", value_of(list.first_index())}, {"selected", list.selected() == nullptr ? Value() : *list.selected()}, {"status", value_of(list.status)}};
        }},
        {"list_select", [](mui_instance& m, const Args& a) -> Value { list_of(m, a).select(a.token(1)); return {}; }},
        {"provider_widgets", [](mui_instance& m, const Args& a) -> Value {  // of the host's theme: types whose `provider` names a draw provider
            m.painter.provider_widgets.clear();
            for (std::size_t i = 0; i < a.size(); i++) m.painter.provider_widgets.insert(a.text(i));
            return {};
        }},
        // Painting: a theme widget being painted wants its draw provider now.
        {"draw_provider", [](mui_instance& m, const Args& a) -> Value { m.painter.draw_provider(m.element(a, 0)); return {}; }},
        // What it costs, against its budgets: measured from the first "monitor" on. A test may replace some of them there.
        {"monitor", [](mui_instance& m, const Args& a) -> Value {
            if (m.monitor != nullptr) return {};
            Budgets& b = m.budgets;
            b.script_frame_ms = number(a.at(0), "scriptFrameMillis", b.script_frame_ms);
            b.memory_bytes = static_cast<int64_t>(number(a.at(0), "memoryBytes", static_cast<double>(b.memory_bytes)));
            b.layout_ms = number(a.at(0), "layoutMillis", b.layout_ms);
            b.layout_nodes = static_cast<int>(number(a.at(0), "layoutNodes", b.layout_nodes));
            m.monitor = std::make_unique<FrameMonitor>(b);
            return {};
        }},
        {"monitor_state", [](mui_instance& m, const Args&) -> Value {  // with what went over since the last reading; nil: not measured
            if (m.monitor == nullptr) return {};
            const FrameMonitor::Snapshot s = m.monitor->snapshot();
            const Budgets& b = m.monitor->budgets();
            Array over, overruns;
            for (const FrameMonitor::Metric metric : s.over) over.push_back(name(metric));
            for (const FrameMonitor::Overrun& o : m.monitor->take_overruns()) overruns.push_back(o.message);
            return Object{{"kind", name(b.kind)}, {"scriptBudget", b.script_frame_ms}, {"spikeBudget", b.script_spike_ms()}, {"memoryBudget", value_of(b.memory_bytes)},
                {"layoutBudget", b.layout_ms_for(s.nodes)}, {"frames", value_of(s.frames)}, {"scriptLast", s.script_last}, {"scriptMean", s.script_mean}, {"scriptMax", s.script_max},
                {"memory", value_of(s.memory)}, {"memoryPeak", value_of(s.memory_peak)}, {"layouts", value_of(s.layouts)}, {"layoutLast", s.layout_last}, {"layoutMax", s.layout_max},
                {"layoutCold", s.layout_cold}, {"nodes", s.nodes}, {"overrunCount", value_of(s.overruns)}, {"over", std::move(over)}, {"overruns", std::move(overruns)}};
        }},
        // What the document needs of its host's input and does not get: [[capability, element key, reason]].
        {"input_gate", [](mui_instance& m, const Args& a) -> Value {  // language tag, the host's capabilities, the last answer unless something changed?
            Capabilities host;
            if (const Array* all = a.at(1).array()) for (const Value& c : *all) if (c.string() != nullptr) host.insert(*c.string());
            Array out;
            for (const Block& b : a.flag(2) ? m.input_gate.poll(m.session.ui, a.text(0), host) : unmet_input(m.session.ui, a.text(0), host)) {
                out.push_back(Array{b.capability, b.element, b.reason});
            }
            return out;
        }},
        // Code-behind. Loaded before "bind", opened after it.
        {"scripts_load", [](mui_instance& m, const Args& a) -> Value {  // bytes, milliseconds, instructions, graph debug, random hash seed; none: what its budgets allow
            if (m.scripts != nullptr) throw std::logic_error("the document's scripts are loaded already");
            const ScriptOptions limits = a.size() == 0
                ? ScriptOptions{static_cast<std::size_t>(m.budgets.memory_bytes), m.budgets.deadline_ms, 0, false, true}
                : ScriptOptions{static_cast<std::size_t>(a.number(0)), a.number(1), a.token(2), a.flag(3), a.flag(4)};
            m.scripts_debug = limits.graph_debug;
            m.scripts = std::make_unique<ScriptRuntime>(m.session, script_host(m), limits);
            m.scripts->load();
            return {};
        }},
        {"scripts_open", [](mui_instance& m, const Args&) -> Value { scripts_of(m).attach(); scripts_of(m).open(); return {}; }},
        {"scripts_update", [](mui_instance& m, const Args& a) -> Value { scripts_of(m).update(a.number(0)); return {}; }},
        {"scripts_settle", [](mui_instance& m, const Args&) -> Value { scripts_of(m).settle(); return {}; }},
        {"scripts_reload", [](mui_instance& m, const Args&) -> Value { scripts_of(m).reload(); return {}; }},
        {"scripts_close", [](mui_instance& m, const Args&) -> Value { scripts_of(m).close(); return {}; }},
        {"scripts", [](mui_instance& m, const Args&) -> Value {
            const ScriptRuntime& s = scripts_of(m);
            return Object{{"scripted", s.scripted()}, {"closed", s.closed()}, {"time", s.time()}, {"modules", list_of_text(s.modules())}, {"memory", value_of(s.memory_used())},
                {"memoryPeak", value_of(s.memory_peak())}, {"pending", value_of(s.pending())}, {"calls", value_of(s.calls())}, {"callNanos", value_of(s.call_ns())},
                {"lastUpdateNanos", value_of(s.last_update_ns())}, {"consoleRevision", s.console_revision()}};
        }},
        {"script_diagnostics", [](mui_instance& m, const Args&) -> Value {
            Array out;
            for (const ScriptDiagnostic& d : scripts_of(m).diagnostics()) out.push_back(Array{severity_name(d.severity), name(d.code), d.chunk, d.line, d.element, d.message, d.node});
            return out;
        }},
        {"script_console", [](mui_instance& m, const Args&) -> Value {
            Array out;
            for (const ConsoleEntry& e : scripts_of(m).console()) out.push_back(Array{e.time, severity_name(e.level), e.source, e.message});
            return out;
        }},
        {"clear_console", [](mui_instance& m, const Args&) -> Value { scripts_of(m).clear_console(); return {}; }},
        {"graph_sources", [](mui_instance& m, const Args&) -> Value {
            Object out;
            for (const auto& [id, lua] : scripts_of(m).graph_sources()) out.emplace_back(id, lua);
            return out;
        }},
        {"canvas", [](mui_instance& m, const Args& a) -> Value {  // what a script drew: [floats, strings], for tests
            const auto view = scripts_of(m).canvas(m.element(a, 0).key);
            if (!view) return {};
            return Array{Array(view->floats.begin(), view->floats.end()), list_of_text(view->strings)};
        }},
        // The graph debugger. Nodes are "graph#node", ports "graph#node.port".
        {"breakpoint", [](mui_instance& m, const Args& a) -> Value {
            if (a.flag(1)) debugger_of(m).breakpoints.insert(a.text(0));
            else debugger_of(m).breakpoints.erase(a.text(0));
            return {};
        }},
        {"graph_debug", [](mui_instance& m, const Args&) -> Value {
            const GraphDebugger& d = debugger_of(m);
            Object hits;
            for (const auto& [node, hit] : d.hits) hits.emplace_back(node, Array{hit.time, value_of(hit.count)});
            Array paused;
            for (const auto& [token, p] : d.paused()) paused.push_back(Array{value_of(token), p.graph, p.node, p.context});
            return Object{{"breakpoints", list_of_text(d.breakpoints)}, {"hits", std::move(hits)}, {"values", Object(d.values.begin(), d.values.end())},
                {"trace", list_of_text(d.trace)}, {"paused", std::move(paused)}};
        }},
        {"graph_resume", [](mui_instance& m, const Args& a) -> Value { return debugger_of(m).resume(a.token(0)); }},
        {"graph_resume_all", [](mui_instance& m, const Args&) -> Value { debugger_of(m).resume_all(); return {}; }},
        {"graph_clear", [](mui_instance& m, const Args&) -> Value { debugger_of(m).clear_history(); return {}; }},
        {"close", [](mui_instance& m, const Args&) -> Value {
            if (m.scripts != nullptr) m.scripts->close();
            m.session.close();
            return {};
        }},
    };
    return kOps;
}

}  // namespace

// --- The C ABI ----------------------------------------------------------------------------------------------------------

int32_t mui_abi_version(void) { return MUI_ABI_VERSION; }
const char* mui_last_error(void) { return mason::paint::g_error.c_str(); }

mui_instance* mui_open(const uint8_t* setup, int64_t length, const mui_host* host) {
    return guarded([&]() -> mui_instance* { return new mui_instance(read(setup, length), host); }, nullptr);
}

void mui_close(mui_instance* ui) { delete ui; }

// --- A game's documents ---

namespace {

int64_t reported(const Value& v, const uint8_t** report) {
    thread_local std::vector<uint8_t> bytes;
    bytes.clear();
    if (!v.is_null()) encode(v, bytes);
    if (report != nullptr) *report = bytes.data();
    return static_cast<int64_t>(bytes.size());
}
void report_to(const Value& v, const uint8_t** report, int64_t* length) {
    const int64_t n = reported(v, report);
    if (length != nullptr) *length = n;
}

Value value_of(const std::vector<Finding>& all) {
    Array out;
    for (const Finding& f : all) {
        out.push_back(Array{f.is_error() ? "ERROR" : f.severity == Finding::Severity::kWarning ? "WARNING" : "INFO", f.code, f.entry, f.pointer, f.message});
    }
    return out;
}
Value value_of(const host::Refusal& r) { return Object{{"id", r.id}, {"findings", value_of(r.findings)}}; }

std::string string_in(const Value& v, std::string_view key) {
    const std::string* s = member(v, key).string();
    return s == nullptr ? std::string() : *s;
}

Value parsed(const std::string& json) {
    Findings d;
    const auto v = author::parse_json(json, "document", d);
    d.throw_if_errors("Not a UI document");
    return v.value_or(Value());
}

host::ContentLayout layout_of(const Value& v) {
    host::ContentLayout out{string_in(v, "folder")};
    if (const Array* all = member(v, "containers").array()) {
        for (const Value& c : *all) out.containers.push_back({.id = string_in(c, "extension"), .extension = string_in(c, "extension"), .texture = string_in(c, "texture"), .manifest = string_in(c, "manifest")});
    }
    return out;
}

// {uiApi, layoutSemantics: [id], hostApis: {id: version}, providers: {id: version}, roots: {name: {contract, ...}}}
// or the address of the mud_host that has it.
struct OfferValue {
    explicit OfferValue(const Value& v) {
        if (const double* address = v.number()) {
            const auto data = reinterpret_cast<const mud_host*>(static_cast<std::uintptr_t>(*address))->data;
            offer.profile = {HostData::kUiApi, {std::begin(HostData::kLayoutSemantics), std::end(HostData::kLayoutSemantics)}, data->contracts(), data->providers()};
            offer.contract_of = [data](std::string_view root) { return data->contract_of(root); };
            return;
        }
        RecordReader r(&v, {}, nullptr);
        offer.profile = author::read_profile(r);
        if (const Object* all = member(v, "roots").object()) for (const auto& [name, root] : *all) roots.emplace(name, string_in(root, "contract"));
        offer.contract_of = [this](std::string_view root) -> const std::string* {
            const auto it = roots.find(root);
            return it == roots.end() ? nullptr : &it->second;
        };
    }
    OfferValue(const OfferValue&) = delete;
    OfferValue& operator=(const OfferValue&) = delete;

    std::map<std::string, std::string, std::less<>> roots;
    host::Offer offer;
};

}  // namespace

int32_t mui_set_widgets(const uint8_t* in, int64_t in_len) {
    return guarded([&]() -> int32_t {
        const Value v = read(in, in_len);
        std::vector<host::Widget> widgets;
        if (const Array* all = member(v, "widgets").array()) {
            for (const Value& w : *all) {
                RecordReader r(&w, {}, nullptr);
                host::Widget made{r.text("type"), r.optional_int("version", 1, 0, kMaxVersion), member(w, "acceptsChildren").is_true(), member(w, "measured").is_true(), r.text("description")};
                if (const Array* properties = member(w, "properties").array()) {
                    for (const Value& p : *properties) {
                        RecordReader q(&p, {}, nullptr);
                        made.properties.push_back({q.text("name"), from_word<ValueType>(q.text("type")).value_or(ValueType::kString), member(p, "default"), q.text("description"), q.texts("keywords")});
                    }
                }
                if (std::string role = string_in(w, "role"); !role.empty()) made.role = std::move(role);
                widgets.push_back(std::move(made));
            }
        }
        host::WidgetAliases aliases;
        if (const Object* all = member(v, "aliases").object()) for (const auto& [bare, type] : *all) if (type.string() != nullptr) aliases.emplace(bare, *type.string());
        host::set_game_widgets(std::move(widgets), aliases);
        return MUI_OK;
    }, MUI_ERR_ARG);
}

int32_t mui_name_kind(const char* name) {
    return guarded([&]() -> int32_t {
        const std::string_view s = name == nullptr ? std::string_view() : name;
        return (is_theme_name(s) && s != "auto" && s != "none" ? 1 : 0) | (author::supported_widget_version(s) > 0 ? 2 : 0);
    }, 0);
}

void mui_set_log(void (*log)(void* user, int32_t level, const char* line), void* user) {
    struct Sink {
        void (*log)(void*, int32_t, const char*);
        void* user;
    };
    static Sink sink;  // set once, before there is anything to say
    sink = {log, user};
    if (log == nullptr) host::set_log(nullptr);
    else host::set_log([](void* to, host::LogLevel level, const std::string& line) { static_cast<Sink*>(to)->log(static_cast<Sink*>(to)->user, static_cast<int32_t>(level), line.c_str()); }, &sink);
}

mui_document* mui_document_load(const uint8_t* setup, int64_t length, mui_ask ask, void* user, const uint8_t** report, int64_t* report_length) {
    return guarded([&]() -> mui_document* {
        report_to({}, report, report_length);
        const Value v = read(setup, length);
        const host::ReadContent content = Host(ask, user).content();
        const host::ContentLayout layout = layout_of(member(v, "content"));
        const bool exported = member(v, "exported").is_true();
        try {
            host::ImportedPtr made = v.field("path") != nullptr    ? host::ImportedDocument::screen(string_in(v, "name"), string_in(v, "path"), string_in(v, "id"), layout, content)
                                     : v.field("bytes") != nullptr ? host::ImportedDocument::from_bytes(string_in(v, "bytes"), exported, layout, content)
                                                                   : host::ImportedDocument::from_parts(parsed(string_in(v, "json")), exported, layout, content);
            report_to(Object{{"id", made->id()}, {"findings", value_of(made->findings())}}, report, report_length);
            return new mui_document{std::move(made)};
        } catch (const FormatError& e) {
            report_to(Object{{"what", e.what()}, {"findings", value_of(e.findings.list)}}, report, report_length);
            throw;
        } catch (const host::MissingFile& e) {
            report_to(Object{{"what", e.what()}, {"findings", Array()}, {"missing", true}}, report, report_length);
            throw;
        } catch (const author::IoFailure& e) {
            report_to(Object{{"what", e.what()}, {"findings", Array()}}, report, report_length);
            throw;
        }
    }, nullptr);
}

void mui_document_release(mui_document* document) { delete document; }

int64_t mui_document_check(mui_document* document, const uint8_t* offer, int64_t length, mui_ask ask, void* user, const uint8_t** report) {
    return guarded([&]() -> int64_t {
        host::RunningDocument running(document->imported, Host(ask, user).content());
        const OfferValue host(read(offer, length));
        return reported(value_of(host::check_all(running, host.offer)), report);
    }, static_cast<int64_t>(MUI_ERR_STATE));
}

mui_instance* mui_open_document(mui_document* document, const uint8_t* setup, int64_t length, const mui_host* host, const uint8_t** report, int64_t* report_length) {
    return guarded([&]() -> mui_instance* {
        report_to({}, report, report_length);
        const Value v = read(setup, length);
        auto running = std::make_shared<host::RunningDocument>(document->imported, Host(host).content());
        if (const Value* wanted = v.field("offer"); wanted != nullptr && !wanted->is_null()) {
            const OfferValue offer(*wanted);
            if (const auto refused = host::refuse(*running, offer.offer)) {
                report_to(value_of(*refused), report, report_length);
                return mason::paint::fail_null<mui_instance>("the document is refused");
            }
        }
        auto* ui = new mui_instance(std::move(running), v, host);
        ui->trust_derived = member(v, "trustDerived").is_true();
        ui->budgets = Budgets::for_document(document->imported->document()->manifest.features, member(v, "hud").is_true());
        return ui;
    }, nullptr);
}

int64_t mui_replace_document(mui_instance* ui, mui_document* document, const uint8_t* offer, int64_t length, const uint8_t** report) {
    return guarded([&]() -> int64_t {
        auto running = std::make_shared<host::RunningDocument>(document->imported, ui->host.content());
        const OfferValue host(read(offer, length));
        if (const auto refused = host::refuse(*running, host.offer)) return reported(value_of(*refused), report);
        // The old one goes last: what both show is not decoded again.
        const std::shared_ptr<host::RunningDocument> before = std::exchange(ui->running, std::move(running));
        ui->assets_seen = ui->running->assets().revision();
        ui->assets.forget();
        ui->session.reload(host::runtime_document(*document->imported->document()));
        ui->tree_replaced();
        ui->look_again();
        if (ui->scripts != nullptr) ui->scripts->reload();
        return 0;
    }, static_cast<int64_t>(MUI_ERR_STATE));
}

int32_t mui_frame(mui_instance* ui, double seconds) {
    return guarded([&]() -> int32_t {
        ui->session.advance(seconds);
        if (ui->scripts != nullptr) ui->scripts->update(seconds);
        ui->frame_done();
        return MUI_OK;
    }, MUI_ERR_STATE);
}

int32_t mui_layout(mui_instance* ui, float width, float height, float ui_scale, float pixel_ratio) {
    return guarded([&]() -> int32_t {
        const auto start = std::chrono::steady_clock::now();
        ui->look_again();
        Session& s = ui->session;
        ui->last_update = s.layout({width, height, ui_scale, pixel_ratio});
        if (ui->scripts != nullptr) {
            ui->scripts->settle();
            if (s.ui.needs_update()) s.update();  // what a new row's on_open did shows this frame
        }
        ui->layout_done(start, ui->last_update);
        return MUI_OK;
    }, MUI_ERR_STATE);
}

int32_t mui_prepare(mui_instance* ui) {
    return guarded([&]() -> int32_t {
        ui->painter.prepare();
        return MUI_OK;
    }, MUI_ERR_STATE);
}

int32_t mui_paint(mui_instance* ui, mp_surface* surface, float tooltip_scale) {
    return guarded([&]() -> int32_t {
        Session& s = ui->session;
        const auto& tooltip = s.input.tooltips.current();
        const NextChange next = ui->painter.paint(*surface, {s.motion.clocks.now("ui"), s.ui.reduced_motion(), tooltip ? &*tooltip : nullptr, tooltip_scale});
        s.repaint_at(next.at, next.area);
        return MUI_OK;
    }, MUI_ERR_STATE);
}

int64_t mui_call(mui_instance* ui, const char* operation, const uint8_t* in, int64_t in_len, const uint8_t** out) {
    return guarded([&]() -> int64_t {
        try {
            const auto op = operations().find(operation);
            if (op == operations().end()) throw std::invalid_argument(std::string("unknown operation ") + operation);
            const Value arguments = read(in, in_len);
            const Value answer = op->second(*ui, Args{arguments});
            ui->result.clear();
            encode(answer, ui->result);
            *out = ui->result.data();
            return static_cast<int64_t>(ui->result.size());
        } catch (const std::invalid_argument& e) {
            return mason::paint::fail(MUI_ERR_ARG, e.what());
        }
    }, static_cast<int64_t>(MUI_ERR_STATE));
}
