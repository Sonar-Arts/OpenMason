// Behaviour graphs against a recording of the last Java version (fixtures/ui_author/graph): what it found wrong with
// samples, random and broken graphs, the Lua it wrote for the others, and a few thousand edits. Most of it goes through
// the operations, as a caller's questions do.
#include "entries.hpp"
#include "graph_lua.hpp"
#include "json.hpp"
#include "ops.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>

using namespace mason::ui;
using namespace mason::ui::author;

namespace {
int failures = 0;

void same(const std::string& what, const Value& expected, const Value& actual) {
    if (expected == actual || ++failures > 12) return;
    const auto shown = [](const Value& v) { return v.string() != nullptr ? *v.string() : write_json(v); };
    const std::string java = shown(expected), native = shown(actual);
    std::size_t at = 0;  // where they part
    while (at < java.size() && at < native.size() && java[at] == native[at]) at++;
    const std::size_t from = at < 120 ? 0 : at - 120;
    std::fprintf(stderr, "FAIL %s, at %zu\n  java   %s\n  native %s\n", what.c_str(), at, java.substr(from, 400).c_str(), native.substr(from, 400).c_str());
}

const Value& field(const Value& v, std::string_view key) {
    static const Value kNone;
    const Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}
const Array& items(const Value& v) {
    static const Array kNone;
    return v.array() == nullptr ? kNone : *v.array();
}
const std::string& text(const Value& v, std::string_view key) { return *v.field(key)->string(); }

Value list(std::initializer_list<Value> values) {
    Array out;
    for (const Value& v : values) out.push_back(v);
    return out;
}

Value load(const Entries& recording, std::string_view name) {
    const Bytes* part = recording.find(name);
    if (part == nullptr) throw std::runtime_error("no " + std::string(name) + " in the recording");
    std::size_t at = 0;
    return decode({reinterpret_cast<const uint8_t*>(part->text().data()), part->size()}, at, kDocumentDepth);
}

// The recording has long answers whole for the first graphs and by their SHA-256 for the others.
void same_brief(const std::string& what, const Value& expected, const Value& actual) {
    if (expected == actual) return;
    std::vector<uint8_t> bytes;
    encode(actual, bytes);
    if (expected != Value(Bytes(std::string(bytes.begin(), bytes.end())).sha256())) same(what, expected, actual);
}

class Replay {
public:
    explicit Replay(const Entries& recording) : recording_(recording) {
        add_graph_ops(ops_);
        add_graph_edit_ops(ops_);
    }

    void texts() {
        const Value t = load(recording_, "text.bin");
        same("node kinds", field(t, "kinds"), call("graph_kinds", {}));
        same("what links to what", field(t, "assign"), call("graph_assign", {}));
        const double inf = std::numeric_limits<double>::infinity();  // arithmetic, as a name could be anything
        for (const auto& [n, lua] : {std::pair{inf, "(1/0)"}, {-inf, "(-1/0)"}, {std::numeric_limits<double>::quiet_NaN(), "(0/0)"}}) same("no finite number", lua, lua_literal(n));
        for (const char* what : {"numbers", "strings"}) for (const Value& row : items(field(t, what))) same(what, items(row)[1], lua_literal(items(row)[0]));
        for (const Value& row : items(field(t, "signatures"))) same("signatures of " + *items(row)[1].string(), items(row)[2], call("lua_signatures", {items(row)[0], items(row)[1]}));
    }

    void scenes() {
        const Value all = load(recording_, "scenes.bin");
        for (const Value& s : items(all)) {
            const std::string name = text(s, "name");
            scenes_.push_back(Object{{"document", field(s, "document")}, {"components", field(s, "components")}, {"scripts", field(s, "scripts")}});
            const Value env = call("graph_environment", {scenes_.back()});
            same(name + ": elements", field(s, "elements"), field(env, "elements"));
            same(name + ": functions", field(s, "functions"), field(env, "luaFunctions"));
            same(name + ": modules", field(s, "modules"), field(env, "modules"));
            try {
                same(name + ": derived Lua", field(s, "derived"), call("graph_derived", {scenes_.back()}));
            } catch (const FormatError& e) {
                same(name + ": why it is not exported", field(s, "refused"), value_of(e.findings));
            }
        }
    }

    void graphs() {
        std::size_t n = 0;
        const Value all = load(recording_, "graphs.bin");
        for (const Value& g : items(all)) {
            const std::string what = "graph " + std::to_string(n++) + ": ";
            const Value &scene = scene_of(g), &graph = field(g, "graph");
            same(what + "diagnostics", field(g, "diagnostics"), call("graph_validate", {scene, graph}));
            const Value release = call("graph_compile", {scene, graph, false}), debug = call("graph_compile", {scene, graph, true});
            const Value& lua = field(release, "lua");
            same_brief(what + "diagnostics, errors first", field(g, "sorted"), field(release, "diagnostics"));
            same_brief(what + "Lua", field(g, "lua"), lua);
            same_brief(what + "debug Lua", field(g, "debug"), field(debug, "lua"));
            same(what + "source", field(g, "sha"), call("graph_source_sha256", {graph}));
            same(what + "inputs", field(g, "inputs"), call("graph_inputs_sha256", {scene, graph}));
            if (!lua.is_null()) {
                same(what + "recorded inputs", field(g, "inputs"), call("graph_recorded_inputs", {lua}));
                same_brief(what + "script", field(g, "script"), call("graph_script", {release}));
                same_brief(what + "lines", field(g, "map"), owners(field(release, "sourceMap")));
            }
            same_brief(what + "ports", field(g, "ports"), ports(scene, graph));
        }
    }

