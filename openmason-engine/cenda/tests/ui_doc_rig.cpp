// Everything here goes through the C ABI: what a test does with a document is what a host can do.
#include "ui_doc_rig.hpp"

#include "data.hpp"
#include "mason/paint.h"
#include "mason/sha256.hpp"
#include "mason/ui.h"
#include "mason/ui_author.h"
#include "text_edit.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <regex>

namespace doc_rig {

namespace {

// --- Cases -----------------------------------------------------------------------------------------------------------------

struct Case {
    const char* name;
    void (*run)();
    bool data;
};
std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}
const char* running_case = "";
int checks = 0, failures = 0;

void run_case(const Case& c) {
    const int before = checks;
    running_case = c.name;
    try {
        c.run();
    } catch (const std::exception& e) {
        failures++;
        std::fprintf(stderr, "FAIL %s: threw %s\n", c.name, e.what());
        return;
    }
    if (checks == before) {
        failures++;
        std::fprintf(stderr, "FAIL %s: it checked nothing\n", c.name);
    }
}

// --- Values ----------------------------------------------------------------------------------------------------------------

const Array& items_of(const Value& v) {
    static const Array kNone;
    return v.array() == nullptr ? kNone : *v.array();
}
const Object& fields_of(const Value& v) {
    static const Object kNone;
    return v.object() == nullptr ? kNone : *v.object();
}
float real(const Value& v) { return static_cast<float>(number(v)); }
int whole(const Value& v) { return static_cast<int>(number(v, 0)); }
Rect rect_of(const Value& v) { return {real(item(v, 0)), real(item(v, 1)), real(item(v, 2)), real(item(v, 3))}; }

void put(Object& into, const std::string& key, Value value) {
    const auto at = std::ranges::find(into, key, &mason::ui::Field::first);
    if (at == into.end()) into.emplace_back(key, std::move(value));
    else at->second = std::move(value);
}
template <typename Parts>
Array values_of(const Parts& parts) {
    Array out;
    for (const auto& p : parts) out.push_back(p.value);
    return out;
}
Array appended(const Value& list, const Strings& more) {
    Array out = items_of(list);
    for (const std::string& s : more) if (std::ranges::find(out, Value(s)) == out.end()) out.push_back(s);
    return out;
}

// "POINTER_DOWN" <-> "pointer-down".
std::string wire(const std::string& word, char separator) {
    std::string out = word;
    for (char& c : out) c = c == '_' ? separator : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return out;
}
std::string capitals(const Value& word) {
    std::string out = text(word);
    for (char& c : out) c = c == '-' ? '_' : c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    return out;
}

Value decoded(const std::uint8_t* bytes, std::int64_t length) {
    if (bytes == nullptr || length <= 0) return {};
    std::size_t at = 0;
    return mason::ui::decode({bytes, static_cast<std::size_t>(length)}, at, mason::ui::kDocumentDepth);
}
std::vector<std::uint8_t> encoded(const Value& v) {
    std::vector<std::uint8_t> out;
    encode(v, out);
    return out;
}

// A document as mui_open takes it.
Value wire_document(const Doc& d) {
    Strings shared, graphs;
    const Value rows = get(d.dependencies, "dependencies");
    for (const Value& row : items_of(rows)) if (text(get(row, "kind")) == "script") shared.push_back(text(get(row, "id")));
    for (const auto& g : d.graphs) graphs.push_back(g.first);
    return obj("id", d.id(), "kind", get(d.manifest, "kind"), "document", d.content, "styles", d.styles, "animations", d.animations, "stateMachines", d.state_machines,
               "scripts", d.scripts, "scriptDependencies", shared, "graphs", graphs, "uiApi", get(d.manifest, "uiApi"));
}

std::vector<Remark> remarks_of(const Value& findings) {
    std::vector<Remark> out;
    for (const Value& f : items_of(findings)) out.push_back({text(item(f, 0)), text(item(f, 1)), text(item(f, 2)), text(item(f, 3)), text(item(f, 4))});
    return out;
}

// What a graph is compiled against.
Value graph_scene(const Doc& d, const Context& context) {
    Object components, shared;
    for (const auto& [name, c] : context.components) components.emplace_back(name, c.archive());
    for (const auto& [name, lua] : context.scripts) shared.emplace_back(name, lua);
    return obj("document", d.archive(), "components", components, "scripts", shared);
}
std::vector<GraphRemark> graph_remarks(const Value& rows) {
    std::vector<GraphRemark> out;
    for (const Value& r : items_of(rows)) out.push_back({text(item(r, 0)), text(item(r, 1)), text(item(r, 3)), text(item(r, 4)), text(item(r, 5)), text(item(r, 6))});
    return out;
}

std::wstring wide(const std::string& s) {
    std::wstring out;
    for (const char16_t c : mason::ui::utf16(s)) out.push_back(static_cast<wchar_t>(c));
    return out;
}
// Whether the whole text is what the pattern says, or what is wrong with the pattern.
Value matches(const std::string& pattern, const std::string& s) {
    try {
        return std::regex_match(wide(s), std::wregex(wide(pattern)));
    } catch (const std::regex_error& e) {
        return e.what();
    }
}

}  // namespace

Registration::Registration(const char* name, void (*run)(), bool data) { cases().push_back({name, run, data}); }

void report(bool ok, const char* expression, const std::string& details, const std::string& why, const Where& where) {
    checks++;
    if (ok) return;
    failures++;
    const char* file = std::max({std::strrchr(where.file_name(), '/'), std::strrchr(where.file_name(), '\\'), where.file_name() - 1});
    std::fprintf(stderr, "FAIL %s, %s:%u: %s\n", running_case, file + 1, static_cast<unsigned>(where.line()), expression);
    if (!details.empty()) std::fprintf(stderr, "    %s\n", details.c_str());
    if (!why.empty()) std::fprintf(stderr, "    (%s)\n", why.c_str());
}

void check_near(const Where& where, const char* expression, double expected, double actual, double tolerance, const std::string& why) {
    const bool ok = (std::isnan(expected) && std::isnan(actual)) || std::abs(expected - actual) <= tolerance;
    report(ok, expression, ok ? std::string() : "expected " + show(expected) + " +- " + show(tolerance) + "\n    actual   " + show(actual), why, where);
}

int run_all(const Strings& arguments) {
    const bool data = std::ranges::find(arguments, "--data") != arguments.end();
    std::size_t ran = 0;
    for (const std::string& a : arguments) {
        if (a == "--list") {
            for (const Case& c : cases()) std::printf("%s%s\n", c.name, c.data ? " (data)" : "");
            return 0;
        }
        if (a.starts_with("--")) continue;
        const auto c = std::ranges::find_if(cases(), [&](const Case& one) { return a == one.name; });
        if (c == cases().end()) return std::fprintf(stderr, "no case %s\n", a.c_str()), 2;
        run_case(*c);
        ran++;
    }
    if (ran == 0) for (const Case& c : cases()) if (c.data == data) run_case(c), ran++;
    std::printf("%zu cases, %d checks, %d failed\n", ran, checks, failures);
    return failures == 0 && ran > 0 ? 0 : 1;
}

// --- Values --------------------------------------------------------------------------------------------------------------------

Value to_value(const Strings& s) { return Array(s.begin(), s.end()); }

