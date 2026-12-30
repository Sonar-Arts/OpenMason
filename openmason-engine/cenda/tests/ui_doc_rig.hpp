// What the tests of running UI documents (ui_doc_*_test.cpp) are written with: documents from terse builders, opened through the
// C ABI (mason/ui.h, mason/ui_author.h) as a host opens them, their elements, input, animation, host data, scripts, pictures.
//
//   CASE(a_later_rule_wins) {
//       Ui ui = run(screen("t:ui/order", box("root").kids(label("x", "hi").cls("a", "b")),
//                          sheet("s", rule(".a", "color", "#AAAAAA"), rule(".b", "color", "#BBBBBB"))));
//       CHECK_EQ("#BBBBBB", ui.find("x").style("color"));
//   }
//
// A file is one test: `ui_doc_x` runs its cases, `ui_doc_x <case>...` only those, `ui_doc_x --list` names them. Heavy cases are
// DATA_CASEs: they run as the ctest `ui_doc_x_data` (label "data", never on CI) = `ui_doc_x --data`. main() is in ui_doc_rig.cpp.
//
// Words are those of the runtime's Java API in capitals ("CLICK", "GAMEPAD", "OUTSIDE_POINTER"), an unknown one throws.
#pragma once

#include "geometry.hpp"
#include "value.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

struct mp_surface;

namespace doc_rig {

using mason::ui::Array;
using mason::ui::Object;
using mason::ui::Rect;
using mason::ui::Value;
using Strings = std::vector<std::string>;

class Element;

// --- Values ---------------------------------------------------------------------------------------------------------------

inline Value to_value(const Value& v) { return v; }
inline Value to_value(std::nullptr_t) { return {}; }
inline Value to_value(bool b) { return b; }
inline Value to_value(const char* s) { return s; }
inline Value to_value(const std::string& s) { return s; }
inline Value to_value(const Object& o) { return o; }
inline Value to_value(const Array& a) { return a; }
Value to_value(const Strings& s);
template <typename Number>
    requires(std::is_arithmetic_v<Number> && !std::is_same_v<Number, bool>)
Value to_value(Number n) { return static_cast<double>(n); }

// arr(1, "a") = [1, "a"]; obj("id", 1, "name", "a") = {id: 1, name: "a"}; list("a", "b") = the two strings.
template <typename... Items>
Array arr(const Items&... items) {
    Array out;
    (out.push_back(to_value(items)), ...);
    return out;
}
inline Object obj() { return {}; }
template <typename V, typename... More>
Object obj(const std::string& key, const V& value, const More&... more) {
    Object out;
    out.emplace_back(key, to_value(value));
    for (auto& field : obj(more...)) out.push_back(std::move(field));
    return out;
}
template <typename... Texts>
Strings list(const Texts&... texts) { return Strings{std::string(texts)...}; }

Value json(std::string_view text);                      // throws for what is none
Value get(const Value& v, std::string_view key);        // of an object; null: it has none
Value item(const Value& v, std::size_t i);              // of an array
double number(const Value& v, double fallback = NAN);
std::string text(const Value& v);                       // "" when it is no string
Strings texts(const Value& v);
int utf16_length(std::string_view text);                // what Java calls its length
std::string resource(const std::string& path);          // bytes of a file below engine-ui/src/test/resources: "ui/fixtures/legacy-geometry.json"

// --- Checks ---------------------------------------------------------------------------------------------------------------

std::string show(const Value& v);
std::string show(const Rect& r);
std::string show(const Element& e);
std::string show(const Strings& s);
inline std::string show(const std::string& s) { return s; }
inline std::string show(const char* s) { return s; }
inline std::string show(bool b) { return b ? "true" : "false"; }
template <typename Number>
    requires(std::is_arithmetic_v<Number> && !std::is_same_v<Number, bool>)
std::string show(Number n) { return mason::ui::java_text(static_cast<double>(n)); }
template <typename T>
std::string show(const std::vector<T>& all) {
    std::string out = "[";
    for (const auto& one : all) out += (out.size() > 1 ? ", " : "") + show(one);
    return out + "]";
}

using Where = std::source_location;
void report(bool ok, const char* expression, const std::string& details, const std::string& why, const Where& where);

inline void check(const Where& where, const char* expression, bool ok, const std::string& why = {}) { report(ok, expression, {}, why, where); }

template <typename A, typename B>
bool same(const A& a, const B& b) {
    using X = std::decay_t<A>;
    using Y = std::decay_t<B>;
    if constexpr (std::is_same_v<X, Value> || std::is_same_v<Y, Value>) return to_value(a) == to_value(b);
    else if constexpr (std::is_arithmetic_v<X> && std::is_arithmetic_v<Y>) return static_cast<double>(a) == static_cast<double>(b);
    else if constexpr (std::is_convertible_v<A, std::string_view> && std::is_convertible_v<B, std::string_view>) return std::string_view(a) == std::string_view(b);
    else return a == b;
}
template <typename A, typename B>
void check_equal(const Where& where, const char* expression, const A& expected, const B& actual, const std::string& why = {}) {
    const bool ok = same(expected, actual);
    report(ok, expression, ok ? std::string() : "expected " + show(expected) + "\n    actual   " + show(actual), why, where);
}
void check_near(const Where& where, const char* expression, double expected, double actual, double tolerance, const std::string& why = {});
template <typename Problem, typename Fn>
void check_throws(const Where& where, const char* expression, Fn&& run) {
    std::string instead = "nothing was thrown";
    try {
        run();
    } catch (const Problem&) {
        return report(true, expression, {}, {}, where);
    } catch (const std::exception& e) {
        instead = std::string("threw something else: ") + e.what();
    }
    report(false, expression, instead, {}, where);
}
inline bool is_null(const Value& v) { return v.is_null(); }
template <typename T>
bool is_null(const std::optional<T>& v) { return !v; }
bool is_null(const Element& e);

// The expected value comes first; a text at the end says why. All of them go on after a failure.
#define CHECK(...) ::doc_rig::check(::doc_rig::Where::current(), #__VA_ARGS__, __VA_ARGS__)
#define CHECK_EQ(...) ::doc_rig::check_equal(::doc_rig::Where::current(), #__VA_ARGS__, __VA_ARGS__)
#define CHECK_NEAR(...) ::doc_rig::check_near(::doc_rig::Where::current(), #__VA_ARGS__, __VA_ARGS__)
#define CHECK_NULL(...) ::doc_rig::check(::doc_rig::Where::current(), "null: " #__VA_ARGS__, ::doc_rig::is_null(__VA_ARGS__))
#define CHECK_NOT_NULL(...) ::doc_rig::check(::doc_rig::Where::current(), "not null: " #__VA_ARGS__, !::doc_rig::is_null(__VA_ARGS__))
// CHECK_THROWS(std::invalid_argument, ui.select(".a$")): invalid_argument = Java's IllegalArgumentException, logic_error = IllegalStateException.
#define CHECK_THROWS(problem, ...) ::doc_rig::check_throws<problem>(::doc_rig::Where::current(), #__VA_ARGS__, [&] { (void)(__VA_ARGS__); })

struct Registration {
    Registration(const char* name, void (*run)(), bool data);
};
#define CASE(name) static void name(); static const ::doc_rig::Registration name##_registered{#name, name, false}; static void name()
#define DATA_CASE(name) static void name(); static const ::doc_rig::Registration name##_registered{#name, name, true}; static void name()

// --- Documents: the names are those of the Java UiDocs --------------------------------------------------------------------

class N;
struct Override { Value value; };
struct Param { Value value; };
struct Slot { Value value; };
struct Signal { Value value; };
struct Contract { Value value; };
struct Transition { Value value; };
struct Rule { Value value; };
struct Sheet {
    std::string id;
    Value value;
};
struct Key { Value value; };
struct Track { Value value; };
struct Clip {
    std::string id;
    Value value;
};
struct State { Value value; };
struct Change { Value value; };
struct Machine {
    std::string id;
    Value value;
};
using Slots = std::vector<std::pair<std::string, std::vector<N>>>;

class N {  // a node, being built
public:
    N(std::string id, std::string type) : id_(std::move(id)), type_(std::move(type)) {}

