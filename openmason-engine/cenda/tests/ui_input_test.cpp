// Input against the Java runtime: fixtures/ui/input/trace.txt holds documents, thousands of random inputs and what the
// Java router did after each. Another trace can be given as an argument.
#include "input.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

// --- The trace's encodings -------------------------------------------------------------------------------------------

Value decoded(std::string_view base64) {
    std::vector<uint8_t> bytes;
    uint32_t bits = 0;
    int have = 0;
    for (const char c : base64) {
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) break;
        bits = (bits << 6) | static_cast<uint32_t>(v);
        if ((have += 6) >= 8) bytes.push_back(static_cast<uint8_t>(bits >> (have -= 8)));
    }
    std::size_t at = 0;
    return decode(bytes, at, kDocumentDepth);
}

std::string escaped(std::string_view s) {
    if (s.empty()) return "%";
    std::string out;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        char hex[4];
        std::snprintf(hex, sizeof hex, "%%%02X", c);
        if (c <= 0x20 || c == '%' || c >= 0x7F) out += hex;
        else out += ch;
    }
    return out;
}

std::string unescaped(std::string_view s) {
    std::string out;
    if (s == "%") return out;
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] != '%') out += s[i];
        else out += static_cast<char>(std::stoi(std::string(s.substr(i + 1, 2)), nullptr, 16)), i += 2;
    }
    return out;
}

template <typename... Parts>
std::string cat(const Parts&... parts) {
    std::ostringstream out;
    const auto put = [&out](const auto& p) {
        if constexpr (std::is_same_v<std::decay_t<decltype(p)>, float>) out << java_text(p);
        else if constexpr (std::is_enum_v<std::decay_t<decltype(p)>>) out << static_cast<int>(p);
        else out << p;
    };
    (put(parts), ...);
    return out.str();
}

std::string key(const Element* e) { return e == nullptr ? "-" : e->key; }
std::string key(const ElementPtr& e) { return key(e.get()); }

// --- One document and its input -----------------------------------------------------------------------------------------

struct Setup {
    WidgetTable widgets;
    std::map<std::string, std::shared_ptr<const Document>> components;
    std::vector<std::shared_ptr<const Node>> templates;
};

// Half-em cells, one per cluster.
TextLine text_line(const Element& e) {
    const float scale = e.owner.metrics().scale(), font = e.computed.length("font-size").px(scale, 18 * scale);
    return {[cell = font * 0.5f](std::u16string_view s) { return static_cast<float>(count_clusters(s)) * cell; }, font * 1.25f, font};
}

struct Rig {
    std::string clipboard;
    std::vector<std::shared_ptr<const Document>> variants;
    const Setup& setup;
    Instance ui;
    Input input;
    std::vector<std::string> log;
    std::map<std::string, std::string> last;
    struct Registered { std::string key; int id; };
    std::vector<Registered> handlers;
    std::shared_ptr<DragSession> drag;
    int depth = 0;

    Rig(const Setup& s, std::vector<std::shared_ptr<const Document>> documents, const Metrics& metrics)
        : variants(std::move(documents)), setup(s), ui(variants.front(), context(s)), input(ui, host()) {
        ui.hooks.forgotten = [this](const std::string& k) { input.forgotten(k); };
        ui.hooks.removing = [this](Element& e) { input.removing(e); };
        ui.set_metrics(metrics);
        ui.update();
        for (int t = 0; t < kEventTypes; t++) input.events.on(ui.root(), static_cast<EventType>(t), [this](Event& e) { log.push_back(seen(e)); }, true);
        frame();
    }

    static Context context(const Setup& s) {
        Context c;
        c.widgets = s.widgets;
        c.component = [&s](const std::string& id) { return s.components.at(id); };
        c.measure = [](const Element& e, float, MeasureMode, float, MeasureMode, float scale) {
            return Size{static_cast<float>(utf16(e.text("text")).size()) * 8.0f * scale, 16.0f * scale};
        };
        return c;
    }

    InputHost host() {
        const auto matches = [](const std::string& pattern, const std::string& text) {
            if (pattern == "[") throw std::invalid_argument("Unclosed character class");
            return std::regex_match(text, std::regex(pattern));
        };
        return {text_line, {}, matches, [this] { return clipboard; }, [this](const std::string& s) { clipboard = s; }};
    }