Value json(std::string_view source) {
    const Value read = mua("json_parse", arr(std::string(source), "test"));
    if (read.field("value") == nullptr) throw std::invalid_argument("no JSON: " + show(get(read, "diagnostics")));
    return get(read, "value");
}
Value get(const Value& v, std::string_view key) {
    const Value* f = v.field(key);
    return f == nullptr ? Value() : *f;
}
Value item(const Value& v, std::size_t i) { return i < items_of(v).size() ? items_of(v)[i] : Value(); }
double number(const Value& v, double fallback) { return v.number() == nullptr ? fallback : *v.number(); }
std::string text(const Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
Strings texts(const Value& v) {
    Strings out;
    for (const Value& s : items_of(v)) out.push_back(text(s));
    return out;
}
int utf16_length(std::string_view s) { return static_cast<int>(mason::ui::utf16(s).size()); }
std::string resource(const std::string& path) {
    std::ifstream in(UI_TEST_RESOURCES "/" + path, std::ios::binary);
    if (!in) throw std::runtime_error("no test resource " + path);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string show(const Value& v) {
    std::string out = text(mua("json_write", arr(v)));
    while (out.ends_with('\n')) out.pop_back();
    return out;
}
std::string show(const Rect& r) { return "(" + show(r.x) + ", " + show(r.y) + ", " + show(r.width) + " x " + show(r.height) + ")"; }
std::string show(const Element& e) { return e ? e.type() + "[" + e.key() + "]" : "none"; }
std::string show(const Strings& s) { return show(to_value(s)); }
std::string show(const Finding& f) { return f.severity + " " + f.code + " [" + f.element + "]: " + f.message; }
std::string show(const ScriptDiagnostic& d) {
    return d.severity + " " + d.code + " " + d.chunk + ":" + std::to_string(d.line) + " [" + d.element + "]" + (d.node.empty() ? "" : " (node " + d.node + ")") + ": " + d.message;
}
bool is_null(const Element& e) { return !e; }

// --- Documents --------------------------------------------------------------------------------------------------------------------

N& N::put(Object& into, const std::string& key, Value value) {
    doc_rig::put(into, key, std::move(value));
    return *this;
}
N& N::bind(const std::string& target, const std::string& path, const std::string& mode, const std::string& converter) {
    Object b = obj("target", target, "path", path, "mode", mode);
    if (!converter.empty()) b.emplace_back("converter", converter);
    bindings_.push_back(std::move(b));
    return *this;
}
Value N::value() const {
    Object out = obj("id", id_, "type", type_, "typeVersion", version_, "classes", classes_, "props", props_, "style", style_, "bindings", bindings_, "children", children_);
    if (!name_.empty()) out.emplace_back("name", name_);
    if (!data_.empty()) out.emplace_back("dataSource", data_);
    if (!instance_.is_null()) out.emplace_back("instance", instance_);
    return out;
}

N node(const std::string& id, const std::string& type) { return {id, type}; }
N box(const std::string& id) { return {id, "Box"}; }
N label(const std::string& id, const std::string& text) { return N(id, "Label").prop("text", text); }
N inst(const std::string& id, const std::string& component, const Value& params, const std::vector<Override>& overrides, const Slots& slots) {
    Object content;
    for (const auto& [name, nodes] : slots) {
        Array made;
        for (const N& n : nodes) made.push_back(n.value());
        content.emplace_back(name, std::move(made));
    }
    return N(id, "Instance").instance(obj("component", component, "params", params.is_null() ? Value(Object()) : params, "overrides", values_of(overrides), "slots", content));
}
Override override_style(const std::string& target, const Value& style, const Strings& add_classes, const Strings& remove_classes) {
    return {obj("target", target, "style", style, "addClasses", add_classes, "removeClasses", remove_classes)};
}
Override override_props(const std::string& target, const Value& props) { return {obj("target", target, "props", props)}; }

Contract contract(const std::vector<Param>& params, const std::vector<Slot>& slots) { return {obj("params", values_of(params), "slots", values_of(slots))}; }
Param param(const std::string& name, const std::string& type, const Value& default_value) {
    Object p = obj("name", name, "type", type);
    if (!default_value.is_null()) p.emplace_back("default", default_value);
    return {p};
}
Contract contract(const std::vector<Param>& params, const std::vector<Slot>& slots, const std::vector<Signal>& signals) {
    return {obj("params", values_of(params), "slots", values_of(slots), "events", values_of(signals))};
}
Signal signal(const std::string& name, const std::vector<Param>& args) { return {obj("name", name, "args", values_of(args))}; }
Slot slot(const std::string& name, const std::string& host) { return {obj("name", name, "host", host)}; }

Transition tr(const std::string& property, double duration, const std::string& easing, double delay, const Value& bezier) {
    Object t = obj("property", property, "duration", duration, "easing", easing, "delay", delay);
    if (!bezier.is_null()) t.emplace_back("bezier", bezier);
    return {t};
}
Rule rule_of(const std::string& selector, const std::vector<Transition>& transitions, Object style) {
    return {obj("selector", selector, "style", style, "transitions", values_of(transitions))};
}
Sheet sheet_of(const std::string& id, const Value& variables, const Strings& custom_states, const std::vector<Rule>& rules) {
    return {id, obj("id", id, "variables", variables.is_null() ? Value(Object()) : variables, "customStates", custom_states, "rules", values_of(rules))};
}

Key key_of(double time, Value value, const std::string& easing, const Value& bezier) {
    Object k = obj("time", time, "value", value, "easing", easing);
    if (!bezier.is_null()) k.emplace_back("bezier", bezier);
    return {k};
}
Track track_of(const std::string& target, const std::string& property, const std::vector<Key>& keys) {
    return {obj("target", target, "property", property, "keys", values_of(keys))};
}
Clip clip_of(const std::string& id, double duration, const std::string& loop, const std::vector<Track>& tracks, const Array& events) {
    return {id, obj("id", id, "duration", duration, "loop", loop, "tracks", values_of(tracks), "events", events)};
}
Clip with_events(const Clip& clip, const std::vector<std::pair<double, std::string>>& events) {
    Object c = *clip.value.object();
    Array all;
    for (const auto& [time, name] : events) all.push_back(obj("time", time, "name", name));
    put(c, "events", std::move(all));
    return {clip.id, c};
}
State state(const std::string& name, const std::string& clip) { return {clip.empty() ? obj("name", name) : obj("name", name, "clip", clip)}; }
Change change(const std::string& from, const std::string& to, const std::string& clip, double blend, const std::string& reduced) {
    Object c = obj("from", from, "to", to, "blend", blend);
    if (!clip.empty()) c.emplace_back("clip", clip);
    if (!reduced.empty()) c.emplace_back("reduced", reduced);
    return {c};
}
Machine machine(const std::string& id, const std::string& driver, const std::string& element, const std::string& initial, const std::vector<State>& states,
                const std::vector<Change>& changes) {
    Object m = obj("id", id, "driver", driver, "initial", initial, "states", values_of(states), "transitions", values_of(changes));
    if (!element.empty()) m.emplace_back("element", element);
    return {id, m};
}

std::string Doc::id() const { return doc_rig::text(doc_rig::get(manifest, "documentId")); }
Doc Doc::with_style(const Sheet& s) const {
    Doc d = *this;
    put(d.styles, s.id, s.value);
    return d;
}
Doc Doc::with_script(const std::string& part, const std::string& lua) const {
    Doc d = *this;
    put(d.scripts, part, lua);
    return d;
}
Doc Doc::with_code(const std::string& lua, const std::string& part) const {
    Doc d = with_script(part, lua);
    put(d.content, "codeBehind", part);
    return d;
}
Doc Doc::with_animation(const Clip& c) const {
    Doc d = *this;
    put(d.animations, c.id, c.value);
    return d;
}
Doc Doc::with_state_machine(const Machine& m) const {
    Doc d = *this;
    put(d.state_machines, m.id, m.value);
    return d;
}
Doc Doc::with_graph(const Value& graph) const {
    Doc d = *this;
    put(d.graphs, doc_rig::text(doc_rig::get(graph, "id")), graph);
    return d;
}
Doc Doc::with_features(const Strings& features) const {
    Doc d = *this;
    put(d.manifest, "requires", appended(doc_rig::get(manifest, "requires"), features));
    return d;
}
Doc Doc::with_dependency(const Value& row) const {
    Doc d = *this;
    Array rows = items_of(doc_rig::get(dependencies, "dependencies"));
    rows.push_back(row);
    d.dependencies = obj("dependencies", rows);
    return d;
}
Doc Doc::with_shared(const std::string& id, const std::string& kind, const std::string& bytes, const std::string& source_hint) const {
    Object row = obj("id", id, "kind", kind, "sha256", sha256(bytes), "size", bytes.size(), "mode", "shared");
    if (!source_hint.empty()) row.emplace_back("sourceHint", source_hint);
    return with_dependency(row);
}
Doc Doc::with_embedded(const std::string& id, const std::string& kind, const std::string& bytes, const std::string& entry) const {
    Doc d = with_dependency(obj("id", id, "kind", kind, "sha256", sha256(bytes), "size", bytes.size(), "mode", "embedded", "entry", entry));
    put(d.assets, entry, bytes);
    return d;
}
Doc Doc::with_hosts(const Strings& apis) const {
    Doc d = *this;
    Array all = items_of(doc_rig::get(manifest, "hostApis"));
    for (const std::string& api : apis) {
        const std::size_t at = api.find('@');
        all.push_back(obj("id", api.substr(0, at), "version", std::stoi(api.substr(at + 1)), "optional", api.ends_with('?')));
    }
    put(d.manifest, "hostApis", std::move(all));
    return d;
}
Doc Doc::with_root(const N& root) const {
    Doc d = *this;
    put(d.content, "root", root.value());
    return d;
}
Doc Doc::with_root_field(const std::string& path, const Value& value) const {
    Doc d = *this;
    put(d.content, "root", with_field(root(), path, value));
    return d;
}
Value Doc::root() const { return doc_rig::get(content, "root"); }
Value Doc::archive() const {
    Object a = obj("manifest", manifest, "document", content, "styles", styles, "graphs", graphs, "animations", animations, "stateMachines", state_machines, "scripts", scripts,
                   "assets", assets, "editor", editor, "extraEntries", extra);
    if (!dependencies.is_null()) a.emplace_back("dependencies", dependencies);
    return a;
}
Doc Doc::from(const Value& a) {
    const auto part = [&a](const char* key) { return fields_of(doc_rig::get(a, key)); };
    return {part("manifest"), part("document"), part("styles"), part("graphs"), part("animations"), part("stateMachines"), part("scripts"), doc_rig::get(a, "dependencies"),
            part("assets"), part("editor"), part("extraEntries")};
}
Doc Doc::read(const std::string& omui_bytes) { return from(doc_rig::get(mua("omui_read", arr(omui_bytes)), "archive")); }

Doc document_of(const std::string& id, bool component, const N& root, const Contract* contract, const Strings& sheet_refs, const std::vector<Sheet>& sheets) {
    Strings refs = sheet_refs;
    for (const Sheet& s : sheets) refs.push_back(s.id);
    Doc d;
    d.manifest = obj("schemaVersion", "1.0", "documentId", id, "kind", component ? "component" : "screen", "displayName", id, "uiApi", 1, "layoutSemantics", "flex-1");
    d.content = obj("root", root.value(), "styleSheets", refs);
    if (contract != nullptr) d.content.emplace_back("component", contract->value);
    for (const Sheet& s : sheets) d = d.with_style(s);
    return d;
}
Doc declare(const Doc& doc, const Strings& features, const Strings& host_apis) { return doc.with_features(features).with_hosts(host_apis); }

Doc stone_button() { return Doc::read(resource("ui/omui/stone_button.omui")); }
Doc pause_menu() { return Doc::read(resource("ui/omui/pause_menu.omui")); }

Value mua(const char* operation, const Array& arguments, const Ask& ask) {
    struct Caller {
        const Ask& ask;
        std::vector<std::uint8_t> answered = {};
        static std::int64_t answer(void* user, const char* question, const std::uint8_t* in, std::int64_t length, const std::uint8_t** out) {
            auto& me = *static_cast<Caller*>(user);
            const Value v = me.ask ? me.ask(question, decoded(in, length)) : Value();
            if (v.is_null()) return 0;
            me.answered = encoded(v);
            *out = me.answered.data();
            return std::ssize(me.answered);
        }
    } caller{ask};
    const std::vector<std::uint8_t> in = encoded(arguments);
    const std::uint8_t* out = nullptr;
    const std::int64_t length = mua_call(operation, in.data(), std::ssize(in), Caller::answer, &caller, &out);
    if (length == MUA_ERR_FORMAT) {
        const Value refused = decoded(out, mua_last_length());
        std::vector<Remark> why = remarks_of(get(refused, "findings"));
        std::string what = text(get(refused, "what"));
        for (const Remark& r : why) what += "\n    " + show(r);
        throw Refused(what, std::move(why));
    }
    if (length == MUA_ERR_ARG) throw std::invalid_argument(mua_last_error());
    if (length < 0) throw std::logic_error(mua_last_error());
    return decoded(out, length);
}

std::string show(const Remark& r) { return r.severity + " " + r.code + " " + r.entry + " " + r.pointer + ": " + r.message; }
bool Refused::has(const std::string& code) const { return std::ranges::find(remarks, code, &Remark::code) != remarks.end(); }
std::vector<Remark> remarks(const Doc& doc) { return remarks_of(mua("omui_validate", arr(doc.archive()))); }
Strings validate(const Doc& doc) {
    Strings out;
    for (const Remark& r : remarks(doc)) out.push_back(show(r));
    return out;
}
Strings used_features(const Doc& doc) { return texts(mua("used_features", arr(doc.archive()))); }
std::string sha256(const std::string& bytes) { return mason::sha256(bytes); }

std::string write_omui(const Doc& doc) { return text(mua("omui_write", arr(doc.archive()))); }
Opened read_omui(const std::string& bytes) {
    const Value read = mua("omui_read", arr(bytes));
    return {Doc::from(get(read, "archive")), remarks_of(get(read, "diagnostics"))};
}
std::map<std::string, std::string> unzip(const std::string& bytes) {
    const Value entries = mua("zip_read", arr(bytes, nullptr, "test"));
    std::map<std::string, std::string> out;
    for (const auto& [name, content] : fields_of(entries)) out[name] = text(content);
    return out;
}
std::string zip(const std::map<std::string, std::string>& entries) {
    Object all;
    for (const auto& [name, content] : entries) all.emplace_back(name, content);
    return text(mua("zip_write", arr(all)));
}
std::string replaced(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}
std::string plain_zip(const std::map<std::string, std::string>& entries) {
    std::map<std::string, std::string> safe, names;  // the names are in the bytes as they are
    for (const auto& [name, content] : entries) {
        std::string stand_in = "q" + std::to_string(safe.size());
        if (stand_in.size() > name.size()) throw std::invalid_argument("too short a name for plain_zip: " + name);
        stand_in.append(name.size() - stand_in.size(), 'q');
        safe[stand_in] = content;
        names[stand_in] = name;
    }
    std::string bytes = zip(safe);
    for (const auto& [stand_in, name] : names) bytes = replaced(bytes, stand_in, name);
    return bytes;
}
Array archive_limits(double entries, double entry_bytes, double total_bytes, double json_bytes, double nodes, double depth, double graph_nodes) {
    return arr(entries, entry_bytes, total_bytes, json_bytes, nodes, depth, graph_nodes);
}
Opened read_omui(const std::string& bytes, const Array& limits) {
    const Value read = mua("omui_read", arr(bytes, limits));
    return {Doc::from(get(read, "archive")), remarks_of(get(read, "diagnostics"))};
}

namespace {
Value edited(const Value& v, const std::string& path, const Value* value) {
    const std::size_t dot = path.find('.');
    const std::string key = path.substr(0, dot);
    Object all = fields_of(v);
    if (dot != std::string::npos) put(all, key, edited(get(v, key), path.substr(dot + 1), value));
    else if (value != nullptr) put(all, key, *value);
    else std::erase_if(all, [&](const auto& field) { return field.first == key; });
    return all;
}
}  // namespace
Value with_field(const Value& object, const std::string& path, const Value& value) { return edited(object, path, &value); }
Value without_field(const Value& object, const std::string& path) { return edited(object, path, nullptr); }
std::string json_bytes(const Value& value) { return text(mua("json_write", arr(value))); }

Value export_sbui(const Doc& doc, const ExportOptions& o) {
    Object collected, options;
    for (const auto& [id, bytes] : o.collected) collected.emplace_back(id, bytes);
    options = obj("collected", collected, "collectAll", o.collect_all, "derived", o.derived);
    if (!o.asset_id.empty()) options.emplace_back("assetId", o.asset_id);
    return get(mua("sbui_export", arr(doc.archive(), options)), "archive");
}
std::string write_sbui(const Value& archive) { return text(mua("sbui_write", arr(archive))); }
OpenedSbui read_sbui(const std::string& bytes, const SbuiOptions& o) {
    Object options = obj("rejectStale", o.reject_stale);
    if (!o.compiler_versions.is_null()) options.emplace_back("compilerVersions", o.compiler_versions);
    if (!o.limits.is_null()) options.emplace_back("limits", o.limits);
    const Value read = mua("sbui_read", arr(bytes, options));
    return {get(read, "archive"), items_of(get(read, "staleDerived")), remarks_of(get(read, "diagnostics"))};
}
Doc import_editable(const Value& sbui) { return Doc::from(get(mua("sbui_import", arr(sbui, false)), "document")); }
Imported import_portable(const Value& sbui) {
    const Value made = mua("sbui_import", arr(sbui, true));
    const Value collected = get(made, "collected");
    Strings all = texts(collected);
    for (const auto& field : fields_of(collected)) all.push_back(field.first);
    return {Doc::from(get(made, "document")), std::move(all)};
}
Value dependency(const Value& table, const std::string& id) {
    const Value rows = get(table, "dependencies");
    for (const Value& row : items_of(rows)) if (text(get(row, "id")) == id) return row;
    return {};
}

Refused refusal(const std::function<void()>& run, Where where) {
    try {
        run();
    } catch (const Refused& why) {
        report(true, "refused", {}, {}, where);
        return why;
    }
    report(false, "refused", "it was accepted", {}, where);
    return {"accepted", {}};
}

Context& Context::with_fixed_text() {
    return with_measure([](const Element& e, float scale) { return Size{static_cast<float>(utf16_length(e.text())) * 8 * scale, 16 * scale}; });
}
Context fixed_text() { return Context().with_fixed_text(); }

// --- Running ----------------------------------------------------------------------------------------------------------------------

struct Running {
    Running(const Doc& d, const Context& c) : document(d), context(c) {
        Array theme;
        for (const Sheet& s : context.theme) theme.push_back(s.value);
        // For the whole program: each document runs with the widgets of its own context, and those before it know theirs already.
        const std::vector<std::uint8_t> widgets = encoded(obj("widgets", context.widgets, "aliases", context.aliases));
        if (mui_set_widgets(widgets.data(), std::ssize(widgets)) != MUI_OK) throw std::invalid_argument(mui_last_error());
        const std::vector<std::uint8_t> setup = encoded(obj("document", wire_document(document), "theme", theme, "pixelGrid", context.pixel_grid, "hostMeasures", !context.native_text));
        const mui_host callbacks{this, [](void* user, const char* question, const std::uint8_t* in, std::int64_t length, const std::uint8_t** out) {
                                     return static_cast<Running*>(user)->ask(question, in, length, out);
                                 }};
        ui = mui_open(setup.data(), std::ssize(setup), &callbacks);
        if (ui == nullptr) throw std::invalid_argument(mui_last_error());
        for (const auto& [language, messages] : context.catalogs) call("catalog", arr(language, messages));
        call("locale", arr("en", false));
        if (!context.provider_widgets.empty()) call("provider_widgets", items_of(to_value(context.provider_widgets)));
    }
    ~Running() {
        close();
        if (host != nullptr) forget(*host);
    }
    Running(const Running&) = delete;

    std::int64_t ask(const char* question, const std::uint8_t* in, std::int64_t length, const std::uint8_t** out) noexcept {
        try {
            const Value v = answer(question, decoded(in, length));
            if (v.is_null()) return 0;
            answered = encoded(v);
            *out = answered.data();
            return std::ssize(answered);
        } catch (const std::exception& e) {
            report(false, question, std::string("the host's answer threw ") + e.what(), {}, Where::current());
            return 0;
        }
    }

    Value answer(std::string_view question, const Value& about) {
        if (const auto own = answers.find(question); own != answers.end()) return own->second(about);
        if (question == "settled") {
            const auto i = invocations.extract(number(item(about, 0)));
            if (i) *i.mapped() = {text(item(about, 1)), item(about, 2), text(item(about, 3))};
            return {};
        }
        if (question == "typeface") {
            const auto f = context.fonts.find(text(item(about, 1)));
            return f == context.fonts.end() ? Value() : Value(f->second);
        }
        if (question == "component") {
            const auto c = context.components.find(text(about));
            return c == context.components.end() ? Value() : wire_document(c->second);
        }
        if (question == "stylesheet") {
            const auto s = context.sheets.find(text(about));
            return s == context.sheets.end() ? Value() : s->second.value;
        }
        if (question == "script") {
            const auto s = context.scripts.find(text(about));
            return s == context.scripts.end() ? Value() : Value(s->second);
        }
        if (question == "sprite_pivot") {
            const auto p = context.pivots.find(text(about));
            return p == context.pivots.end() ? Value() : arr(p->second.first, p->second.second);
        }
        if (question == "image") {
            const auto i = context.images.find(text(item(about, 1)));
            return i == context.images.end() ? Value() : i->second;
        }
        if (question == "measure") {
            const Size s = context.measure ? context.measure(element(item(about, 0)), real(item(about, 5))) : Size();
            return arr(s.width, s.height);
        }
        if (question == "baseline") return item(about, 2);
        if (question == "matches") return matches(text(item(about, 0)), text(item(about, 1)));
        if (question == "copy") return clipboard = text(about), Value();
        if (question == "paste") return clipboard;
        if (question == "eligible") return eligible && eligible(element(about));
        if (question == "event") return event(about);
        if (question == "animation") return animation(about), Value();
        if (question == "dismissed") return dismissed.at(whole(item(about, 0)))(capitals(item(about, 1))), Value();
        if (question == "draw" || question == "prepare") return draw(question == "prepare", about);
        if (question == "graphs") return graphs(text(about));
        if (question == "sound") return (services.play_sound ? services.play_sound(text(item(about, 0)), item(about, 1)) : void()), Value();
        if (question == "navigate") return services.navigate && services.navigate(text(item(about, 0)), item(about, 1));
        if (question == "request_close") return (services.request_close ? services.request_close() : void()), Value();
        if (host != nullptr) if (auto v = host->answer(*this, question, about)) return *v;
        return {};
    }

    Value event(const Value& v) {
        Event e;
        e.type = capitals(doc_rig::get(v, "type"));
        e.phase = capitals(doc_rig::get(v, "phase"));
        e.device = capitals(doc_rig::get(v, "device"));
        e.reason = capitals(doc_rig::get(v, "reason"));
        const auto n = [&v](const char* key) { return real(doc_rig::get(v, key)); };
        const auto i = [&v](const char* key) { return whole(doc_rig::get(v, key)); };
        const auto s = [&v](const char* key) { return text(doc_rig::get(v, key)); };
        e.action = s("action");
        e.time = number(doc_rig::get(v, "time"));
        e.target = element(doc_rig::get(v, "target")), e.current = element(doc_rig::get(v, "current")), e.related = element(doc_rig::get(v, "related"));
        e.x = n("x"), e.y = n("y"), e.local_x = n("localX"), e.local_y = n("localY"), e.scale = n("scale"), e.dx = n("dx"), e.dy = n("dy");
        e.button = i("button"), e.buttons = i("buttons"), e.mods = i("mods"), e.clicks = i("clicks"), e.key = i("key"), e.composition = i("composition"), e.cursor = i("cursor");
        e.repeat = doc_rig::get(v, "repeat").is_true();
        e.text = s("text"), e.previous = s("previous");
        if (const Value d = doc_rig::get(v, "drag"); !d.is_null()) e.drag = {this, whole(doc_rig::get(d, "id"))};
        e.payload = doc_rig::get(v, "payload");
        e.stopped = doc_rig::get(v, "stopped").is_true(), e.prevented = doc_rig::get(v, "prevented").is_true();
        Object out;
        try {
            const Handler handler = handlers.at(static_cast<std::size_t>(i("handler") - 1));  // a copy: it may add others
            handler(e);
        } catch (const std::exception& problem) {
            out = obj("failed", problem.what());
        }
        for (const auto& [key, on] : {std::pair("stop", e.stopped), std::pair("stopNow", e.stopped_now), std::pair("prevent", e.prevented), std::pair("accept", e.accepted)}) out.emplace_back(key, on);
        if (e.offered) out.emplace_back("payload", *e.offered);
        return out;
    }

    // Null: done; or "unknown", or [the problem].
    Value draw(bool prepare, const Value& v) {
        if (!context.drawer) return "unknown";
        const auto argb = [&v](std::size_t i) { return static_cast<std::uint32_t>(number(item(v, i), 0)); };
        const Value handle = item(v, 2);
        try {
            const bool drawn = context.drawer({prepare, text(item(v, 0)), text(item(v, 1)), element(handle), rect_of(item(v, 3)), real(item(v, 4)), argb(5), argb(6), surface,
                                               [this, handle] { call("draw_provider", arr(handle)); }});
            return drawn ? Value() : Value("unknown");
        } catch (const std::exception& e) {
            return arr(e.what());
        }
    }

    double listener(Lines* lines) {
        if (lines == nullptr) return 0;
        listeners.push_back(lines);
        return static_cast<double>(listeners.size());
    }
    void animation(const Value& v) {
        Lines& lines = *listeners.at(static_cast<std::size_t>(whole(item(v, 0)) - 1));
        const std::string signal = text(item(v, 2));
        lines.push_back(signal == "event" ? "event:" + text(item(v, 3)) : signal == "finished" ? "done" : signal);
    }

    // The document's graphs as Lua, as a host compiles them.
    Value graphs(const std::string& id) {
        const Doc& d = id == document.id() ? document : context.components.at(id);
        const Value scene = graph_scene(d, context);
        Array out;
        for (const auto& [name, graph] : d.graphs) {
            const Value c = mua("graph_compile", arr(scene, graph, graph_debug));
            Array problems;
            const Value found = doc_rig::get(c, "diagnostics");
            for (const Value& p : items_of(found)) {
                const std::string severity = text(item(p, 0)), function = text(item(p, 3)), node = text(item(p, 4));
                if (severity == "INFO") continue;
                const std::string where = name + (function.empty() && node.empty() ? "" : "#") + (function.empty() ? "" : "fn:" + function + (node.empty() ? "" : "/")) + node;
                problems.push_back(obj("severity", severity == "ERROR" ? "error" : "warning", "node", where, "message", text(item(p, 1)) + ": " + text(item(p, 6))));
            }
            Object made = obj("id", name, "problems", problems);
            if (const Value lua = doc_rig::get(c, "lua"); !lua.is_null()) made.emplace_back("lua", lua);
            out.push_back(std::move(made));
        }
        return out;
    }

    Value call(const char* operation, const Array& arguments) {
        if (closed()) return {};
        const std::vector<std::uint8_t> in = encoded(arguments);
        const std::uint8_t* out = nullptr;
        depth++;
        const std::int64_t length = mui_call(ui, operation, in.data(), std::ssize(in), &out);
        depth--;
        const std::string problem = length < 0 ? mui_last_error() : "";
        const Value v = decoded(out, length);
        close_if_wanted();
        if (length == MUI_ERR_ARG) throw std::invalid_argument(problem);
        if (length < 0) throw std::logic_error(problem);
        return v;
    }
    void frame_call(std::int32_t (*run)(Running&)) {
        if (closed()) return;
        depth++;
        const std::int32_t result = run(*this);
        depth--;
        const std::string problem = result < 0 ? mui_last_error() : "";
        close_if_wanted();
        if (result < 0) throw std::logic_error(problem);
    }

    bool closed() const { return ui == nullptr || close_wanted; }
    // A document may close itself from a handler: it goes when the call it is in returns.
    void close() {
        if (closed()) return;
        call("close", {});
        close_wanted = true;
        close_if_wanted();
    }
    void close_if_wanted() {
        if (!close_wanted || depth > 0 || ui == nullptr) return;
        mui_close(std::exchange(ui, nullptr));
    }
    void forget(Host& h) {
        h.documents_.erase(this);
        for (const auto& r : h.roots_) r.second->observers.erase(this);
        std::erase_if(h.pending_, [this](const auto& p) { return p.second == this; });
    }

    Element element(const Value& handle) {
        if (handle.number() == nullptr) return {};
        auto& about = known[*handle.number()];
        if (about == nullptr) {
            const Value v = call("about", arr(handle));
            about = std::make_shared<const Element::About>(Element::About{text(doc_rig::get(v, "key")), text(doc_rig::get(v, "id")), text(doc_rig::get(v, "name")), text(doc_rig::get(v, "type")),
                                                                         text(doc_rig::get(v, "component"))});
        }
        return {this, *handle.number(), about};
    }
    std::vector<Element> elements(const Value& handles) {
        std::vector<Element> out;
        for (const Value& h : items_of(handles)) out.push_back(element(h));
        return out;
    }

    Doc document;
    Context context;
    mui_instance* ui = nullptr;
    int depth = 0;  // of calls into the runtime
    bool close_wanted = false, graph_debug = false;
    std::vector<std::uint8_t> answered;  // valid until the next question
    std::map<double, std::shared_ptr<const Element::About>> known;
    std::vector<Handler> handlers;
    std::vector<Lines*> listeners;
    std::map<int, std::function<void(std::string)>> dismissed;
    std::function<bool(const Element&)> eligible;
    std::string clipboard;
    std::map<std::string, std::function<Value(const Value&)>, std::less<>> answers;
    std::map<double, std::shared_ptr<Invocation>> invocations;  // pending
    mp_surface* surface = nullptr;  // being painted
    Services services;
    Host* host = nullptr;
    double seconds = 0;       // of the frame being run
    float viewport[4] = {0, 0, 1, 1};
};

// --- Elements ------------------------------------------------------------------------------------------------------------------------

const std::string& Element::key() const { return about_->key; }
const std::string& Element::id() const { return about_->id; }
const std::string& Element::name() const { return about_->name; }
const std::string& Element::type() const { return about_->type; }
const std::string& Element::component_id() const { return about_->component; }

Value Element::call(const char* operation, const Array& more) const {
    if (ui_ == nullptr) throw std::logic_error(std::string("no element to ask for ") + operation);
    Array all = arr(handle_);
    all.insert(all.end(), more.begin(), more.end());
    return ui_->call(operation, all);
}
Value Element::fact(const char* name) const { return call("fact", arr(name)); }
float Element::scroll(std::size_t i) const { return real(item(fact("scroll"), i)); }

Element Element::parent() const { return ui_->element(fact("parent")); }
std::vector<Element> Element::children() const { return ui_->elements(fact("children")); }
Element Element::insert_child(int index, const N& definition) const { return ui_->element(call("insert", arr(index, definition.value()))); }
void Element::remove() const {
    if (is_removed()) throw std::logic_error(show(*this) + " was removed");
    call("remove");
}
bool Element::is_removed() const { return ui_->closed() || !call("alive").is_true(); }

Value Element::prop(const std::string& property) const { return call("prop", arr(property)); }
Value Element::base_prop(const std::string& property) const { return call("base_prop", arr(property)); }
std::string Element::text(const std::string& property) const { return doc_rig::text(prop(property)); }
bool Element::set_prop(const std::string& property, const Value& value) const { return call("write", arr("prop", property, value)).is_true(); }
void Element::clear_prop(const std::string& property) const { call("put_prop", arr("local", property)); }
Value Element::local_prop(const std::string& property) const { return call("layer_prop", arr("local", property)); }

Strings Element::classes() const { return texts(fact("classes")); }
bool Element::has_class(const std::string& name) const {
    const Strings all = classes();
    return std::ranges::find(all, name) != all.end();
}
void Element::add_class(const std::string& name) const { call("write", arr("class", name, true)); }
void Element::remove_class(const std::string& name) const { call("write", arr("class", name, false)); }
Strings Element::states() const { return texts(fact("states")); }
bool Element::has_state(const std::string& name) const {
    const Strings on = states();
    return std::ranges::find(on, name) != on.end() || (name == "disabled" && !is_enabled_in_hierarchy());
}
void Element::set_state(const std::string& name, bool on) const { call("set_state", arr(name, on)); }
void Element::set_enabled(bool on) const { call("set_enabled", arr(on)); }
bool Element::is_enabled_in_hierarchy() const { return fact("enabledInHierarchy").is_true(); }

Value Element::style(const std::string& property) const { return get(get(call("style"), property.starts_with("--") ? "customs" : "values"), property); }
Value Element::base_style(const std::string& property) const { return get(get(call("base_style"), property.starts_with("--") ? "customs" : "values"), property); }
double Element::number(const std::string& property, double fallback) const { return doc_rig::number(style(property), fallback); }
std::string Element::keyword(const std::string& property, const std::string& fallback) const {
    const Value v = style(property);
    return v.string() == nullptr ? fallback : *v.string();
}
Value Element::transition(const std::string& property) const {
    const Value all = get(call("style"), "transitions");
    Value any;
    for (const Value& t : items_of(all)) {
        if (doc_rig::text(get(t, "property")) == property) return t;
        if (doc_rig::text(get(t, "property")) == "all") any = t;
    }
    return any;
}
void Element::set_style(const std::string& property, const Value& value) const { call("write", arr("style", property, value)); }
void Element::clear_style(const std::string& property) const { call("put_style", arr("local", property)); }
Value Element::local_style(const std::string& property) const { return call("layer_style", arr("local", property)); }
Value Element::animated_style(const std::string& property) const { return call("layer_style", arr("animation", property)); }
void Element::set_animated_style(const std::string& property, const Value& value) const { call("put_style", arr("animation", property, value)); }
void Element::clear_animated_style(const std::string& property) const { call("put_style", arr("animation", property)); }
bool Element::is_collapsed() const { return fact("collapsed").is_true(); }
bool Element::is_visible() const { return fact("visible").is_true(); }

Rect Element::rect() const { return rect_of(fact("rect")); }
Rect Element::layout_rect() const { return rect_of(fact("layoutRect")); }
Rect Element::paint_bounds() const { return rect_of(fact("paintBounds")); }
bool Element::is_scroll_container() const { return fact("scrolls").is_true(); }
void Element::scroll_to(float x, float y) const { call("scroll_to", arr(x, y)); }
void Element::scroll_into_view() const { call("scroll_into_view"); }

bool Element::is_bound(const std::string& target) const { return !call("binding_mode", arr(target)).is_null(); }
void Element::on(const std::string& event, Handler handler, Phase phase) const {
    ui_->handlers.push_back(std::move(handler));
    call("listen", arr(wire(event, '-'), phase == TRICKLE_DOWN, ui_->handlers.size()));
}

// --- What input is about ---------------------------------------------------------------------------------------------------------------

Value Drag::field(const char* name) const { return get(ui->call("drag", arr(id)), name); }
Element Drag::source() const { return ui->element(field("source")); }
Element Drag::acceptor() const { return ui->element(field("acceptor")); }
Element Drag::drop_target() const { return ui->element(field("dropTarget")); }
Value Drag::payload() const { return field("payload"); }
std::string Drag::device() const { return capitals(field("device")); }
std::string Drag::outcome() const { return text(field("outcome")); }
std::string Drag::cancel_reason() const { return field("reason").is_null() ? "null" : capitals(field("reason")); }
bool Drag::is_current() const { return field("current").is_true(); }

Value TextField::field(const char* name) const { return get(element.call("text_field"), name); }
std::string TextField::text() const { return doc_rig::text(field("text")); }
std::string TextField::display_text() const { return doc_rig::text(field("shown")); }
std::string TextField::selected_text() const {
    const auto from = static_cast<std::size_t>(selection_start()), to = static_cast<std::size_t>(selection_end());
    return mason::ui::utf8(mason::ui::utf16(text()).substr(from, to - from));
}
int TextField::caret() const { return whole(field("caret")); }
int TextField::display_caret() const { return whole(field("shownCaret")); }
int TextField::selection_start() const { return whole(field("selectionStart")); }
int TextField::selection_end() const { return whole(field("selectionEnd")); }
void TextField::select(int anchor, int caret) const { element.call("select_text", arr(anchor, caret)); }
bool TextField::focused() const { return field("focused").is_true(); }
bool TextField::caret_visible() const { return field("caretVisible").is_true(); }

// --- Ui ----------------------------------------------------------------------------------------------------------------------------------

Ui::Ui(const Doc& document, const Context& context) : running_(std::make_unique<Running>(document, context)) {}
Ui::~Ui() = default;
Ui::Ui(Ui&&) noexcept = default;
Ui& Ui::operator=(Ui&&) noexcept = default;

Context& Ui::context() { return running_->context; }
std::string& Ui::clipboard() { return running_->clipboard; }
void Ui::answer(const std::string& question, std::function<Value(const Value&)> answer) { running_->answers[question] = std::move(answer); }
Value Ui::call(const char* operation, const Array& arguments) { return running_->call(operation, arguments); }

Element Ui::root() { return running_->element(call("root")); }
Element Ui::find(const std::string& key) { return running_->element(call("find", arr(key))); }
Element Ui::el(const std::string& key) {
    const Element e = find(key);
    if (!e) throw std::runtime_error("no element " + key);
    return e;
}
std::vector<Element> Ui::elements() { return running_->elements(call("elements")); }
std::vector<Element> Ui::select(const std::string& selector) { return running_->elements(call("select", arr(selector))); }
Element Ui::q(const std::string& selector) {
    const std::vector<Element> all = select(selector);
    return all.empty() ? Element() : all.front();
}
ReloadReport Ui::reload(const Doc& document) {
    running_->document = document;
    const Value r = call("reload", arr(wire_document(document)));
    return {texts(item(r, 0)), texts(item(r, 1)), texts(item(r, 2))};
}
ReloadReport Ui::reload() { return reload(Doc(running_->document)); }

void Ui::metrics(float width, float height, float ui_scale, float pixel_ratio) {
    call("metrics", arr(width, height, ui_scale, pixel_ratio));
    const float all[] = {width, height, ui_scale, pixel_ratio};
    std::ranges::copy(all, running_->viewport);
}
Stats Ui::update() {
    const Value s = call("update");
    return {whole(item(s, 0)), whole(item(s, 1)), whole(item(s, 2)), whole(item(s, 3)), item(s, 4).is_true()};
}
int Ui::resolve_styles() { return whole(call("resolve_styles")); }
void Ui::advance_clock(double seconds) { call("advance", arr(seconds)); }
void Ui::frame(double seconds) {
    running_->seconds = seconds;
    running_->frame_call([](Running& r) { return mui_frame(r.ui, r.seconds); });
}
Rect Ui::take_dirty_region() { return rect_of(call("dirty_region")); }
void Ui::preferences(bool reduced_motion, float text_scale) { call("preferences", arr(reduced_motion, text_scale)); }
void Ui::locale(const std::string& language, bool pseudo) { call("locale", arr(language, pseudo)); }
void Ui::set_subpixel_animation(bool on) { call("subpixel_animation", arr(on)); }
void Ui::set_pointer(float x, float y) { call("pointer", arr(x, y)); }
bool Ui::pointer_ghost_shown() { return call("ghost_shown").is_true(); }
Element Ui::hit_test(float x, float y) { return running_->element(call("hit", arr(x, y))); }
Element Ui::hit_design(float x, float y, std::function<bool(const Element&)> eligible) {
    running_->eligible = std::move(eligible);
    return running_->element(call("hit_design", arr(x, y)));
}
std::vector<Finding> Ui::diagnostics() {
    const Value all = call("diagnostics");
    std::vector<Finding> out;
    for (const Value& d : items_of(all)) out.push_back({doc_rig::text(item(d, 0)), doc_rig::text(item(d, 1)), doc_rig::text(item(d, 2)), doc_rig::text(item(d, 3))});
    return out;
}
bool Ui::has(const std::string& code) {
    const std::vector<Finding> all = diagnostics();
    return std::ranges::find(all, code, &Finding::code) != all.end();
}
bool Ui::has(const std::string& code, const std::string& element) {
    const std::vector<Finding> all = diagnostics();
    return std::ranges::any_of(all, [&](const Finding& f) { return f.code == code && f.element == element; });
}

void Ui::tick(double seconds) { call("input_tick", arr(seconds)); }
void Ui::sync() { call("input_sync"); }
void Ui::input_settings(const InputSettings& s) {
    call("input_settings", arr(s.double_click_time, s.double_click_distance, s.drag_threshold, s.wheel_step, s.tooltip_delay, s.controller_repeat_delay, s.controller_repeat_interval,
                               s.caret_blink_interval));
}
void Ui::action_map(const Object& bindings) { call("action_map", arr(bindings)); }
bool Ui::pointer_move(float x, float y) { return call("pointer_move", arr(x, y)).is_true(); }
void Ui::pointer_leave() { call("pointer_leave"); }
bool Ui::pointer_down(float x, float y, int button, int mods) { return call("pointer_down", arr(x, y, button, mods)).is_true(); }
bool Ui::pointer_up(float x, float y, int button, int mods) { return call("pointer_up", arr(x, y, button, mods)).is_true(); }
bool Ui::wheel(float x, float y, float dx, float dy, int mods) { return call("wheel", arr(x, y, dx, dy, mods)).is_true(); }
bool Ui::key_down(int key, int mods, bool repeat) { return call("key_down", arr(key, mods, repeat)).is_true(); }
bool Ui::key_up(int key, int mods) { return call("key_up", arr(key, mods)).is_true(); }
bool Ui::type(const std::string& text) { return call("type", arr(text)).is_true(); }
bool Ui::type_code_point(int code_point) { return call("type", arr(code_point)).is_true(); }
bool Ui::composition(const std::string& phase, const std::string& text, int cursor) {
    const Strings phases = list("START", "UPDATE", "COMMIT", "CANCEL");
    const auto at = std::ranges::find(phases, phase);
    if (at == phases.end()) throw std::invalid_argument("no composition phase " + phase);
    return call("compose", arr(at - phases.begin(), text, cursor)).is_true();
}
bool Ui::gamepad(int button, bool down) { return call("gamepad", arr(button, down)).is_true(); }
double Ui::input_time() { return doc_rig::number(get(call("input_state"), "time")); }
std::string Ui::last_device() { return capitals(get(call("input_state"), "device")); }
Element Ui::last_click() { return running_->element(get(call("input_state"), "clicked")); }
Element Ui::pointer_capture() { return running_->element(get(call("input_state"), "captured")); }
bool Ui::capture_pointer(const Element& e) { return e.call("capture_pointer").is_true(); }
void Ui::cancel_interactions(const std::string& reason) { call("cancel_interactions", arr(wire(reason, '_'))); }

Element Ui::focused() { return running_->element(item(call("focus_state"), 0)); }
std::string Ui::focus_key() {
    const Element e = focused();
    return e ? e.key() : std::string();
}
bool Ui::focus_visible() { return item(call("focus_state"), 1).is_true(); }
Element Ui::active_modal() { return running_->element(item(call("focus_state"), 2)); }
std::vector<Element> Ui::tab_order() { return running_->elements(call("tab_order")); }
bool Ui::focus(const Element& e, const std::string& device) { return e.call("focus", arr(wire(device, '_'))).is_true(); }
void Ui::blur(const std::string& device) { call("blur", arr(wire(device, '_'))); }
void Ui::open_modal(const Element& e) { e.call("open_modal"); }
void Ui::open_popup(const Element& e, const Element& anchor, std::function<void(std::string)> dismissed) {
    int id = 0;
    if (dismissed) {
        id = static_cast<int>(running_->dismissed.size()) + 1;
        running_->dismissed[id] = std::move(dismissed);
    }
    e.call("open_popup", arr(anchor ? Value(anchor.handle()) : Value(), id));
}
void Ui::show_popup(const Element& e) { e.call("show_popup"); }
void Ui::close_scope(const Element& e) { e.call("close_scope"); }
bool Ui::is_open(const Element& e) { return e.call("scope_open").is_true(); }
std::optional<Tooltip> Ui::tooltip() {
    const Value t = call("tooltip");
    if (t.is_null()) return std::nullopt;
    return Tooltip{running_->element(get(t, "target")), doc_rig::text(get(t, "text")), rect_of(get(t, "anchor")), real(get(t, "x")), real(get(t, "y")), get(t, "fromFocus").is_true()};
}

Drag Ui::drag() {
    const Value d = call("drag");
    return d.is_null() ? Drag() : Drag{running_.get(), whole(get(d, "id"))};
}
Drag Ui::start_drag(const Element& source, const Value& payload, const std::string& device) {
    const Value d = source.call("start_drag", arr(payload, wire(device, '_')));
    return d.is_null() ? Drag() : Drag{running_.get(), whole(get(d, "id"))};
}
void Ui::cancel_drag(const std::string& reason) { call("cancel_drag", arr(wire(reason, '_'))); }

int Ui::new_owner() { return whole(call("new_owner")); }
double Ui::tween(const std::string& key, const Value& targets, double seconds, const std::string& easing, const TweenOptions& o, Lines* lines) {
    Object curve = obj("easing", easing);
    if (!o.bezier.is_null()) curve.emplace_back("bezier", o.bezier);
    return doc_rig::number(call("tween", arr(o.owner, key, targets, seconds, curve,
        obj("delay", o.delay, "clock", o.clock, "fill", o.fill, "from", o.from.is_null() ? Value(Object()) : o.from, "add", o.add), running_->listener(lines))));
}
double Ui::play(const Clip& clip, const PlayOptions& o, Lines* lines) {
    Object options = obj("clock", o.clock, "speed", o.speed, "blend", o.blend, "fill", o.fill, "at", o.at, "restart", o.restart, "add", o.add);
    if (!o.loop.empty()) options.emplace_back("loop", o.loop);
    return doc_rig::number(call("play", arr(o.owner, clip.value, "", options, running_->listener(lines))));
}
bool Ui::stop(double token, const std::string& mode) { return call("stop", arr(token, mode)).is_true(); }
bool Ui::seek(double token, double seconds) { return call("seek", arr(token, seconds)).is_true(); }
bool Ui::set_speed(double token, double speed) { return call("set_speed", arr(token, speed)).is_true(); }
bool Ui::is_running(double token) { return call("running", arr(token)).is_true(); }
double Ui::elapsed(double token) { return doc_rig::number(call("elapsed", arr(token))); }
void Ui::release(const std::string& key, const std::string& property) { call("release", arr(key, property)); }
void Ui::release_held(int owner, double keep) { call("release_held", arr(owner, keep)); }
void Ui::clear_animations(int owner) { call("clear_animations", arr(owner)); }
int Ui::active() { return whole(item(call("animations"), 0)); }
int Ui::active_transitions() { return whole(item(call("animations"), 1)); }
int Ui::channel_count() { return whole(item(call("animations"), 2)); }
bool Ui::animating() { return item(call("animations"), 3).is_true(); }
double Ui::clock(const std::string& name) { return doc_rig::number(call("clock", arr(name))); }
void Ui::clock_advance(const std::string& name, double seconds) { call("clock_advance", arr(name, seconds)); }
void Ui::clock_set(const std::string& name, double seconds) { call("clock_set", arr(name, seconds)); }
void Ui::clock_define(const std::string& name) { call("clock_define", arr(name)); }
double Ui::machine_set(const std::string& instance, const std::string& machine, const std::string& state, Lines* lines) {
    return doc_rig::number(call("machine_set", arr(instance, machine, state, running_->listener(lines))), 0);
}
std::string Ui::machine_state(const std::string& instance, const std::string& machine) { return doc_rig::text(call("machine_state", arr(instance, machine))); }

std::string Ui::label_text(const Element& e) { return doc_rig::text(e.call("label_text")); }
Value Ui::accessibility(const std::string& device) { return call("accessibility", arr(wire(device, '_'))); }

void Ui::close() { running_->close(); }
bool Ui::is_closed() const { return running_->closed(); }

Ui run(const Doc& document, const Context& context) {
    Ui ui(document, context);
    ui.resolve_styles();
    return ui;
}
void frame(Ui& ui, double seconds) {
    ui.advance_clock(seconds);
    ui.resolve_styles();
}
Value shown(Ui& ui, const std::string& key, const std::string& property) { return ui.el(key).style(property); }
double num(Ui& ui, const std::string& key, const std::string& property) { return number(shown(ui, key, property)); }
Ui laid(const Doc& document, const Context& context, float width, float height, float ui_scale, float pixel_ratio) {
    Ui ui(document, context);
    ui.metrics(width, height, ui_scale, pixel_ratio);
    ui.update();
    return ui;
}
Strings keys(const std::vector<Element>& elements) {
    Strings out;
    for (const Element& e : elements) out.push_back(e.key());
    return out;
}

// --- InputRig ------------------------------------------------------------------------------------------------------------------------------

InputRig::InputRig(const Doc& document, float width, float height, const InputSettings& settings) : InputRig(document, fixed_text(), width, height, settings) {}
InputRig::InputRig(const Doc& document, const Context& context, float width, float height, const InputSettings& settings) : ui(laid(document, context, width, height)) {
    ui.input_settings(settings);
    frame();
}
void InputRig::frame() {
    ui.update();
    ui.sync();
    ui.update();
}
bool InputRig::click(const std::string& key) {
    const float x = cx(key), y = cy(key);
    const bool down = ui.pointer_down(x, y), up = ui.pointer_up(x, y);
    frame();
    return down || up;
}
bool InputRig::press(int key, int mods) {
    const bool down = ui.key_down(key, mods), up = ui.key_up(key, mods);
    frame();
    return down || up;
}
void InputRig::listen(const std::string& key, Phase phase, const Strings& events) {
    for (const std::string& type : events) el(key).on(type, [this](Event& e) { log.push_back(e.type + "@" + e.current.key() + "/" + e.phase); }, phase);
}

// --- Host data -------------------------------------------------------------------------------------------------------------------------------

Value type_list(const Value& item, const std::string& identity) {
    Object t = obj("item", item);
    if (!identity.empty()) t.emplace_back("identity", identity);
    return t;
}
Value or_null(const Value& type) {
    Object t = fields_of(type);
    put(t, "nullable", true);
    return t;
}

namespace {

// `v` with what is at ".a[1].b" (from `at` on) replaced.
Value with_path(const Value& v, const std::string& path, std::size_t at, const Value& replacement) {
    if (at >= path.size() || path == ".") return replacement;
    if (path[at] == '[') {
        const std::size_t end = path.find(']', at);
        Array all = items_of(v);
        Value& one = all.at(static_cast<std::size_t>(std::stoi(path.substr(at + 1, end - at - 1))));
        one = with_path(one, path, end + 1, replacement);
        return all;
    }
    const std::size_t from = path[at] == '.' ? at + 1 : at, end = std::min(path.find_first_of(".[", from), path.size());
    const std::string name = path.substr(from, end - from);
    Object all = fields_of(v);
    put(all, name, with_path(get(v, name), path, end, replacement));
    return all;
}

}  // namespace

Value Host::Root::state() const { return not_ready.is_null() ? Value(obj("ready", value_)) : not_ready; }
void Host::Root::changed(Value change) {
    const std::set<Running*> all = observers;  // one of them may stop observing
    for (Running* ui : all) if (observers.contains(ui)) ui->call("data_changed", arr(arr(change)));
}
void Host::Root::set(const Value& value) {
    if (not_ready.is_null() && value == value_) return;
    value_ = value;
    not_ready = {};
    changed(obj("root", name, "state", state()));
}
void Host::Root::set_path(const std::string& path, const Value& value) { set(with_path(value_, path, 0, value)); }
void Host::Root::loading() { not_ready = "loading", changed(obj("root", name, "state", state())); }
void Host::Root::missing() { not_ready = "missing", changed(obj("root", name, "state", state())); }
void Host::Root::fail(const std::string& message) { not_ready = obj("failed", message), changed(obj("root", name, "state", state())); }

Array Host::Root::items() const { return items_of(value_); }
int Host::Root::index_of(const Value& id) const {
    const Array all = items();
    for (std::size_t i = 0; i < all.size(); i++) {
        const Value one = get(all[i], identity);
        if (one == id || (one.number() != nullptr && id.string() != nullptr && show(one) == *id.string())) return static_cast<int>(i);
    }
    return -1;
}
void Host::Root::edited(Array items, Array changes) {
    const bool was_ready = not_ready.is_null();
    value_ = std::move(items);
    not_ready = {};
    changed(was_ready ? obj("root", name, "changes", changes) : obj("root", name, "state", state()));
}
void Host::Root::add(const Value& item) { insert(static_cast<int>(items().size()), item); }
void Host::Root::insert(int index, const Value& item) {
    if (index_of(get(item, identity)) >= 0) throw std::invalid_argument("the identity is already in the collection");
    Array all = items();
    all.insert(all.begin() + index, item);
    edited(std::move(all), arr(arr("insert", index, item)));
}
void Host::Root::update(const Value& item) {
    const int i = index_of(get(item, identity));
    if (i < 0) throw std::invalid_argument("no item with that identity");
    Array all = items();
    all[static_cast<std::size_t>(i)] = item;
    edited(std::move(all), arr(arr("update", i, item)));
}
void Host::Root::remove(const std::string& id) {
    const int i = index_of(id);
    if (i < 0) throw std::invalid_argument("no item with that identity");
    Array all = items();
    all.erase(all.begin() + i);
    edited(std::move(all), arr(arr("remove", i)));
}
void Host::Root::move(int from, int to) {
    Array all = items();
    const Value one = all[static_cast<std::size_t>(from)];
    all.erase(all.begin() + from);
    all.insert(all.begin() + to, one);
    edited(std::move(all), arr(arr("move", from, to)));
}
void Host::Root::set_all(const Array& next) {
    const auto edits = mason::ui::diff_lists(items(), next, identity);
    if (!edits) throw std::invalid_argument("an item has no identity of its own");
    Array changes;
    for (const mason::ui::ListChange& c : *edits) {
        using enum mason::ui::ListChange::Kind;
        changes.push_back(c.kind == kInsert ? arr("insert", c.index, c.item) : c.kind == kRemove ? arr("remove", c.index) : c.kind == kUpdate ? arr("update", c.index, c.item)
                                                                                                                      : arr("move", c.index, c.to));
    }
    if (!changes.empty() || !not_ready.is_null()) edited(next, std::move(changes));
}

Host::Root& Host::cell(const std::string& name, const Value& type, const Value& initial, const RootOptions& options) {
    auto& r = roots_[name];
    r = std::make_unique<Root>();
    r->host = this;
    r->name = name;
    r->identity = text(get(type, "identity"));
    r->type = type;
    r->value_ = initial;
    r->options = options;
    return *r;
}
void Host::action(const std::string& id, const Value& params, Action run, const ActionOptions& options) { actions_[id] = {params, std::move(run), options}; }
void Host::converter(const std::string& name, const Value& result, std::function<Value(const Value&)> to, std::function<Value(const Value&)> back) {
    converters_[name] = {result, std::move(to), std::move(back)};
}
void Host::complete(double token, const Value& result) {
    if (const auto p = pending_.extract(token)) p.mapped()->call("complete", arr(token, obj("ok", result)));
    else throw std::logic_error("no call is pending under that token");
}
void Host::fail(double token, const std::string& message) {
    if (const auto p = pending_.extract(token)) p.mapped()->call("complete", arr(token, obj("failed", "java.lang.IllegalStateException: " + message, "message", message)));
    else throw std::logic_error("no call is pending under that token");
}
void Host::advance_epoch(const std::string& reason) {
    const std::set<Running*> all = documents_;
    for (Running* ui : all) ui->call("advance_epoch", arr(reason));
}

void Host::bind(Ui& ui) {
    std::map<std::string, double> versions;
    const Value apis = get(ui.running().document.manifest, "hostApis");
    for (const Value& h : items_of(apis)) {
        double& v = versions[text(get(h, "id"))];
        v = std::max(v, number(get(h, "version"), 1));
    }
    Object contracts;
    for (const auto& [id, version] : versions) contracts.emplace_back(id, version);
    bind(ui, contracts);
}
void Host::bind(Ui& ui, const Value& contracts) {
    Host* const before = std::exchange(ui.running().host, this);  // it is asked while it is bound
    try {
        ui.call("bind", arr(contracts));
    } catch (...) {
        ui.running().host = before;
        throw;
    }
    documents_.insert(&ui.running());
}

// None: it is not a question for the host's data.
std::optional<Value> Host::answer(Running& ui, std::string_view question, const Value& about) {
    if (question == "root") {
        const auto r = roots_.find(text(about));
        if (r == roots_.end()) return Value();
        Object out = obj("type", r->second->type, "contract", r->second->options.contract);
        if (!r->second->options.commit.empty()) out.emplace_back("commit", r->second->options.commit);
        return out;
    }
    if (question == "state") {
        Root& r = *roots_.at(text(item(about, 0)));
        if (item(about, 1).is_true()) r.observers.insert(&ui);
        return r.state();
    }
    if (question == "unobserve") return roots_.at(text(about))->observers.erase(&ui), Value();
    if (question == "validate") {
        const Validator& problem = roots_.at(text(get(about, "root")))->options.validator;
        const std::string what = problem ? problem(text(get(about, "path")), get(about, "value"), get(about, "draft")) : "";
        return what.empty() ? Value() : Value(what);
    }
    if (question == "action") {
        const auto a = actions_.find(text(about));
        if (a == actions_.end()) return Value();
        const ActionOptions& o = a->second.options;
        return obj("contract", o.contract, "since", o.since, "params", a->second.params, "result", o.result, "reentrancy", o.reentrancy, "cancellable", o.cancellable);
    }
    if (question == "start") {
        const Call c{number(get(about, "token")), text(get(about, "action")), text(get(about, "element")), text(get(about, "origin")), get(about, "args")};
        calls.push_back(c);
        pending_[c.token] = &ui;  // what it does may ask for its end
        try {
            const std::optional<Value> result = actions_.at(c.action).run(c);
            if (!result) return Value();
            pending_.erase(c.token);
            return obj("ok", *result);
        } catch (const Failed& e) {
            pending_.erase(c.token);
            return obj("failed", std::string("java.lang.IllegalStateException: ") + e.what(), "message", e.what());
        } catch (const std::exception& e) {
            pending_.erase(c.token);
            return obj("threw", std::string("java.lang.IllegalStateException: ") + e.what(), "message", e.what());
        }
    }
    if (question == "cancel") return cancelled.push_back(number(about)), Value();
    if (question == "converter") {
        const auto c = converters_.find(text(about));
        return c == converters_.end() ? Value() : obj("result", c->second.result, "back", static_cast<bool>(c->second.back));
    }
    if (question == "convert") {
        const Converter& c = converters_.at(text(item(about, 0)));
        try {
            return obj("value", (item(about, 1).is_true() ? c.back : c.to)(item(about, 2)));
        } catch (const std::exception& e) {
            return obj("failed", e.what());
        }
    }
    return std::nullopt;
}

namespace {
BindingStatus status_of(const Value& v) { return {text(item(v, 0)), text(item(v, 1))}; }
}  // namespace

std::optional<BindingStatus> status(Ui& ui, const std::string& key, const std::string& target) {
    const Value v = ui.el(key).call("binding_status", arr(target));
    return v.is_null() ? std::nullopt : std::optional(status_of(v));
}
std::optional<List> list_of(Ui& ui, const std::string& key) {
    const Element e = ui.find(key);
    return e && e.call("is_list").is_true() ? std::optional(List{e}) : std::nullopt;
}
void sync_lists(Ui& ui) { ui.call("lists_sync"); }

bool is_dirty(Ui& ui) { return !texts(ui.call("dirty_roots")).empty(); }
Strings apply_edits(Ui& ui, const std::string& element) {
    const Value calls = ui.call("apply_all_edits", arr(element, "HOST"));
    Strings out;
    for (const Value& c : items_of(calls)) out.push_back(text(item(c, 1)));
    return out;
}
void revert_edits(Ui& ui) { ui.call("revert_edits"); }
int watch_count(Ui& ui) { return whole(item(ui.call("watch_count"), 0)); }
int local_listener_count(Ui& ui) { return whole(item(ui.call("watch_count"), 1)); }
std::shared_ptr<const Invocation> invoke(Ui& ui, const std::string& action, const Value& args, const std::string& element, const std::string& origin) {
    const Value c = ui.call("invoke", arr(action, args.is_null() ? Value(Object()) : args, element, origin));
    if (c.field("error") != nullptr) throw std::invalid_argument(text(get(c, "error")) + ": " + text(get(c, "message")));
    const auto made = std::make_shared<Invocation>(Invocation{text(item(c, 1)), item(c, 2), text(item(c, 3))});
    if (made->state == "PENDING") ui.running().invocations[number(item(c, 0))] = made;
    return made;
}

std::vector<Element> List::rows() const {
    // Rows are children of the view, in the order the list says.
    std::vector<Element> out;
    const std::vector<Element> children = view.children();
    const Value rows = get(view.call("list"), "rows");
    for (const Value& h : items_of(rows)) for (const Element& c : children) if (Value(c.handle()) == h) out.push_back(c);
    return out;
}
Array List::items() const { return items_of(get(view.call("list"), "items")); }
bool List::is_virtualized() const { return get(view.call("list"), "virtualized").is_true(); }
int List::columns() const { return whole(get(view.call("list"), "columns")); }
int List::first_visible_index() const { return whole(get(view.call("list"), "first")); }
Value List::selected_item() const { return get(view.call("list"), "selected"); }
void List::select(int index) const { view.call("list_select", arr(index)); }
BindingStatus List::status() const { return status_of(get(view.call("list"), "status")); }

// --- Scripts -------------------------------------------------------------------------------------------------------------------------------

ScriptRig::ScriptRig(const Doc& document, const Context& context, Host* host, const ScriptOptions& o, const Services& services) : ui(laid(document, context, 400, 300)) {
    ui.running().services = services;
    ui.running().graph_debug = o.graph_debug;
    ui.call("scripts_load", arr(o.memory_limit, o.deadline_ms, o.instruction_budget, o.graph_debug, o.random_hash_seed));
    if (host != nullptr) host->bind(ui);
    ui.call("scripts_open");
    layout();
}
ScriptRig::~ScriptRig() { close(); }
void ScriptRig::layout() {
    ui.update();
    ui.sync();
    ui.update();
    ui.call("scripts_settle");
    ui.update();
}
void ScriptRig::frame(double seconds) {
    ui.tick(seconds);
    ui.frame(seconds);
    layout();
}
void ScriptRig::reload(const Doc& document) {
    ui.reload(document);
    ui.call("scripts_reload");
    layout();
}
void ScriptRig::click(const std::string& key) {
    const float x = el(key).center_x(), y = el(key).center_y();
    ui.pointer_down(x, y);
    ui.pointer_up(x, y);
    layout();
}
Array ScriptRig::canvas(const std::string& key) { return items_of(item(el(key).call("canvas"), 0)); }
std::vector<ConsoleEntry> ScriptRig::console() {
    const Value all = ui.call("script_console");
    std::vector<ConsoleEntry> out;
    for (const Value& e : items_of(all)) out.push_back({number(item(e, 0)), doc_rig::text(item(e, 1)), doc_rig::text(item(e, 2)), doc_rig::text(item(e, 3))});
    return out;
}
Strings ScriptRig::log() {
    Strings out;
    for (const ConsoleEntry& e : console()) out.push_back(e.message);
    return out;
}
std::vector<ScriptDiagnostic> ScriptRig::diagnostics() {
    const Value all = ui.call("script_diagnostics");
    std::vector<ScriptDiagnostic> out;
    for (const Value& d : items_of(all)) {
        out.push_back({doc_rig::text(item(d, 0)), doc_rig::text(item(d, 1)), doc_rig::text(item(d, 2)), whole(item(d, 3)), doc_rig::text(item(d, 4)), doc_rig::text(item(d, 5)),
                       doc_rig::text(item(d, 6))});
    }
    return out;
}
Strings ScriptRig::codes() {
    Strings out;
    for (const ScriptDiagnostic& d : diagnostics()) out.push_back(d.code);
    return out;
}
Value ScriptRig::about(const std::string& field) { return get(ui.call("scripts"), field); }
void ScriptRig::close() {
    if (ui.is_closed()) return;
    ui.call("scripts_close");
    ui.screen_closed();
    ui.close();
}

// --- Graphs --------------------------------------------------------------------------------------------------------------------------------

GraphBody& GraphBody::add(const std::string& id, const std::string& kind, const Object& pairs) {
    Object props, inputs;
    for (const auto& [name, value] : pairs) {
        if (name.starts_with('=')) inputs.emplace_back(name.substr(1), value);
        else props.emplace_back(name, value);
    }
    nodes_.push_back(obj("id", id, "kind", kind, "x", x_, "inputs", inputs, "props", props));
    x_ += 200;
    return *this;
}
GraphBody& GraphBody::link(const std::string& from, const std::string& to) {
    const std::size_t f = from.find('.'), t = to.find('.');
    edges_.push_back(obj("fromNode", from.substr(0, f), "fromPort", from.substr(f + 1), "toNode", to.substr(0, t), "toPort", to.substr(t + 1)));
    return *this;
}
GraphBody& GraphBody::in(const std::string& name, const std::string& type) { return inputs_.push_back(obj("name", name, "type", type)), *this; }
GraphBody& GraphBody::out(const std::string& name, const std::string& type) { return outputs_.push_back(obj("name", name, "type", type)), *this; }
GraphBuilder& GraphBuilder::var(const std::string& name, const std::string& type, const Value& default_value) {
    variables_.push_back(param(name, type, default_value).value);
    return *this;
}
GraphBuilder& GraphBuilder::version(int kind_version) {
    Object node = fields_of(main_.nodes_.back());
    put(node, "kindVersion", kind_version);
    main_.nodes_.back() = std::move(node);
    return *this;
}
GraphBuilder& GraphBuilder::function(const std::string& id, const std::function<void(GraphBody&)>& body) {
    GraphBody b;
    body(b);
    functions_.push_back(obj("id", id, "inputs", b.inputs_, "outputs", b.outputs_, "nodes", b.nodes_, "edges", b.edges_));
    return *this;
}
Value GraphBuilder::build() const { return obj("id", id_, "variables", variables_, "nodes", main_.nodes_, "edges", main_.edges_, "functions", functions_); }
Array graph_params(const Strings& name_type) {
    Array out;
    for (std::size_t i = 0; i + 1 < name_type.size(); i += 2) out.push_back(obj("name", name_type[i], "type", name_type[i + 1]));
    return out;
}

std::string show(const GraphRemark& r) { return r.severity + " " + r.code + " function '" + r.function + "' node '" + r.node + "' port '" + r.port + "': " + r.message; }
std::vector<GraphRemark> validate_graph(const Value& graph, const Doc& document, const Context& context) {
    return graph_remarks(mua("graph_validate", arr(graph_scene(document, context), graph)));
}
CompiledGraph compile_graph(const Value& graph, const Doc& document, const Context& context, bool debug) {
    const Value c = mua("graph_compile", arr(graph_scene(document, context), graph, debug));
    return {text(get(c, "lua")), graph_remarks(get(c, "diagnostics")), text(get(c, "sourceSha256"))};
}

// --- Pictures ------------------------------------------------------------------------------------------------------------------------------

namespace {
Context with_native_text(Context c) {
    c.native_text = true;
    return c;
}
double address(const void* object) { return static_cast<double>(reinterpret_cast<std::uintptr_t>(object)); }
double font(const std::string& path) {  // kept for the whole run, as a host does
    static std::map<std::string, mp_object*> all;
    mp_object*& face = all[path];
    if (face == nullptr) {
        const std::string bytes = resource(path);
        face = mp_typeface_from_data(reinterpret_cast<const std::uint8_t*>(bytes.data()), std::ssize(bytes));
        if (face == nullptr) throw std::runtime_error(mp_last_error());
    }
    return address(face);
}
}  // namespace

Context& Context::with_image(const std::string& reference, int width, int height, const std::function<std::uint32_t(int, int)>& pixel, const Value& regions) {
    std::vector<std::uint8_t> rgba;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const std::uint32_t argb = pixel(x, y);
            for (const int shift : {16, 8, 0, 24}) rgba.push_back(static_cast<std::uint8_t>(argb >> shift));
        }
    }
    mp_object* const image = mp_image_from_pixels(rgba.data(), width, height, width * 4, MP_RGBA_UNPREMUL);
    if (image == nullptr) throw std::runtime_error(mp_last_error());
    kept.emplace_back(image, [](void* o) { mp_object_destroy(static_cast<mp_object*>(o)); });
    const Value whole_picture = obj("normal", obj("name", "", "x", 0, "y", 0, "w", width, "h", height));
    images[reference] = obj("texture", address(image), "regions", regions.is_null() ? whole_picture : regions);
    return *this;
}
Context& Context::with_font(const std::string& reference, const std::string& resource_path) { return fonts[reference] = font(resource_path), *this; }
void Drawing::fill(const Rect& where, std::uint32_t argb) const {
    mp_paint paint{};
    paint.argb = argb;
    paint.alpha = static_cast<float>(argb >> 24) / 255;
    if (surface != nullptr) mp_draw_rect(surface, where.x, where.y, where.right(), where.bottom(), &paint);
}