    N& name(std::string n) { return name_ = std::move(n), *this; }
    N& version(int v) { return version_ = v, *this; }
    template <typename... Classes>
    N& cls(const Classes&... classes) { return (classes_.push_back(Value(std::string(classes))), ...), *this; }
    template <typename V>
    N& prop(const std::string& key, const V& value) { return put(props_, key, to_value(value)); }
    template <typename V>
    N& style(const std::string& key, const V& value) { return put(style_, key, to_value(value)); }
    // mode: "to-target", "two-way", "to-source", "once".
    N& bind(const std::string& target, const std::string& path, const std::string& mode = "to-target", const std::string& converter = {});
    N& data(std::string path) { return data_ = std::move(path), *this; }
    template <typename... Nodes>
    N& kids(const Nodes&... nodes) { return (children_.push_back(nodes.value()), ...), *this; }
    N& kids(const std::vector<N>& nodes) {
        for (const N& n : nodes) children_.push_back(n.value());
        return *this;
    }
    N& instance(Value use) { return instance_ = std::move(use), *this; }

    Value value() const;

private:
    N& put(Object& into, const std::string& key, Value value);

    std::string id_, type_, name_, data_;
    int version_ = 1;
    Array classes_, bindings_, children_;
    Object props_, style_;
    Value instance_;
};

N node(const std::string& id, const std::string& type);
N box(const std::string& id);
N label(const std::string& id, const std::string& text);
// An instance of `component`: inst("a", CARD, obj("title", "Alpha"), {override_style("frame", obj("width", 80))}, {{"body", {box("f")}}}).
N inst(const std::string& id, const std::string& component, const Value& params = {}, const std::vector<Override>& overrides = {}, const Slots& slots = {});
Override override_style(const std::string& target, const Value& style, const Strings& add_classes = {}, const Strings& remove_classes = {});
Override override_props(const std::string& target, const Value& props);

Contract contract(const std::vector<Param>& params, const std::vector<Slot>& slots = {});
Contract contract(const std::vector<Param>& params, const std::vector<Slot>& slots, const std::vector<Signal>& signals);
Signal signal(const std::string& name, const std::vector<Param>& args);  // Java's UiDocument.EventDef: what the component's script may emit
Param param(const std::string& name, const std::string& type, const Value& default_value = {});  // type: "bool", "int", "number", "string", "color", "asset", "list", "object"
Slot slot(const std::string& name, const std::string& host);

// easing: "linear", "ease-in", "ease-out", "ease-in-out", "step"; bezier: arr(x1, y1, x2, y2), which goes before it.
Transition tr(const std::string& property, double duration, const std::string& easing = "linear", double delay = 0, const Value& bezier = {});
Rule rule_of(const std::string& selector, const std::vector<Transition>& transitions, Object style);
// rule(".a", "width", 10, "color", "#FFFFFF"); with transitions: rule(".a:hover", {tr("opacity", 0.2)}, "opacity", 0.5).
template <typename... Style>
Rule rule(const std::string& selector, const std::vector<Transition>& transitions, const Style&... style) { return rule_of(selector, transitions, obj(style...)); }
template <typename... Style>
Rule rule(const std::string& selector, const std::string& key, const Style&... style) { return rule_of(selector, {}, obj(key, style...)); }
Sheet sheet_of(const std::string& id, const Value& variables, const Strings& custom_states, const std::vector<Rule>& rules);
template <typename... Rules>
Sheet sheet(const std::string& id, const Rules&... rules) { return sheet_of(id, {}, {}, std::vector<Rule>{rules...}); }
template <typename... Rules>
Sheet sheet(const std::string& id, const Object& variables, const Strings& custom_states, const Rules&... rules) {
    return sheet_of(id, variables, custom_states, std::vector<Rule>{rules...});
}

// A clip: clip("fade", 1, "once", track("panel", "style:opacity", key(0, 0), key(1, 1))). loop: "once", "loop", "ping-pong".
Key key_of(double time, Value value, const std::string& easing, const Value& bezier);
template <typename V>
Key key(double time, const V& value, const std::string& easing = "linear", const Value& bezier = {}) { return key_of(time, to_value(value), easing, bezier); }
Track track_of(const std::string& target, const std::string& property, const std::vector<Key>& keys);
template <typename... Keys>
Track track(const std::string& target, const std::string& property, const Keys&... keys) { return track_of(target, property, std::vector<Key>{keys...}); }
Clip clip_of(const std::string& id, double duration, const std::string& loop, const std::vector<Track>& tracks, const Array& events = {});
template <typename... Tracks>
Clip clip(const std::string& id, double duration, const std::string& loop, const Tracks&... tracks) { return clip_of(id, duration, loop, std::vector<Track>{tracks...}); }
Clip with_events(const Clip& clip, const std::vector<std::pair<double, std::string>>& events);  // {{0.2, "a"}, {0.5, "b"}}
// machine("look", "interaction", "frame", "normal", {state("normal"), state("hover", "hovered")}, {change("normal", "hover", "hover_in")});
// driver: "manual" or "interaction"; "" where Java has null.
State state(const std::string& name, const std::string& clip = {});
Change change(const std::string& from, const std::string& to, const std::string& clip = {}, double blend = 0, const std::string& reduced = {});
Machine machine(const std::string& id, const std::string& driver, const std::string& element, const std::string& initial, const std::vector<State>& states,
                const std::vector<Change>& changes = {});

// A document as mua_call takes an archive; copies are independent.
struct Doc {
    Object manifest, content;  // content: root, styleSheets, codeBehind, component
    Object styles, graphs, animations, state_machines, scripts;
    Value dependencies;
    Object assets, editor, extra;