    void frame() {
        ui.set_pointer(input.pointer_x(), input.pointer_y());
        ui.update();
        input.sync();
        ui.update();
    }

    static std::string seen(const Event& e) {
        const std::string out = cat(e.type, '@', key(e.target));
        const std::string action = e.action ? std::string(name(*e.action)) : "-";
        switch (e.type) {
            case EventType::kPointerDown: case EventType::kPointerUp: case EventType::kPointerMove: case EventType::kPointerEnter:
            case EventType::kPointerLeave: case EventType::kPointerCancel: case EventType::kClick:
                return cat(out, ':', e.x, ',', e.y, ',', e.button, ',', e.buttons, ',', e.mods, ',', e.clicks, ',', e.device);
            case EventType::kWheel: return cat(out, ':', e.x, ',', e.y, ',', e.dx, ',', e.dy, ',', e.mods);
            case EventType::kKeyDown: case EventType::kKeyUp: return cat(out, ':', e.key, ',', e.mods, ',', e.repeat, ',', action);
            case EventType::kTextInput: return cat(out, ':', escaped(e.text));
            case EventType::kComposition: return cat(out, ':', e.composition, ',', escaped(e.text), ',', e.cursor);
            case EventType::kNavigate: case EventType::kSubmit: case EventType::kCancel: return cat(out, ':', action, ',', e.device, ',', e.repeat);
            case EventType::kFocusIn: case EventType::kFocusOut: case EventType::kFocus: case EventType::kBlur:
                return cat(out, ':', key(e.related), ',', e.device);
            case EventType::kChange: case EventType::kCommit: return cat(out, ':', escaped(e.previous), ',', escaped(e.text));
            case EventType::kDismiss: return cat(out, ':', name(e.reason));
            default: return cat(out, ':', e.x, ',', e.y, ',', e.drag == nullptr ? "-" : std::to_string(e.drag->id), ',', e.payload.is_null() ? "-" : escaped(*e.payload.string()));
        }
    }

    void behave(const std::string& what, const std::string& arg, Event& e) {
        std::string line = cat('!', what, '@', key(e.current), '/', name(e.phase));
        if (e.type <= EventType::kClick) line += cat('/', e.local().first, ',', e.local().second);
        log.push_back(line);
        if (depth >= 3) return;
        const struct Nested {
            int& depth;
            explicit Nested(int& d) : depth(d) { depth++; }
            ~Nested() { depth--; }
        } nested(depth);
        Element* el = ui.find(arg);
        if (what == "stop") e.stop();
        else if (what == "now") e.stop_now();
        else if (what == "prevent") e.prevent();
        else if (what == "throw") throw std::runtime_error("java.lang.RuntimeException: boom");
        else if (what == "payload") e.start_drag("p:" + e.current->key);
        else if (what == "accept") e.accept_drop();
        else if (what == "blur") input.focus.blur(Device::kProgram);
        else if (what == "cancel") input.cancel_interactions(CancelReason::kProgram);
        else if (what == "capture") input.capture_pointer(*e.current);
        else if (what == "release") input.release_pointer();
        else if (el == nullptr) return;
        else if (what == "hide") el->write_style("display", "none");
        else if (what == "show") el->write_style("display", "flex");
        else if (what == "disable") el->set_enabled(false);
        else if (what == "remove" && el != &ui.root()) ui.remove(*el);
        else if (what == "focus") input.focus.focus(*el, Device::kProgram);
        else if (what == "dismiss") input.dismiss_popup(*el, DismissReason::kProgram);
        else if (what == "drag") input.start_drag(*el, "c", Device::kKeyboard);
    }

    static Value value(const std::string& s) {
        if (s[0] == 'n') return std::stod(s.substr(1));
        if (s[0] == 's') return unescaped(s.substr(1));
        return s[0] == 't';
    }

