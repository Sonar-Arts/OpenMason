#include "script_check.hpp"

#include "input.hpp"

#include <algorithm>
#include <numeric>

namespace mason::ui::author {

namespace {

constexpr ApiMember kApi[] = {
    // --- ui ---
    {"ui", "api", "", "integer", "The ui API version this host implements.", true},
    {"ui", "document", "", "string", "Logical id of this script's document.", true},
    {"ui", "key", "", "string", "Element key of this script's scope: \"\" for a screen, the instance key for a component.", true},
    {"ui", "root", "", "ui.Element", "The scope root: the screen's root element, or the component instance.", true},
    {"ui", "q", "selector string", "ui.Element", "First element in this scope matching a selector (#name, .class, Type, :state); nil when none matches."},
    {"ui", "qAll", "selector string", "ui.Element[]", "Every element in this scope matching a selector, in tree order."},
    {"ui", "get", "path string", "ui.Element", "Element by stable node-id path relative to this scope (survives renames); nil when absent."},
    {"ui", "param", "name string", "any", "A component parameter of this instance (nil in a screen script)."},
    {"ui", "params", "", "table|nil", "All component parameters of this instance."},
    {"ui", "read", "path string", "any, \"ready\"|\"loading\"|\"missing\"|\"failed\"", "Reads host data at an absolute path (session.online)."},
    {"ui", "watch", "path string, fn fun(value: any, state: string)", "{cancel: fun()}", "Calls fn at the next frame whenever the data at path changes (coalesced)."},
    {"ui", "action", "id string, args table?", "ui.Handle", "Invokes a host action; ui.await the handle for its result."},
    {"ui", "request", "id string, args table?", "ui.Handle", "Invokes a host action without waiting for it."},
    {"ui", "await", "handle ui.Handle", "any, string?", "Waits (inside a task) for an action, animation or timer: result, or nil and a message. Cancelled tasks never resume."},
    {"ui", "async", "fn function, ...any", "", "Starts fn as a task that may ui.await."},
    {"ui", "sleep", "seconds number", "ui.Handle", "A timer handle that completes after the given UI time."},
    {"ui", "converter", "name string, spec {result: string, to: fun(v: any): any, back: (fun(v: any): any)?}", "", "Declares a pure binding converter; result is bool|int|number|string|color|asset|list|object|any (? = nullable)."},
    {"ui", "tween", "el ui.Element, props table<string, any>, duration number?, easing string?, opts {delay: number?, clock: string?, fill: (\"hold\"|\"release\")?, from: table<string, any>?, composite: (\"replace\"|\"add\")?}?", "ui.Handle", "Animates style properties (or prop:<name>) from what is shown through the host sampler (linear, ease-in, ease-out, ease-in-out, step, or cubic-bezier(x1, y1, x2, y2)); a newer animation of a property takes it over, unless composite = \"add\" stacks the targets as deltas on top."},
    {"ui", "play", "clip string, opts {speed: number?, loop: (string|boolean)?, on_event: fun(name: string)?, clock: string?, blend: number?, fill: (\"hold\"|\"release\")?, at: number?, restart: boolean?, reduced: string?, composite: (\"replace\"|\"add\")?}?", "ui.Handle", "Plays a timeline clip of this document on a clock (ui, game or a host clock); blend cross-fades from what is shown, reduced names the reduced-motion alternate, composite = \"add\" stacks the clip's values as deltas on what is shown."},
    {"ui", "stop", "target ui.Handle|string, how (\"hold\"|\"end\"|\"release\")?", "boolean?", "Stops an animation, or this script's playbacks of a clip id: hold the shown values (default), jump to the end, or release to the cascade."},
    {"ui", "seek", "target ui.Handle|string, seconds number", "boolean", "Moves an animation (or a clip's playbacks) to a time; events in between do not fire."},
    {"ui", "speed", "target ui.Handle|string, rate number", "boolean", "Changes the playback rate from now on; 0 pauses."},
    {"ui", "release", "el ui.Element, property string", "", "Hands an animated property (style name or prop:<name>) back to the cascade, through its declared transition."},
    {"ui", "setState", "machine string, state string", "ui.Handle", "Moves a UI state machine of this scope to a state; the handle completes when the state is reached."},
    {"ui", "machineState", "machine string", "string|nil", "Current state of a UI state machine of this scope."},
    {"ui", "clock", "name string?", "number", "Seconds on a clock: ui (default, runs while gameplay is paused), game, or a host clock."},
    {"ui", "metrics", "", "{width: number, height: number, uiScale: number, pixelRatio: number, scale: number}", "The last layout's viewport (device px) and scale (device px per logical px = uiScale x pixelRatio), for documents reproducing a legacy screen's integer pixel maths."},
    {"ui", "sound", "id string, opts table?", "", "Asks the host to play a sound."},
    {"ui", "navigate", "target string, args table?", "", "Asks the host to navigate (an error when it cannot)."},
    {"ui", "close", "", "", "Asks the host to close this screen."},
    {"ui", "focus", "el ui.Element", "boolean", "Moves keyboard focus to an element."},
    {"ui", "emit", "signal string, args table?", "", "Raises a signal the component declares (component scripts only)."},
    {"ui", "on", "name string, fn fun(args: table)", "integer", "Handles a custom event of this document, raised by its code-behind or its graphs (a task)."},
    {"ui", "raise", "name string, args table?", "", "Raises a custom event; its handlers (Lua ui.on and graph 'On Custom Event') run after the current handler."},
    {"ui", "time", "", "number", "Seconds of UI time since this script was opened."},
    {"ui", "log", "...any", "", "Writes to the script console (print does the same)."},
    {"ui", "warn", "...any", "", "Writes a warning to the script console."},
    // --- ui.Element ---
    {"ui.Element", "key", "", "string", "Stable element key (node ids joined through instances).", true},
    {"ui.Element", "name", "", "string|nil", "The #name selector handle."},
    {"ui.Element", "type", "", "string", "Widget type."},
    {"ui.Element", "id", "", "string", "Node id."},
    {"ui.Element", "exists", "", "boolean", "False once the element was removed."},
    {"ui.Element", "parent", "", "ui.Element", "Parent inside this scope; nil at the scope root."},
    {"ui.Element", "children", "", "ui.Element[]", "Children inside this scope."},
    {"ui.Element", "q", "selector string", "ui.Element", "First matching descendant; nil when none matches."},
    {"ui.Element", "qAll", "selector string", "ui.Element[]", "Every matching descendant."},
    {"ui.Element", "prop", "name string", "any", "Effective widget property."},
    {"ui.Element", "set", "name string, value any", "ui.Element", "Sets a widget property (validated; nil clears)."},
    {"ui.Element", "clear", "name string", "ui.Element", "Clears the script's property value."},
    {"ui.Element", "text", "", "string", "The text property."},
    {"ui.Element", "setText", "text any", "ui.Element", "Sets the text property."},
    {"ui.Element", "classes", "", "string[]", "Effective classes."},
    {"ui.Element", "hasClass", "class string", "boolean", ""},
    {"ui.Element", "addClass", "class string", "ui.Element", ""},
    {"ui.Element", "removeClass", "class string", "ui.Element", ""},
    {"ui.Element", "toggleClass", "class string, on boolean?", "ui.Element", "Flips the class when on is nil."},
    {"ui.Element", "style", "property string, value any", "ui.Element", "Sets an inline style property (nil clears)."},
    {"ui.Element", "clearStyle", "property string", "ui.Element", ""},
    {"ui.Element", "computed", "property string", "any", "Computed style value."},
    {"ui.Element", "hasState", "state string", "boolean", ""},
    {"ui.Element", "setState", "state string, on boolean?", "ui.Element", "Sets a built-in or declared custom pseudo-state."},
    {"ui.Element", "enabled", "", "boolean", ""},
    {"ui.Element", "setEnabled", "on boolean?", "ui.Element", ""},
    {"ui.Element", "focus", "", "boolean", ""},
    {"ui.Element", "scrollTo", "x number, y number", "ui.Element", ""},
    {"ui.Element", "rect", "", "number, number, number, number", "x, y, width, height in logical px."},
    {"ui.Element", "on", "event string, fn fun(ev: ui.Event|table), phase \"trickle\"?", "integer", "Registers a handler (a task) for a UI event or a component signal."},
    {"ui.Element", "off", "event string, fn function|integer", "ui.Element", "Removes handlers."},
    {"ui.Element", "canvas", "", "ui.Canvas", "The draw surface of a Canvas element."},
    // --- ui.Canvas ---
    {"ui.Canvas", "capacity", "", "integer", "Buffer size in floats.", true},
    {"ui.Canvas", "clear", "", "ui.Canvas", "Starts a new frame of commands."},
    {"ui.Canvas", "rect", "x number, y number, w number, h number, rgb integer?, alpha number?", "", ""},
    {"ui.Canvas", "circle", "x number, y number, r number, rgb integer?, alpha number?", "", ""},
    {"ui.Canvas", "line", "x0 number, y0 number, x1 number, y1 number, width number?, rgb integer?, alpha number?", "", ""},
    {"ui.Canvas", "sprite", "texture string|integer, x number, y number, w number, h number, u0 number?, v0 number?, u1 number?, v1 number?, alpha number?", "", "u/v in texture pixels; omitted = the whole texture."},
    {"ui.Canvas", "text", "text string|integer, x number, y number, size number?, rgb integer?, alpha number?", "", "y is the baseline."},
    {"ui.Canvas", "number", "value number, x number, y number, size number?, rgb integer?, alpha number?, decimals integer?", "", "Draws a number without building a string."},
    {"ui.Canvas", "clip", "x number, y number, w number, h number", "", ""},
    {"ui.Canvas", "unclip", "", "", ""},
    {"ui.Canvas", "translate", "dx number, dy number", "", ""},
    {"ui.Canvas", "resetTransform", "", "", ""},
    {"ui.Canvas", "used", "", "integer", "Floats written this frame."},
    {"ui.Canvas", "texture", "ref string", "integer", "Registers a texture once."},
    {"ui.Canvas", "str", "text string", "integer", "Registers a string once."},
    {"ui.Canvas", "size", "", "number, number", "Width and height in logical px."},
    // --- ui.Handle ---
    {"ui.Handle", "token", "", "integer", "", true},
    {"ui.Handle", "kind", "", "\"action\"|\"anim\"|\"timer\"", "", true},
    {"ui.Handle", "done", "", "boolean", ""},
    {"ui.Handle", "cancel", "", "", ""},
    // --- ui.Event ---
    {"ui.Event", "type", "", "string", "click, pointer-down, key-down, ...", true},
    {"ui.Event", "target", "", "ui.Element", "", true},
    {"ui.Event", "current", "", "ui.Element", "", true},
    {"ui.Event", "phase", "", "string", "", true},
    {"ui.Event", "x", "", "number?", "pointer events: logical px in the viewport", true},
    {"ui.Event", "y", "", "number?", "pointer events: logical px in the viewport", true},
    {"ui.Event", "button", "", "integer?", "pointer events: the button that changed (0 left, 1 right, 2 middle; -1 moves)", true},
    {"ui.Event", "buttons", "", "integer?", "pointer events: buttons held, bit 1 << button (right-drag sweeps)", true},
    {"ui.Event", "mods", "", "integer?", "pointer and key events: GLFW modifier bits (1 shift, 2 control, 4 alt)", true},
    {"ui.Event", "clicks", "", "integer?", "pointer events: click count of a press", true},
    {"ui.Event", "stop", "", "", "Stops propagation."},
    {"ui.Event", "stopImmediate", "", "", "Stops propagation and the remaining handlers here."},
    {"ui.Event", "prevent", "", "", "Prevents the default action (consumes the input)."},
    {"ui.Event", "accept", "", "", "Accepts a drop (drag-over / drag-drop)."},
    // --- module ---
    {"module", "on_open", "ui ui", "", "After the screen opens (a task: may ui.await)."},
    {"module", "on_close", "ui ui", "", "Before the screen closes (synchronous)."},
    {"module", "update", "dt number", "", "Once per frame."},
    {"module", "on_input", "ev ui.Event", "boolean?", "Raw input before element handlers; true consumes it."},
    {"module", "on_reload", "ui ui", "", "After a hot reload (default: on_open runs again)."},
};

using enum Diagnostic::Severity;

bool is_word_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_word(char c) { return is_word_start(c) || (c >= '0' && c <= '9'); }

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// --- Reading Lua without a parser ---------------------------------------------------------------------------

// Behind the long bracket "[==[ ... ]==]" that opens at `at`, or 0 when none does.
std::size_t long_bracket_end(std::string_view s, std::size_t at) {
    if (at >= s.size() || s[at] != '[') return 0;
    const std::size_t second = s.find_first_not_of('=', at + 1);
    if (second == std::string_view::npos || s[second] != '[') return 0;
    const std::string close = "]" + std::string(second - at - 1, '=') + "]";
    const std::size_t end = s.find(close, second + 1);
    return end == std::string_view::npos ? s.size() : end + close.size();
}

// Behind the comment or string that begins at `at`, or 0 when none does.
std::size_t literal_end(std::string_view s, std::size_t at) {
    if (s.substr(at).starts_with("--")) {
        const std::size_t block = long_bracket_end(s, at + 2);
        return block != 0 ? block : std::min(s.find('\n', at), s.size());
    }
    if (s[at] != '"' && s[at] != '\'') return long_bracket_end(s, at);
    std::size_t end = at + 1;
    while (end < s.size() && s[end] != s[at] && s[end] != '\n') end += s[end] == '\\' ? 2U : 1U;
    return std::min(end + 1, s.size());
}

// `source` with its comments and strings blanked, so that searches see code only; the lines stay.
std::string code_of(const std::string& source) {
    std::string out = source;
    for (std::size_t at = 0; at < source.size();) {
        const std::size_t end = literal_end(source, at);
        if (end == 0) {
            at++;
            continue;
        }
        for (; at < end; at++) if (out[at] != '\n') out[at] = ' ';
    }
    return out;
}

std::size_t skip_spaces(std::string_view s, std::size_t at) { return std::min(s.find_first_not_of(" \t\n\v\f\r", at), s.size()); }

std::string_view word_at(std::string_view s, std::size_t at) {
    if (at >= s.size() || !is_word_start(s[at])) return {};
    std::size_t end = at + 1;
    while (end < s.size() && is_word(s[end])) end++;
    return s.substr(at, end - at);
}

// Calls match(at, behind) where `text` stands in `s`; it answers where to go on, or 0 when it is no match.
template <typename Fn>
void each(std::string_view s, std::string_view text, Fn&& match) {
    for (std::size_t at = s.find(text); at != std::string_view::npos;) {
        const std::size_t next = match(at, at + text.size());
        at = s.find(text, next == 0 ? at + 1 : next);
    }
}

// --- Names --------------------------------------------------------------------------------------------------

std::size_t edit_distance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> row(b.size() + 1);
    std::iota(row.begin(), row.end(), std::size_t{0});
    for (std::size_t i = 1; i <= a.size(); i++) {
        std::size_t diagonal = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); j++) {
            const std::size_t replaced = diagonal + (a[i - 1] == b[j - 1] ? 0 : 1);
            diagonal = row[j];
            row[j] = std::min({row[j - 1] + 1, row[j] + 1, replaced});
        }
    }
    return row[b.size()];
}