    std::string id() const;
    Doc with_style(const Sheet& s) const;  // in the archive; screen() and component() also reference theirs
    Doc with_script(const std::string& part, const std::string& lua) const;
    Doc with_code(const std::string& lua, const std::string& part = "main") const;  // as its code-behind
    Doc with_animation(const Clip& c) const;
    Doc with_state_machine(const Machine& m) const;
    Doc with_graph(const Value& graph) const;       // GraphBuilder::build()
    Doc with_features(const Strings& features) const;  // "ui-scroll", "ui-input", "ui-data", ...: added to what it requires
    // A row of its dependency table. kind: "component", "stylesheet", "script", "texture", "sprites", "image", "font", "sound".
    Doc with_shared(const std::string& id, const std::string& kind, const std::string& bytes = {}, const std::string& source_hint = {}) const;
    Doc with_embedded(const std::string& id, const std::string& kind, const std::string& bytes, const std::string& entry) const;  // entry: "assets/scripts/util.lua"
    Doc with_dependency(const Value& row) const;    // with every field: obj("id", ..., "kind", ..., "sha256", ..., "size", ..., "mode", "shared", ...)
    Doc with_hosts(const Strings& apis) const;      // "t:hud@1"; "t:hud@1?" = optional

    Doc with_root(const N& root) const;
    Doc with_root_field(const std::string& path, const Value& value) const;  // of its root node: "style.width"
    Value root() const;
    Value archive() const;                          // for mua()
    static Doc from(const Value& archive);
    static Doc read(const std::string& omui_bytes);  // throws std::runtime_error with the findings when it is refused
};

Doc document_of(const std::string& id, bool component, const N& root, const Contract* contract, const Strings& sheet_refs, const std::vector<Sheet>& sheets);
template <typename... Sheets>
Doc screen(const std::string& id, const N& root, const Sheets&... sheets) { return document_of(id, false, root, nullptr, {}, std::vector<Sheet>{sheets...}); }
template <typename... Sheets>  // sheet_refs: ids of shared sheets, which come before its own
Doc screen(const std::string& id, const N& root, const Strings& sheet_refs, const Sheets&... sheets) {
    return document_of(id, false, root, nullptr, sheet_refs, std::vector<Sheet>{sheets...});
}
template <typename... Sheets>
Doc component(const std::string& id, const N& root, const Contract& contract, const Sheets&... sheets) {
    return document_of(id, true, root, &contract, {}, std::vector<Sheet>{sheets...});
}
Doc declare(const Doc& doc, const Strings& features, const Strings& host_apis = {});

// The samples behind the golden files of engine-ui/src/test/resources/ui/omui.
inline const std::string BUTTON_ID = "stonebreak:ui/components/stone_button", PAUSE_ID = "stonebreak:ui/pause_menu", THEME_ID = "stonebreak:ui/themes/stone",
                         COMMON_LUA_ID = "stonebreak:ui/scripts/common", PANEL_TEXTURE_ID = "stonebreak:ui/textures/panel";
Doc stone_button();
Doc pause_menu();

// What the format has to say about a document: UiDiagnostic.
struct Remark {
    std::string severity, code, entry, pointer, message;  // "ERROR", "UNDECLARED_FEATURE", "document.json", "/root/children/0/type"
    bool is_error() const { return severity == "ERROR"; }
};
std::string show(const Remark& r);
struct Refused : std::invalid_argument {  // UiFormatException
    Refused(const std::string& what, std::vector<Remark> all) : std::invalid_argument(what), remarks(std::move(all)) {}
    bool has(const std::string& code) const;
    std::vector<Remark> remarks;
};
// An operation of mason/ui_author.h (native/ui_author/src/*_ops.cpp). Throws Refused for a document that is refused.
// ask: answers what the operation asks its caller ("find", "texture_size"); none: nil to everything.
using Ask = std::function<Value(const std::string& question, const Value& about)>;
Value mua(const char* operation, const Array& arguments, const Ask& ask = {});
std::vector<Remark> remarks(const Doc& doc);  // OmuiValidator.validate
Strings validate(const Doc& doc);             // the same as texts: "ERROR UNDECLARED_FEATURE document.json /root/children/0/type: ..."
Strings used_features(const Doc& doc);        // UiFeatures.used
std::string sha256(const std::string& bytes);

// Archives as bytes, and as their entries by name.
struct Opened {
    Doc doc;
    std::vector<Remark> remarks;
};
std::string write_omui(const Doc& doc);
Opened read_omui(const std::string& bytes);
std::map<std::string, std::string> unzip(const std::string& bytes);
std::string zip(const std::map<std::string, std::string>& entries);
std::string plain_zip(const std::map<std::string, std::string>& entries);  // also with names that zip() refuses: "../evil.json"
// Limits for read_omui and read_sbui, as Java's ArchiveLimits: entries, bytes of one, bytes of all, bytes of JSON, nodes, depth of the tree, nodes of a graph.
Array archive_limits(double entries, double entry_bytes, double total_bytes, double json_bytes, double nodes, double depth, double graph_nodes);
Opened read_omui(const std::string& bytes, const Array& limits);

// `object` with what is at "root.typeVersion" set, or taken away. json_bytes: the canonical text.
Value with_field(const Value& object, const std::string& path, const Value& value);
Value without_field(const Value& object, const std::string& path);
std::string json_bytes(const Value& value);
std::string replaced(std::string text, const std::string& from, const std::string& to);  // every one

// SBUI. An archive is a Value: {manifest: {assetId, entry, source: {entry, digest}, requires, hostApis, dependencies: [rows], derived: [rows]},
// source: a document as Doc::archive() has it, assets: {entry: bytes}, derived: {entry: bytes}, extraEntries}.
struct ExportOptions {
    std::string asset_id = {};                    // "": the document's
    std::map<std::string, std::string> collected = {};  // bytes by dependency id
    bool collect_all = false;
    Array derived = {};                           // obj("name", "graphs/g.lua", "kind", "graph-lua", "source", "graph:g", "bytes", lua, "compiler", "omui-graphc", "compilerVersion", "1")
};
Value export_sbui(const Doc& doc, const ExportOptions& options = {});
std::string write_sbui(const Value& archive);
struct OpenedSbui {
    Value archive;
    Array stale;  // rows of derived files that do not fit any more
    std::vector<Remark> remarks;
};
struct SbuiOptions {
    bool reject_stale = true;            // SbuiReader.Options.RUNTIME; false: EDITOR
    Value compiler_versions = {};        // {"graph-lua": "2"}
    Value limits = {};                   // archive_limits(...)
};
OpenedSbui read_sbui(const std::string& bytes, const SbuiOptions& options = {});
Doc import_editable(const Value& sbui);  // with a record of where it came from: editor/provenance.json
struct Imported {
    Doc doc;
    Strings collected;
};
Imported import_portable(const Value& sbui);
Value dependency(const Value& manifest_or_table, const std::string& id);  // the row of its "dependencies" with that id; null: none

// Runs it and returns why it was refused; reports a failure when it was not.
Refused refusal(const std::function<void()>& run, Where where = Where::current());

// --- What a document runs with --------------------------------------------------------------------------------------------

struct Drawing;
using Drawer = std::function<bool(const Drawing&)>;  // false: it knows no such thing

struct Size { float width = 0, height = 0; };
using Measure = std::function<Size(const Element& element, float scale)>;

struct Context {  // Java's UiRuntimeContext.basic(): content measures nothing, edges snap to device pixels
    std::map<std::string, Doc> components;
    std::map<std::string, Sheet> sheets;        // shared ones, by id
    std::map<std::string, std::string> scripts;  // shared ones
    std::vector<Sheet> theme;
    std::map<std::string, std::pair<double, double>> pivots;  // of sprites
    std::map<std::string, Value> images;         // reference -> {texture: address, regions}
    std::vector<std::shared_ptr<void>> kept;     // their textures
    Drawer drawer;                               // none: the host draws nothing
    Array widgets;                               // of the game: obj("type", "game:Slot", "version", 1, "properties", arr(...), "role", "cell")
    Object aliases;                              // bare type name -> that of the game
    Strings provider_widgets;                    // those whose property `provider` names a draw provider
    std::map<std::string, double> fonts;         // reference -> address
    std::map<std::string, Object> catalogs;      // language tag -> {key: message}
    float pixel_grid = 1;
    Measure measure;           // none: 0 x 0
    bool native_text = false;  // the runtime measures text itself, with the house font