    // Runs one operation of the trace; its result as the trace prints it.
    std::string run(const std::vector<std::string>& a) {
        const std::string& op = a[0];
        const auto i = [&](std::size_t n) { return std::stoi(a.at(n)); };
        const auto f = [&](std::size_t n) { return std::stof(a.at(n)); };
        const auto el = [&](std::size_t n) -> Element& {
            Element* e = ui.find(a.at(n));
            if (e == nullptr) throw std::runtime_error("no element " + a[n]);
            return *e;
        };
        const auto text = [](bool b) { return std::string(b ? "true" : "false"); };
        if (op == "m") return text(input.pointer_move(f(1), f(2)));
        if (op == "d") return text(input.pointer_down(f(1), f(2), i(3), i(4)));
        if (op == "u") return text(input.pointer_up(f(1), f(2), i(3), i(4)));
        if (op == "w") return text(input.wheel(f(1), f(2), f(3), f(4), i(5)));
        if (op == "kd") return text(input.key_down(i(1), i(2), i(3) == 1));
        if (op == "ku") return text(input.key_up(i(1), i(2)));
        if (op == "t") return text(input.text(unescaped(a[1])));
        if (op == "tc") return text(input.text(static_cast<char32_t>(i(1))));
        if (op == "c") return text(input.composition(static_cast<CompositionPhase>(i(1)), unescaped(a[3]), i(2)));
        if (op == "g") return text(input.gamepad(i(1), i(2) == 1));
        if (op == "p") return text(input.perform(*action_named(a[1]), static_cast<Device>(i(2)), false));
        if (op == "fo") return text(input.focus.focus(el(1), static_cast<Device>(i(2))));
        if (op == "cap") return text(input.capture_pointer(el(1)));
        if (op == "dp") return text(input.dismiss_popup(el(1), DismissReason::kProgram));
        if (op == "pr") return text(el(1).write_prop(a[2], value(a[3])));
        if (op == "tk") input.tick(std::stod(a[1]));
        else if (op == "l") input.pointer_leave();
        else if (op == "bl") input.focus.blur(Device::kMouse);
        else if (op == "rel") input.release_pointer();
        else if (op == "sd") input.start_drag(el(1), "code", static_cast<Device>(i(2)));
        else if (op == "ci") input.cancel_interactions(static_cast<CancelReason>(i(1)));
        else if (op == "dr") input.drag.drop();
        else if (op == "sp") input.show_popup(el(1));
        else if (op == "om") input.focus.open(el(1), ScopeKind::kModal);
        else if (op == "op") input.focus.open(el(1), ScopeKind::kPopup, a[2] == "-" ? nullptr : &el(2),
            [this, k = a[1]](DismissReason why) { log.push_back(cat("closed:", k, ':', name(why))); });
        else if (op == "cl") input.focus.close(el(1));
        else if (op == "en") el(1).set_enabled(i(2) == 1);
        else if (op == "st") el(1).write_style(a[2], value(a[3]));
        else if (op == "cs") el(1).set_style(Layer::kLocal, a[2], nullptr);
        else if (op == "rm") ui.remove(el(1));
        else if (op == "in") ui.insert(el(1), i(2), setup.templates.at(static_cast<std::size_t>(i(3))));
        else if (op == "row") ui.insert(el(1), i(2), setup.templates.at(static_cast<std::size_t>(i(3))), a[4]);
        else if (op == "rl") {
            input.removing(ui.root());
            ui.reload(variants.at(static_cast<std::size_t>(i(1))));
        } else if (op == "cb") clipboard = unescaped(a[1]);
        else if (op == "sv") {
            input.settings.double_click_time = std::stod(a[1]);
            input.settings.tooltip_delay = std::stod(a[2]);
            input.settings.drag_threshold = input.settings.double_click_distance = f(3);
            input.settings.wheel_step = f(4);
        } else if (op == "mt") ui.set_metrics({f(1), f(2), f(3), 1});
        else if (op == "rc") {
            std::vector<std::pair<Element*, Element*>> rows;
            for (std::size_t n = 1; n + 1 < a.size(); n += 2) rows.emplace_back(&el(n), a[n + 1] == "-" ? nullptr : &el(n + 1));
            input.focus.recycled(rows);
        } else if (op == "on") {
            handlers.push_back({a[1], input.events.on(el(1), static_cast<EventType>(i(2)), [this, what = a[4], arg = a[5]](Event& e) { behave(what, arg, e); }, i(3) == 1)});
        } else if (op == "off") {
            const Registered& h = handlers.at(static_cast<std::size_t>(i(1)));
            input.events.off(h.key, h.id);
        } else throw std::runtime_error("unknown operation " + op);
        return {};
    }

    template <typename Pred>
    std::string keys(Pred&& pred) {
        std::string out;
        for (const Element* e : ui.elements()) if (pred(*e)) out += (out.empty() ? "" : ",") + e->key;
        return out;
    }