// The member of `ui` spelled most like `name`, if any is; the first of several.
std::string_view nearest_member(std::string_view name) {
    std::string_view best;
    std::size_t distance = 3;
    for (const ApiMember& m : kApi) {
        if (m.owner != "ui") continue;
        const std::size_t d = edit_distance(lower(std::string(name)), lower(std::string(m.name)));
        if (d < distance) distance = d, best = m.name;
    }
    return best;
}

bool is_member(std::string_view owner, std::string_view name) {
    return std::ranges::any_of(kApi, [&](const ApiMember& m) { return m.owner == owner && m.name == name; });
}

bool is_event(std::string word) {
    word = lower(std::move(word));
    std::ranges::replace(word, '_', '-');
    for (int i = 0; i < kEventTypes; i++) if (name(static_cast<EventType>(i)) == word) return true;
    return false;
}

std::string squashed(std::string_view name) {  // "on_open" and "onOpen" are one
    std::string out = lower(std::string(name));
    std::erase(out, '_');
    return out;
}

}  // namespace

std::span<const ApiMember> script_api() { return kApi; }

std::vector<ScriptDiagnostic> check_script(const std::string& source, const std::string& chunk) {
    std::vector<ScriptDiagnostic> out;
    if (source.starts_with('\x1b')) {
        out.push_back({kError, ScriptCode::kBinaryScript, chunk, 0, {}, "binary chunks are refused; only Lua source runs", {}});
    } else if (std::string error = script_error(source, chunk); !error.empty()) {
        const auto at = location_of(error).value_or(std::pair(chunk, 0));
        out.push_back({kError, ScriptCode::kSyntax, at.first, at.second, {}, std::move(error), {}});
    }
    const auto found = [&](Diagnostic::Severity severity, std::size_t at, std::string message) {
        const auto line = 1 + std::count(source.begin(), source.begin() + static_cast<std::ptrdiff_t>(at), '\n');
        out.push_back({severity, ScriptCode::kUnknownApi, chunk, static_cast<int>(line), {}, std::move(message), {}});
    };

    const std::string code = code_of(source);
    each(code, "ui.", [&](std::size_t at, std::size_t behind) -> std::size_t {
        const std::string_view member = word_at(code, behind);
        if (member.empty() || (at > 0 && (is_word(code[at - 1]) || code[at - 1] == '.' || code[at - 1] == ':'))) return 0;
        if (!is_member("ui", member)) {
            const std::string_view near = nearest_member(member);
            found(kWarning, at, "ui." + std::string(member) + " is not part of ui API " + std::to_string(kUiApi) + (near.empty() ? "" : "; did you mean ui." + std::string(near) + "?"));
        }
        return behind + member.size();
    });
    each(source, ":on(", [&](std::size_t at, std::size_t behind) -> std::size_t {
        const std::size_t open = skip_spaces(source, behind);
        if (open == source.size() || (source[open] != '"' && source[open] != '\'')) return 0;
        const std::size_t close = source.find_first_of("\"'", open + 1);
        if (close == std::string::npos || source[close] != source[open] || close == open + 1) return 0;
        const std::string event = source.substr(open + 1, close - open - 1);
        if (!is_event(event)) found(kInfo, at, "'" + event + "' is not a UI event; fine if it is a signal of the component instance");
        return close + 1;
    });
    each(code, "function", [&](std::size_t at, std::size_t behind) -> std::size_t {
        const std::size_t start = skip_spaces(code, behind);
        std::string_view name = word_at(code, start);
        std::size_t end = start + name.size();
        if (start == behind || name.empty()) return 0;
        if (end < code.size() && (code[end] == '.' || code[end] == ':')) {  // a member of a table: M.on_open
            name = word_at(code, end + 1);
            end += 1 + name.size();
        }
        const std::size_t parenthesis = skip_spaces(code, end);
        if (name.empty() || parenthesis == code.size() || code[parenthesis] != '(') return 0;
        for (const ApiMember& hook : kApi) {
            if (hook.owner == "module" && name != hook.name && squashed(name) == squashed(hook.name)) {
                found(kWarning, at, std::string(name) + " is never called; did you mean the " + std::string(hook.name) + " hook?");
            }
        }
        return parenthesis + 1;
    });
    return out;
}

}  // namespace mason::ui::author