    Context& with_component(const Doc& d) { return components.insert_or_assign(d.id(), d), *this; }
    Context& with_sheet(const std::string& id, const Sheet& s) { return sheets.insert_or_assign(id, s), *this; }
    Context& with_script(const std::string& id, const std::string& lua) { return scripts.insert_or_assign(id, lua), *this; }
    Context& with_theme(const Sheet& s) { return theme.push_back(s), *this; }
    Context& with_pivot(const std::string& ref, double x, double y) { return pivots.insert_or_assign(ref, std::pair(x, y)), *this; }
    Context& with_catalog(const std::string& language, const Object& messages) { return catalogs.insert_or_assign(language, messages), *this; }
    // A picture `width` x `height`, 0xAARRGGBB by pixel. regions: {normal, hover, pressed, disabled, focused}, each a sprite as a sheet has
    // it (obj("name", "idle", "x", 0, "y", 0, "w", 3, "h", 3)); none: the whole picture.
    Context& with_image(const std::string& reference, int width, int height, const std::function<std::uint32_t(int x, int y)>& pixel, const Value& regions = {});
    Context& with_font(const std::string& reference, const std::string& resource_path);  // "fonts/JetBrainsMono-Regular.ttf"
    Context& with_drawer(Drawer d) { return drawer = std::move(d), *this; }
    Context& with_measure(Measure m) { return measure = std::move(m), *this; }
    Context& with_fixed_text();  // UiDocs.FIXED_TEXT: the property "text", 8 logical px a character, 16 px tall
    Context& without_pixel_grid() { return pixel_grid = 0, *this; }
};
Context fixed_text();  // Context().with_fixed_text()

// --- A running document ------------------------------------------------------------------------------------------------------

inline constexpr int PRIMARY = 0, SECONDARY = 1, MIDDLE = 2;
enum : int {  // GLFW's
    MOD_SHIFT = 1, MOD_CONTROL = 2, MOD_ALT = 4, MOD_SUPER = 8,
    KEY_SPACE = 32, KEY_A = 65, KEY_C = 67, KEY_V = 86, KEY_X = 88, KEY_Y = 89, KEY_Z = 90, KEY_ESCAPE = 256, KEY_ENTER = 257, KEY_TAB = 258,
    KEY_BACKSPACE = 259, KEY_INSERT = 260, KEY_DELETE = 261, KEY_RIGHT = 262, KEY_LEFT = 263, KEY_DOWN = 264, KEY_UP = 265, KEY_PAGE_UP = 266,
    KEY_PAGE_DOWN = 267, KEY_HOME = 268, KEY_END = 269, KEY_KP_ENTER = 335
};
enum : int {
    PAD_A = 0, PAD_B = 1, PAD_X = 2, PAD_Y = 3, PAD_LEFT_BUMPER = 4, PAD_RIGHT_BUMPER = 5, PAD_DPAD_UP = 11, PAD_DPAD_RIGHT = 12, PAD_DPAD_DOWN = 13,
    PAD_DPAD_LEFT = 14
};
// Whether a handler hears an event on its way down to the target, or back up.
enum class Phase { TRICKLE_DOWN, BUBBLE_UP };
using enum Phase;

struct Running;  // behind Ui and its elements
struct Event;
using Handler = std::function<void(Event&)>;

// One element. Two are equal when they are the same element of the same document: one that was removed and made again is another.
class Element {
public:
    Element() = default;  // none
    explicit operator bool() const { return ui_ != nullptr; }
    friend bool operator==(const Element& a, const Element& b) { return a.ui_ == b.ui_ && a.handle_ == b.handle_; }