    // What changed since the last call.
    std::string changes() {
        std::string out;
        const auto field = [&](const std::string& field_name, const std::string& v) {
            const auto [it, fresh] = last.try_emplace(field_name, v);
            if (!fresh && it->second == v) return;
            it->second = v;
            out += ' ' + field_name + '=' + (v.empty() ? "-" : v);
        };
        const auto with = [&](const char* state) { return keys([state](const Element& e) { return e.states.contains(state); }); };
        field("F", key(input.focus.focused()) + (input.focus.visible() ? "*" : ""));
        field("Fs", with("focus") + "/" + with("focus-visible"));
        std::string s;
        for (const auto& scope : input.focus.scopes()) {
            s += cat(s.empty() ? "" : ",", key(scope->element), scope->kind == ScopeKind::kModal ? ":modal" : ":popup", scope->declared ? 'd' : 'c');
            if (scope->anchor != nullptr) s += "^" + scope->anchor->key;
        }
        field("S", s);
        field("H", with("hover"));
        field("A", with("active"));
        field("I", with("invalid"));
        s.clear();
        for (const Element* e : ui.elements()) if (e->scroll_container() && (e->scroll_x != 0 || e->scroll_y != 0)) s += cat(s.empty() ? "" : ",", e->key, ':', e->scroll_x, ':', e->scroll_y);
        field("P", s);
        for (const Element* e : ui.elements()) {
            const auto t = input.existing_text_field(e);
            if (t == nullptr) continue;
            const TextLine line = text_line(*e);
            const TextFieldGeometry g = TextFieldGeometry::of(*e, line, ui.metrics().scale());
            const TextEdit& x = t->edit;
            field("T:" + e->key, cat(escaped(utf8(x.text())), ':', escaped(utf8(t->shown())), ':', x.selection_start(), '-', x.selection_end(), '@', x.caret(), ':',
                t->shown_caret(), ':', t->shown_text_index(x.selection_start()), '-', t->shown_text_index(x.selection_end()), ':', t->scroll_x(g, line), ':',
                t->focused(), t->caret_visible(0.6, false), x.composing(), ':', g.left, ',', g.top, ',', g.width, ',', g.height));
        }
        const auto& tip = input.tooltips.current();
        field("tip", !tip ? "-" : cat(key(tip->target), ':', escaped(tip->text), ':', tip->x, ',', tip->y, ',', tip->anchor.width, tip->from_focus ? "*" : ""));
        if (input.drag.active()) drag = input.drag.session();
        field("D", drag == nullptr ? "-" : cat(drag->id, ':', key(drag->source), ':', key(drag->acceptor), ':', key(drag->drop_target), ':', drag->outcome, ':',
            drag->cancel_reason ? name(*drag->cancel_reason) : "-", drag->current() ? "c" : "", drag == input.drag.session() ? "L" : ""));
        field("R", cat(key(input.captured()), ':', key(input.last_click()), ':', input.last_device(), ':', input.held_buttons(), ':', input.modifiers(), ':', input.pointer_x(), ',', input.pointer_y()));
        int found = 0;
        s.clear();
        for (const Diagnostic& d : ui.diagnostics()) {
            if (d.code != "EVENT_HANDLER_FAILED" && d.code != "NAV_TARGET_MISSING" && d.code != "PROPERTY_TYPE" && d.code != "BOUND_PROPERTY_WRITE") continue;
            found++;
            s = cat('/', d.code, '/', d.element, '/', escaped(d.message));
        }
        field("X", std::to_string(found) + s);
        s.clear();
        for (const Element* e : input.focus.tab_order()) s += (s.empty() ? "" : ",") + e->key;
        field("O", s);
        return out;
    }
};