    void edits() {
        std::size_t n = 0;
        const Value all = load(recording_, "sessions.bin");
        for (const Value& session : items(all)) {
            Value graph = field(session, "graph"), layout;
            const std::string of = "session " + std::to_string(n++) + ", step ";
            const auto needs_ports = [](std::string_view op) { return op == "arrange" || op == "connect" || op == "palette" || op == "options"; };
            std::size_t i = 0;
            for (const Value& step : items(field(session, "steps"))) {
                const std::string what = of + std::to_string(i++) + ", " + text(step, "op") + ": ";
                Value done;
                try {
                    done = call("graph_edit", {field(step, "op"), field(step, "args"), graph, needs_ports(text(step, "op")) ? scene_of(session) : Value(), layout});
                } catch (const std::invalid_argument& e) {
                    same(what + "refusal", field(step, "error"), e.what());
                    continue;
                }
                const Value& answer = field(done, "answer");
                same(what + "answer", field(step, "answer"), answer.array() != nullptr && answer.array()->empty() ? Value() : answer);
                const Value before = call("graph_source_sha256", {graph});
                if (!field(done, "label").is_null()) graph = field(done, "graph");
                const Value now = call("graph_source_sha256", {graph}), &expected = field(step, "sha");
                same(what + "graph", expected.is_null() ? before : expected, now);
                if (!expected.is_null()) same(what + "label", field(step, "label"), field(done, "label"));
                if (field(done, "annotated").is_true()) layout = field(done, "layout");
                if (const Value* l = step.field("layout")) same(what + "layout", *l, layout.is_null() ? Value("") : layout);
            }
            same(of + "end", call("graph_source_sha256", {field(session, "end")}), call("graph_source_sha256", {graph}));
        }
    }

private:
    Value call(std::string_view op, std::initializer_list<Value> args) const {
        const Value values = list(args);
        return ops_.find(op)->second(Args{values, {}});
    }
    const Value& scene_of(const Value& v) const { return scenes_.at(static_cast<std::size_t>(*v.field("scene")->number())); }

    // {body: [[node, ports]]}
    Value ports(const Value& scene, const Value& graph) const {
        Object out;
        const auto body = [&](const std::string& id, const Value& of) {
            Array rows;
            const Value all = call("graph_ports", {scene, graph, id, field(of, "nodes")});
            if (all.object() != nullptr) for (const auto& [node, p] : *all.object()) rows.push_back(list({node, p}));
            out.emplace_back(id, std::move(rows));
        };
        body("", graph);
        for (const Value& f : items(field(graph, "functions"))) body(text(f, "id"), f);
        return out;
    }

    // [line, function, node, kind] where the owner of the lines changes.
    static Value owners(const Value& map) {
        Array out;
        std::string last = "?";
        for (std::size_t i = 0; i < items(field(map, "lines")).size(); i++) {
            const Array& l = items(items(field(map, "lines"))[i]);
            const std::string owner = *l[0].string() + "/" + *l[1].string() + " " + *l[2].string();
            if (owner != last) out.push_back(list({static_cast<int>(i) + 1, l[0], l[1], l[2]}));
            last = owner;
        }
        return out;
    }

    const Entries& recording_;
    Ops ops_;
    std::vector<Value> scenes_;
};

// Where a problem is in the graph's file; as near as possible when it is not there.
void pointers() {
    Graph g;
    g.nodes.push_back({"a", "ui:log", 1, 0, 0, {}, {}});
    g.nodes.push_back({"b", "ui:log", 1, 0, 0, {}, {}});
    g.functions.push_back({"f", {}, {}, {}, {}});
    g.functions.push_back({"g", {}, {}, g.nodes, {}});
    const auto at = [&](const char* function, const char* node) { return Value(pointer(g, {.function = function, .node = node, .port = "x", .message = "m"})); };
    same("pointer to the graph", "", at("", ""));
    same("pointer to a node", "/nodes/1", at("", "b"));
    same("pointer to no node", "", at("", "gone"));
    same("pointer to a function", "/functions/1", at("g", ""));
    same("pointer to a node in a function", "/functions/1/nodes/0", at("g", "a"));
    same("pointer to no node in a function", "/functions/1", at("g", "gone"));
    same("pointer to no function", "", at("gone", "a"));
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::ifstream in(argc > 1 ? argv[1] : UI_AUTHOR_FIXTURES "/graph/recording.zip", std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(in), {}};
        Findings findings;
        const Entries recording = read_zip(bytes, {}, findings, "the recording");
        Replay replay(recording);
        pointers();
        replay.texts();
        replay.scenes();
        replay.graphs();
        replay.edits();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
    if (failures > 0) std::fprintf(stderr, "%d differences\n", failures);
    return failures == 0 ? 0 : 1;
}