    double handle() const { return handle_; }
    const std::string& key() const;  // ids joined through instances: "resume/label"
    const std::string& id() const;
    const std::string& name() const;
    const std::string& type() const;
    const std::string& component_id() const;  // "": of the document itself

    Element parent() const;
    std::vector<Element> children() const;
    Element insert_child(int index, const N& definition) const;  // -1: at the end
    void remove() const;
    bool is_removed() const;

    // Properties. Null: unset.
    Value prop(const std::string& property) const;
    Value base_prop(const std::string& property) const;
    std::string text(const std::string& property = "text") const;
    bool set_prop(const std::string& property, const Value& value) const;  // as a script writes; false: refused
    void clear_prop(const std::string& property) const;
    Value local_prop(const std::string& property) const;

    Strings classes() const;
    bool has_class(const std::string& name) const;
    void add_class(const std::string& name) const;
    void remove_class(const std::string& name) const;
    Strings states() const;
    bool has_state(const std::string& name) const;  // "hover", "active", "focus", "focus-visible", "disabled", "checked", "invalid"
    void set_state(const std::string& name, bool on) const;
    void set_enabled(bool on) const;
    bool is_enabled_in_hierarchy() const;

    // Style: Java's computedStyle() and baseStyle() by property. Null: unset.
    Value style(const std::string& property) const;
    Value base_style(const std::string& property) const;  // without animations
    double number(const std::string& property, double fallback = NAN) const;  // of style()
    std::string keyword(const std::string& property, const std::string& fallback) const;
    Value transition(const std::string& property) const;  // {property, duration, delay, easing, bezier?}, else that of "all", else null
    void set_style(const std::string& property, const Value& value) const;
    void clear_style(const std::string& property) const;
    Value local_style(const std::string& property) const;
    Value animated_style(const std::string& property) const;
    void set_animated_style(const std::string& property, const Value& value) const;
    void clear_animated_style(const std::string& property) const;
    bool is_collapsed() const;
    bool is_visible() const;

    // Geometry of the last update, in device pixels.
    Rect rect() const;
    Rect layout_rect() const;
    Rect paint_bounds() const;
    float center_x() const { const Rect r = rect(); return r.x + r.width / 2; }
    float center_y() const { const Rect r = rect(); return r.y + r.height / 2; }
    bool is_scroll_container() const;
    float scroll_x() const { return scroll(0); }
    float scroll_y() const { return scroll(1); }
    float max_scroll_x() const { return scroll(2); }
    float max_scroll_y() const { return scroll(3); }
    void scroll_to(float x, float y) const;
    void scroll_by(float dx, float dy) const { scroll_to(scroll_x() + dx, scroll_y() + dy); }
    void scroll_into_view() const;

    bool is_bound(const std::string& target) const;  // "prop:text"
    void on(const std::string& event, Handler handler, Phase phase = BUBBLE_UP) const;  // "CLICK", "POINTER_DOWN", "DRAG_DROP", ...

    Value call(const char* operation, const Array& more = {}) const;  // an operation of ui_abi.cpp whose first argument is an element

private:
    friend struct Running;
    struct About { std::string key, id, name, type, component; };
    Element(Running* ui, double handle, std::shared_ptr<const About> about) : ui_(ui), handle_(handle), about_(std::move(about)) {}
    Value fact(const char* name) const;
    float scroll(std::size_t i) const;

    Running* ui_ = nullptr;
    double handle_ = 0;
    std::shared_ptr<const About> about_;
};

// Something the host is asked to draw, or to prepare for (outside the frame).
struct Drawing {
    bool prepare = false;
    std::string kind, name;  // "provider", "surface", "symbol", "widget"; the provider's id, the surface's name...
    Element element;
    Rect rect;
    float scale = 1;
    std::uint32_t color = 0, shadow = 0;        // of a symbol
    mp_surface* surface = nullptr;              // mason/paint.h
    std::function<void()> draw_provider = {};   // of a widget: its provider draws now

    void fill(const Rect& where, std::uint32_t argb) const;
};

struct Drag {  // reads the session anew each time
    Running* ui = nullptr;
    int id = 0;

    explicit operator bool() const { return ui != nullptr; }
    Element source() const, acceptor() const, drop_target() const;
    Value payload() const;
    std::string device() const;         // "MOUSE", "KEYBOARD", "GAMEPAD", "PROGRAM"
    std::string outcome() const;        // "IN_PROGRESS", "DROPPED", "CANCELLED"
    std::string cancel_reason() const;  // "REJECTED", "ESCAPE", ...; "null": none
    bool is_live() const { return outcome() == "IN_PROGRESS"; }
    bool is_current() const;

private:
    Value field(const char* name) const;
};

struct Event {
    std::string type, phase, device, reason, action;  // in capitals ("AT_TARGET"), the action as its id: "ui.submit"
    double time = 0;
    Element target, current, related;
    float x = 0, y = 0, local_x = 0, local_y = 0, scale = 1, dx = 0, dy = 0;
    int button = 0, buttons = 0, mods = 0, clicks = 0, key = 0, composition = 0, cursor = 0;
    bool repeat = false;
    std::string text, previous;  // of CHANGE and COMMIT: the value and the one before
    Drag drag;
    Value payload;

    void stop() { stopped = true; }                     // stopPropagation
    void stop_now() { stopped = stopped_now = true; }   // stopImmediatePropagation
    void prevent() { prevented = true; }                // preventDefault
    void accept_drop() { accepted = true; }
    void set_payload(const Value& v) { offered = v; }   // of a DRAG_START
    bool is_held(int b) const { return (buttons & (1 << b)) != 0; }

    bool stopped = false, stopped_now = false, prevented = false, accepted = false;
    std::optional<Value> offered;
};

struct TextField {  // reads the field anew each time
    Element element;