// "x <utf-16 hex> <positions>": what every position function answers for every index of a text.
std::string positions(const std::string& hex) {
    std::u16string s;
    for (std::size_t i = 0; i < hex.size(); i += 4) s += static_cast<char16_t>(std::stoi(hex.substr(i, 4), nullptr, 16));
    std::string out;
    const auto digit = [&](std::size_t n) { out += n < 36 ? "0123456789abcdefghijklmnopqrstuvwxyz"[n] : '?'; };
    const auto each = [&](auto&& f) { for (std::size_t i = 0; i <= s.size(); i++) digit(f(s, i)); };
    each(next_cluster);
    each(previous_cluster);
    each(next_word_end);
    each(previous_word_start);
    each([](const auto& t, std::size_t i) { return word_at(t, i).first; });
    each([](const auto& t, std::size_t i) { return word_at(t, i).second; });
    digit(count_clusters(s));
    out += right_to_left(s) ? 'r' : 'l';
    for (std::size_t i = 0; i < s.size(); i++) {
        const bool pair = i + 1 < s.size() && (s[i] & 0xFC00) == 0xD800 && (s[i + 1] & 0xFC00) == 0xDC00;
        const char32_t c = pair ? static_cast<char32_t>(0x10000 + ((s[i] & 0x3FF) << 10) + (s[i + 1] & 0x3FF)) : static_cast<char32_t>(s[i]);
        out += is_letter_or_digit(c) ? '1' : '0';
        if (pair) i++;
    }
    return out;
}

// "map <wire> <answers>": what a remapping reads as, its glyphs, and what keys and buttons do then.
std::string bindings(const Value& wire) {
    const ActionMap map = ActionMap::read(wire);
    const auto digit = [](const std::optional<Action>& a) { return a ? std::to_string(static_cast<int>(*a)) : "-"; };
    std::string out;
    for (std::size_t i = 0; i < kActions; i++) {
        for (const KeyChord& c : map.bindings[i].keys) out += cat(c.key, '/', c.mods, ',');
        out += ':';
        for (const int button : map.bindings[i].buttons) out += cat(button, ',');
        const auto action = static_cast<Action>(i);
        out += cat(':', escaped(map.glyph(action, Device::kKeyboard)), ':', escaped(map.glyph(action, Device::kGamepad)), '|');
    }
    for (const int key : {257, 258, 258, 256, 32, 265, 264, 263, 262, 263, 262, 264, 265, 259, 259, 261, 268, 269, 266, 267, 65, 67, 86, 88, 90, 89, 340, 341, 335, 70, 290, 321, 161}) {
        for (int mods = 0; mods < 32; mods += 3) out += digit(map.for_key(key, mods));
    }
    for (int button = -1; button < 16; button++) out += digit(map.for_button(button));
    return out;
}

void replay(const std::filesystem::path& path) {
    std::ifstream in(path);
    Setup setup;
    std::vector<std::shared_ptr<const Document>> documents;
    std::unique_ptr<Rig> rig;
    int number = 0, steps = 0, texts = 0;
    for (std::string line; std::getline(in, line);) {
        number++;
        std::istringstream words(line);
        std::vector<std::string> a;
        for (std::string w; words >> w && w != "!" && w != ";";) a.push_back(w);
        if (a[0] == "widgets") setup.widgets = WidgetTable::read(decoded(a[1]));
        else if (a[0] == "component") { const auto d = read_document(decoded(a[1])); setup.components[d->id] = d; }
        else if (a[0] == "template") setup.templates.push_back(read_node(decoded(a[1])));
        else if (a[0] == "doc") { if (rig) { rig.reset(); documents.clear(); } documents.push_back(read_document(decoded(a[1]))); }
        else if (a[0] == "open") rig = std::make_unique<Rig>(setup, documents, Metrics{std::stof(a[1]), std::stof(a[2]), std::stof(a[3]), 1});
        else if (a[0] == "x" || a[0] == "map") {
            texts++;
            const std::string got = a[0] == "x" ? positions(a[1]) : bindings(decoded(a[1]));
            if (got == a[2]) continue;
            std::fprintf(stderr, "FAIL %s:%d: %s\n  java   %s\n  native %s\n", path.string().c_str(), number, a[1].c_str(), a[2].c_str(), got.c_str());
            if (++failures > 20) return;
        } else {
            const std::size_t cut = std::min(line.find(" ! "), line.find(" ; "));
            const bool framed = line[cut + 1] == '!';
            rig->log.clear();
            std::string got = line.substr(0, cut + 3) + rig->run(a);
            if (framed) rig->frame();
            for (std::size_t i = 0; i < rig->log.size(); i++) got += (i == 0 ? " E " : "|") + rig->log[i];
            got += rig->changes();
            steps++;
            if (got == line) continue;
            std::fprintf(stderr, "FAIL %s:%d:\n  java   %s\n  native %s\n", path.string().c_str(), number, line.c_str(), got.c_str());
            failures++;
            return;  // what follows depends on it
        }
    }
    CHECK(steps + texts > 1000);
    std::printf("ui_input: %d steps, %d texts\n", steps, texts);
}
// --- What the trace does not show ----------------------------------------------------------------------------------------