Raster::Raster(const Doc& document, const Context& context, int w, int h) : width(w), height(h), ui(document, with_native_text(context)), surface_(mp_raster_create(w, h)) {
    ui.call("house_typeface", arr(font("fonts/Minecraft.ttf")));
}
Raster::~Raster() { mp_surface_destroy(surface_); }
void Raster::layout(float scale) {
    Running& r = ui.running();
    const float all[] = {static_cast<float>(width), static_cast<float>(height), scale, 1};
    std::ranges::copy(all, r.viewport);
    r.frame_call([](Running& me) { return mui_layout(me.ui, me.viewport[0], me.viewport[1], me.viewport[2], me.viewport[3]); });
}
void Raster::prepare() { ui.running().frame_call([](Running& me) { return mui_prepare(me.ui); }); }
void Raster::paint() {
    mp_surface_clear(surface_, 0xFF000000);
    ui.running().surface = surface_;
    ui.running().frame_call([](Running& me) { return mui_paint(me.ui, me.surface, 1); });
    ui.running().surface = nullptr;
}
Raster& Raster::render(float scale) {
    layout(scale);
    paint();
    return *this;
}
std::uint32_t Raster::color(int x, int y) const { return mp_surface_color_at(surface_, x, y); }
std::vector<std::uint32_t> Raster::pixels() const {
    std::vector<std::uint32_t> out;
    out.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; y++) for (int x = 0; x < width; x++) out.push_back(color(x, y));
    return out;
}

}  // namespace doc_rig

int main(int argc, char** argv) { return doc_rig::run_all({argv + 1, argv + argc}); }