    std::string text() const, display_text() const, selected_text() const;
    int caret() const, display_caret() const, selection_start() const, selection_end() const;  // in UTF-16 units
    void select(int anchor, int caret) const;
    bool focused() const, caret_visible() const;

private:
    Value field(const char* name) const;
};

struct Tooltip {
    Element target;
    std::string text;
    Rect anchor;
    float x = 0, y = 0;
    bool from_focus = false;
};

struct InputSettings {
    double double_click_time = 0.4;
    float double_click_distance = 4, drag_threshold = 4, wheel_step = 40;
    double tooltip_delay = 0.5, controller_repeat_delay = 0.4, controller_repeat_interval = 0.08, caret_blink_interval = 0.6;
};

struct Finding {
    std::string severity, code, element, message;  // "ERROR", "CYCLIC_PERCENTAGE", ...
};
std::string show(const Finding& f);

struct Stats { int styles = 0, records = 0, remeasured = 0, rects = 0; bool laid_out = false; };
struct ReloadReport { Strings kept, dropped, added; };

using Lines = Strings;  // what an animation reports: "done", "stopped", "event:<name>"
struct PlayOptions {
    std::string clock = "ui";
    double speed = 1;
    std::string loop = {};  // "": the clip's own
    double blend = 0;
    std::string fill = "hold";  // or "release"
    double at = 0;
    bool restart = true, add = false;  // add: on top of what the channel shows
    int owner = 0;                     // Ui::new_owner(); 0: nobody's
};
struct TweenOptions {
    double delay = 0;
    std::string clock = "ui", fill = "hold";
    Value from = {}, bezier = {};  // {property: value}; arr(x1, y1, x2, y2)
    bool add = false;
    int owner = 0;
};

class Host;

class Ui {
public:
    explicit Ui(const Doc& document, const Context& context = {});
    ~Ui();
    Ui(Ui&&) noexcept;
    Ui& operator=(Ui&&) noexcept;

    Context& context();  // components and sheets may be changed before a reload()
    // Answers a question of the runtime (mason/ui.h) in place of the rig, as UiDocumentInstance.answer does.
    void answer(const std::string& question, std::function<Value(const Value& about)> answer);
    // Any operation (native/paint/src/ui_abi.cpp). Throws std::invalid_argument for arguments it refuses, std::logic_error for the rest;
    // a closed document answers null.
    Value call(const char* operation, const Array& arguments = {});

    // --- Tree ---
    Element root();
    Element find(const std::string& key);       // none: not there
    Element el(const std::string& key);         // throws when it is not there
    std::vector<Element> elements();            // parents first
    std::vector<Element> select(const std::string& selector);  // qAll
    Element q(const std::string& selector);     // the first
    ReloadReport reload(const Doc& document);
    ReloadReport reload();                      // the same document, with changed components and sheets

    // --- Frames ---
    void metrics(float width, float height, float ui_scale = 1, float pixel_ratio = 1);
    Stats update();
    int resolve_styles();                       // only the cascade; how many elements were styled
    void advance_clock(double seconds);         // UI time, without scripts
    void frame(double seconds);                 // UI time, with scripts
    Rect take_dirty_region();                   // consumeDirtyRegion
    void preferences(bool reduced_motion, float text_scale = 1);
    void locale(const std::string& language, bool pseudo = false);
    void set_subpixel_animation(bool on);
    void set_pointer(float x, float y);         // of the host; what follows the cursor
    bool pointer_ghost_shown();
    Element hit_test(float x, float y);
    Element hit_design(float x, float y, std::function<bool(const Element&)> eligible);
    std::vector<Finding> diagnostics();
    bool has(const std::string& code);          // a finding with that code
    bool has(const std::string& code, const std::string& element);

    // --- Input. True: the document took it ---
    void tick(double seconds);                  // the clock of input
    void sync();
    void input_settings(const InputSettings& s);
    void action_map(const Object& bindings);    // obj("ui.submit", arr("key:69+exact", "pad:0")): in place of the defaults of those actions
    bool pointer_move(float x, float y);
    void pointer_leave();
    bool pointer_down(float x, float y, int button = PRIMARY, int mods = 0);
    bool pointer_up(float x, float y, int button = PRIMARY, int mods = 0);
    bool wheel(float x, float y, float dx, float dy, int mods = 0);
    bool key_down(int key, int mods = 0, bool repeat = false);
    bool key_up(int key, int mods = 0);
    bool type(const std::string& text);
    bool type_code_point(int code_point);
    bool composition(const std::string& phase, const std::string& text, int cursor);  // "START", "UPDATE", "COMMIT", "CANCEL"
    bool gamepad(int button, bool down);
    double input_time();
    std::string last_device();
    Element last_click();
    Element pointer_capture();
    bool capture_pointer(const Element& e);
    void window_focus_lost() { cancel_interactions("WINDOW_FOCUS_LOST"); }
    void screen_closed() { cancel_interactions("SCREEN_CLOSED"); }
    void cancel_interactions(const std::string& reason);
    std::string& clipboard();                   // what this document copies to and pastes from

    // --- Focus and what opens over the document ---
    Element focused();
    std::string focus_key();                    // "": nothing
    bool focus_visible();
    Element active_modal();
    std::vector<Element> tab_order();
    bool focus(const Element& e, const std::string& device);
    void blur(const std::string& device);
    void open_modal(const Element& e);
    void open_popup(const Element& e, const Element& anchor = {}, std::function<void(std::string reason)> dismissed = {});
    void show_popup(const Element& e);
    void close_scope(const Element& e);         // FocusManager.close
    bool is_open(const Element& e);
    std::optional<Tooltip> tooltip();
    TextField text_field(const Element& e) { return {e}; }

    // --- Drag and drop ---
    Drag drag();                                // none: nothing is dragged
    Drag start_drag(const Element& source, const Value& payload, const std::string& device);
    void cancel_drag(const std::string& reason);

    // --- Animation ---
    int new_owner();
    // `lines` hears of the end and of events; it has to outlive the document. Both return the token.
    double tween(const std::string& key, const Value& targets, double seconds, const std::string& easing = "linear", const TweenOptions& options = {},
                 Lines* lines = nullptr);
    double play(const Clip& clip, const PlayOptions& options = {}, Lines* lines = nullptr);
    bool stop(double token, const std::string& mode = "hold");  // "hold", "end", "release"
    bool seek(double token, double seconds);
    bool set_speed(double token, double speed);
    bool is_running(double token);
    double elapsed(double token);               // NaN: it ended
    void release(const std::string& key, const std::string& property);
    void release_held(int owner, double keep = 0);
    void clear_animations(int owner);
    int active();
    int active_transitions();
    int channel_count();
    bool animating();
    double clock(const std::string& name = "ui");
    void clock_advance(const std::string& name, double seconds);
    void clock_set(const std::string& name, double seconds);
    void clock_define(const std::string& name);
    double machine_set(const std::string& instance, const std::string& machine, const std::string& state, Lines* lines = nullptr);  // 0: it is there already
    std::string machine_state(const std::string& instance, const std::string& machine);  // "": no such machine

    // --- Text ---
    std::string label_text(const Element& e);   // UiTexts.label: localized
    Value accessibility(const std::string& device);