Value node(const char* id, const char* type, Object props = {}, Array children = {}) {
    return Object{{"id", id}, {"type", type}, {"props", std::move(props)}, {"children", std::move(children)}};
}

void direct() {
    CHECK(utf16("a\xC3\xA9\xF0\x9F\x91\x8D") == u"a\u00E9\U0001F44D" && utf8(u"a\u00E9\U0001F44D") == "a\xC3\xA9\xF0\x9F\x91\x8D");
    CHECK(utf16("\xFF|\xE2\x82|\xC0\x80|\xED\xA0\x80") == u"\uFFFD|\uFFFD|\uFFFD\uFFFD|\uFFFD");  // malformed input never reaches a field
    CHECK(utf8(std::u16string{0xD800}) == "\xEF\xBF\xBD");

    const WidgetTable widgets = WidgetTable::read(Object{{"widgets", Array{
        Object{{"type", "Box"}, {"acceptsChildren", true}, {"properties", Array{Object{{"name", "actionHints"}, {"type", "object"}}}}},
        Object{{"type", "Button"}, {"acceptsChildren", true}}}}});
    const auto document = read_document(Object{{"id", "t"}, {"kind", "screen"}, {"document", Object{{"root",
        node("root", "Box", {{"actionHints", Object{{"ui.submit", "Select"}, {"ui.previous", "Back"}, {"ui.nope", "x"}}}}, {node("a", "Button"), node("b", "Button")})}}}});
    Context context;
    context.widgets = widgets;
    Instance ui(document, std::move(context));
    ui.set_metrics({100, 100, 1, 1});
    ui.update();
    Input input(ui, {});
    ui.hooks.forgotten = [&](const std::string& k) { input.forgotten(k); };
    ui.hooks.removing = [&](Element& e) { input.removing(e); };

    std::string hints;
    for (const ActionHint& h : action_hints(ui.root(), input.actions, Device::kKeyboard)) hints += h.glyph + "=" + h.label + ";";
    for (const ActionHint& h : action_hints(ui.root(), input.actions, Device::kGamepad)) hints += h.glyph + "=" + h.label + ";";
    CHECK(hints == "Enter=Select;Shift+Tab=Back;A=Select;LB=Back;");

    // A handler added while its element's handlers run waits for the next event; off() during a dispatch likewise.
    std::string log;
    int second = 0;
    input.events.on(*ui.find("a"), EventType::kClick, [&](Event&) {
        log += '1';
        if (second == 0) second = input.events.on(*ui.find("a"), EventType::kClick, [&](Event&) { log += '2'; });
    });
    const auto click = [&](const char* key) {
        input.focus.focus(*ui.find(key), Device::kKeyboard);
        input.perform(Action::kSubmit, Device::kKeyboard, false);
        return std::exchange(log, {});
    };
    CHECK(click("a") == "1" && click("a") == "12");
    input.events.off("a", second);
    CHECK(click("a") == "1");

    // Handlers live as long as their key: through a reload, but not through a removal.
    input.removing(ui.root());
    ui.reload(document);
    ui.update();
    input.sync();
    CHECK(input.focus.focused() == ui.find("a") && click("a") == "1");
    ui.remove(*ui.find("a"));
    ui.insert(ui.root(), 0, read_node(node("a", "Button")));
    ui.update();
    input.sync();
    CHECK(click("a").empty());

    // What only one kind of event can do is that handler's error, reported like any other.
    input.events.on(*ui.find("b"), EventType::kClick, [](Event& e) { e.accept_drop(); });
    CHECK(click("b").empty() && ui.diagnostics().size() == 1 && ui.diagnostics()[0].message == "CLICK handler threw acceptDrop is only valid on DRAG_OVER");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        for (int i = 1; i < argc; i++) replay(argv[i]);
        return failures == 0 ? 0 : 1;
    }
    direct();
    replay(std::filesystem::path(__FILE__).parent_path() / "fixtures" / "ui" / "input" / "trace.txt");
    if (failures == 0) std::puts("ui_input: ok");
    return failures == 0 ? 0 : 1;
}