    void close();
    bool is_closed() const;
    Running& running() { return *running_; }

private:
    std::unique_ptr<Running> running_;
};

// Java's AnimDocs: a document with its styles resolved, one frame of UI time, what a property shows now.
Ui run(const Doc& document, const Context& context = {});
void frame(Ui& ui, double seconds);
Value shown(Ui& ui, const std::string& key, const std::string& property);
double num(Ui& ui, const std::string& key, const std::string& property);  // NaN: unset
// A document laid out in a viewport.
Ui laid(const Doc& document, const Context& context, float width, float height, float ui_scale = 1, float pixel_ratio = 1);
Strings keys(const std::vector<Element>& elements);

// Java's InputRig: 400 x 300 with text of a fixed size.
struct InputRig {
    explicit InputRig(const Doc& document, float width = 400, float height = 300, const InputSettings& settings = {});
    InputRig(const Doc& document, const Context& context, float width, float height, const InputSettings& settings = {});

    void frame();  // layout, input, layout again for what that changed
    Element el(const std::string& key) { return ui.el(key); }
    float cx(const std::string& key) { return el(key).center_x(); }
    float cy(const std::string& key) { return el(key).center_y(); }
    bool click(const std::string& key);
    bool press(int key, int mods = 0);
    std::string focus_key() { return ui.focus_key(); }
    void listen(const std::string& key, Phase phase, const Strings& events);  // logs "CLICK@panel/BUBBLE_UP"

    Ui ui;
    Strings log;
};

// --- Host data -------------------------------------------------------------------------------------------------------------------

// Types as the host declares them: "int", "string?" (or null), "any", type_object("name", "string", "hp", "int"), type_list(item, "id").
template <typename... Fields>
Value type_object(const Fields&... fields) { return obj("fields", obj(fields...)); }
Value type_list(const Value& item, const std::string& identity = {});
Value or_null(const Value& type);  // of an object or list type

struct Call {  // of an action
    double token = 0;
    std::string action, element, origin;  // origin: "binding", "script", "graph", "host"
    Value args;
};

// What a UiHost with its cells, collections and actions is to documents. It outlives them.
class Host {
public:
    using Validator = std::function<std::string(const std::string& path, const Value& value, const Value& draft)>;  // "": fine
    struct RootOptions {
        std::string contract = "t:data";
        int version = 1;
        std::string commit = {};  // the action that applies edits; "": read only
        Validator validator = {};
    };
    class Root {
    public:
        const Value& value() const { return value_; }
        int subscriber_count() const { return static_cast<int>(observers.size()); }  // documents that watch it
        void set(const Value& value);  // nothing happens when it is the same
        void set_path(const std::string& path, const Value& value);  // ".alpha", ".items[2].name"
        void loading();
        void missing();
        void fail(const std::string& message);
        // Of a list whose items have an identity: documents hear of single changes.
        void add(const Value& item);
        void insert(int index, const Value& item);
        void update(const Value& item);
        void remove(const std::string& identity);
        void move(int from, int to);
        void set_all(const Array& items);

    private:
        friend class Host;
        friend struct Running;
        Value state() const;
        void changed(Value change);
        Array items() const;
        int index_of(const Value& id) const;
        void edited(Array items, Array changes);

        Host* host = nullptr;
        std::string name, identity;
        Value type, value_, not_ready;  // not_ready: "loading", "missing", {failed}
        RootOptions options;
        std::set<Running*> observers;
    };
    struct ActionOptions {
        std::string contract = "t:data";
        int since = 1;
        Value result = "any";
        std::string reentrancy = "reject";  // while one is pending; or "cancel" (the pending one), "parallel"
        bool cancellable = false;
    };
    struct Failed : std::runtime_error {  // thrown by a handler: the action failed, as opposed to a handler that is broken
        using std::runtime_error::runtime_error;
    };
    // Its result; none: it is pending until complete() or fail().
    using Action = std::function<std::optional<Value>(const Call& call)>;

    Host() = default;
    Host(const Host&) = delete;

    Root& cell(const std::string& name, const Value& type, const Value& initial, const RootOptions& options);
    Root& cell(const std::string& name, const Value& type, const Value& initial) { return cell(name, type, initial, RootOptions()); }
    Root& root(const std::string& name) { return *roots_.at(name); }
    void action(const std::string& id, const Value& params, Action run, const ActionOptions& options);
    void action(const std::string& id, const Value& params, Action run) { action(id, params, std::move(run), ActionOptions()); }
    void complete(double token, const Value& result = {});
    void fail(double token, const std::string& message);
    void advance_epoch(const std::string& reason);

    // Converters bindings name: result type, there, back.
    void converter(const std::string& name, const Value& result, std::function<Value(const Value&)> to, std::function<Value(const Value&)> back = {});

    std::vector<Call> calls;         // every one that started
    std::vector<double> cancelled;   // the tokens the runtime cancelled

    // Connects a document as UiBinder.open does: the contracts it declares count.
    void bind(Ui& ui);
    // Contracts by id and version instead; null: every contract there is.
    void bind(Ui& ui, const Value& contracts);

private:
    friend struct Running;
    struct Declared {
        Value params;
        Action run;
        ActionOptions options;
    };
    struct Converter {
        Value result;
        std::function<Value(const Value&)> to, back;
    };
    std::optional<Value> answer(Running& ui, std::string_view question, const Value& about);

    std::map<std::string, std::unique_ptr<Root>> roots_;
    std::map<std::string, Declared> actions_;
    std::map<std::string, Converter> converters_;
    std::map<double, Running*> pending_;
    std::set<Running*> documents_;
};

// What the bindings of a document say of themselves.
struct BindingStatus { std::string state, detail; };  // "ACTIVE", "NULL", "LOADING", "MISSING", "FAILED", "INVALID", "WRITE_ONLY"
std::optional<BindingStatus> status(Ui& ui, const std::string& key, const std::string& target);
struct List {  // a bound ListView; reads it anew each time
    Element view;
    std::vector<Element> rows() const;
    Array items() const;
    bool is_virtualized() const;
    int columns() const, first_visible_index() const;
    Value selected_item() const;
    void select(int index) const;
    BindingStatus status() const;
};
std::optional<List> list_of(Ui& ui, const std::string& key);  // none: it is no bound list
void sync_lists(Ui& ui);  // UiBinder.sync

// Edits of two-way bindings, staged in the document until they are applied: binder.scope().edits(), applyEdits, revertEdits.
bool is_dirty(Ui& ui);
Strings apply_edits(Ui& ui, const std::string& element = {});  // the states of the calls: "SUCCEEDED", "PENDING", ...
void revert_edits(Ui& ui);
int watch_count(Ui& ui);           // scope.subscriptionCount(): paths the document watches
int local_listener_count(Ui& ui);  // binder.localListenerCount()

// A call of an action, as code makes it: scope.invoke(action, args, scope.site(element, origin)).
struct Invocation {
    std::string state;  // "PENDING", "SUCCEEDED", "FAILED", "CANCELLED", "REJECTED"
    Value result;
    std::string error;
};
// It follows the call to its end. Throws std::invalid_argument with "<code>: <message>" when the call does not fit the contract.
std::shared_ptr<const Invocation> invoke(Ui& ui, const std::string& action, const Value& args = {}, const std::string& element = {}, const std::string& origin = "HOST");

// --- Scripts ----------------------------------------------------------------------------------------------------------------------

struct ScriptOptions {
    double memory_limit = 16 << 20, deadline_ms = 100, instruction_budget = 0;
    bool graph_debug = false, random_hash_seed = false;
};
struct Services {
    std::function<void(const std::string& id, const Value& options)> play_sound = {};
    std::function<bool(const std::string& target, const Value& arguments)> navigate = {};
    std::function<void()> request_close = {};
};
struct ScriptDiagnostic {
    std::string severity, code, chunk;  // "ERROR", "RUNTIME", "main.lua"
    int line = 0;
    std::string element, message, node;
};
std::string show(const ScriptDiagnostic& d);
struct ConsoleEntry {
    double time = 0;
    std::string level, source, message;  // "INFO", "WARNING", "ERROR"
};

// Java's ScriptRig: a scripted document at 400 x 300 with text of a fixed size; data comes from `host` when there is one.
struct ScriptRig {
    explicit ScriptRig(const Doc& document, const Context& context = fixed_text(), Host* host = nullptr, const ScriptOptions& options = {}, const Services& services = {});
    ~ScriptRig();

    void layout();                // update, input, update, then what the scripts still owe
    void frame(double seconds);   // a host's frame
    void reload(const Doc& document);
    void click(const std::string& key);
    Element el(const std::string& key) { return ui.el(key); }
    std::string text(const std::string& key) { return el(key).text(); }
    Array canvas(const std::string& key);  // the draw commands of a script canvas
    std::vector<ConsoleEntry> console();
    Strings log();                // the messages of the console
    std::vector<ScriptDiagnostic> diagnostics();
    Strings codes();              // of the diagnostics
    Value about(const std::string& field);  // of the runtime: "scripted", "closed", "time", "modules", "memory", "memoryPeak", "pending", "calls"
    void close();                 // the view: scripts, input, document
    void close_scripts() { ui.call("scripts_close"); }    // UiScriptRuntime.close
    void reload_scripts() { ui.call("scripts_reload"); }  // UiScriptRuntime.reload
    int pending() { return static_cast<int>(number(about("pending"))); }
    Strings modules() { return texts(about("modules")); }
    bool is_closed() { return ui.is_closed() || about("closed").is_true(); }

    Ui ui;
};

// --- Graphs --------------------------------------------------------------------------------------------------------------------------

// Java's GraphBuilder: GraphBuilder("g").node("a", "ui:event.click", "target", "b").link("a.then", "c.exec").build().
class GraphBody {
public:
    // Properties in pairs; a name that starts with "=" is the literal of an input port.
    template <typename... Pairs>
    GraphBody& node(const std::string& id, const std::string& kind, const Pairs&... pairs) { return add(id, kind, obj(pairs...)); }
    GraphBody& link(const std::string& from, const std::string& to);
    GraphBody& in(const std::string& name, const std::string& type);
    GraphBody& out(const std::string& name, const std::string& type);

private:
    friend class GraphBuilder;
    GraphBody& add(const std::string& id, const std::string& kind, const Object& pairs);
    Array nodes_, edges_, inputs_, outputs_;
    double x_ = 0;
};
class GraphBuilder {
public:
    explicit GraphBuilder(std::string id) : id_(std::move(id)) {}
    GraphBuilder& var(const std::string& name, const std::string& type, const Value& default_value = {});
    template <typename... Pairs>
    GraphBuilder& node(const std::string& id, const std::string& kind, const Pairs&... pairs) { return main_.node(id, kind, pairs...), *this; }
    GraphBuilder& link(const std::string& from, const std::string& to) { return main_.link(from, to), *this; }
    GraphBuilder& version(int kind_version);  // of the node added last
    GraphBuilder& function(const std::string& id, const std::function<void(GraphBody&)>& body);
    Value build() const;

private:
    std::string id_;
    Array variables_, functions_;
    GraphBody main_;
};
Array graph_params(const Strings& name_type);  // {"score", "int"}: [{name, type}]

struct GraphRemark {  // GraphDiagnostic
    std::string severity, code, function, node, port, message;  // "ERROR", "SYNC_CYCLE"; "" where it is about more than that
    bool is_error() const { return severity == "ERROR"; }
    friend bool operator==(const GraphRemark&, const GraphRemark&) = default;
};
std::string show(const GraphRemark& r);
struct CompiledGraph {
    std::string lua;  // "": it has errors
    std::vector<GraphRemark> remarks;  // errors first
    std::string source_sha256;
    bool ok() const { return !lua.empty(); }
};
// Against the elements, clips and Lua functions of `document` (DocumentEnvironment.of) and the components and scripts of `context`.
std::vector<GraphRemark> validate_graph(const Value& graph, const Doc& document, const Context& context = {});
CompiledGraph compile_graph(const Value& graph, const Doc& document, const Context& context = {}, bool debug = false);

// --- Pictures ---------------------------------------------------------------------------------------------------------------------------

// Java's RasterDocHost: a document painted on the CPU with the pinned game font, on black, and read back.
struct Raster {
    Raster(const Doc& document, const Context& context, int width, int height);  // the context's text measure is replaced by the font's
    ~Raster();
    Raster(const Raster&) = delete;

    Raster& render(float scale = 1);  // layout, then paint
    void layout(float scale = 1);
    void prepare();                   // draw providers get ready
    void paint();
    std::uint32_t color(int x, int y) const;  // unpremultiplied 0xAARRGGBB
    std::vector<std::uint32_t> pixels() const;

    const int width, height;
    Ui ui;

private:
    mp_surface* surface_;
};

}  // namespace doc_rig
