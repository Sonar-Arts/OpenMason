// Hosts as data, references and the script check against what the Java classes did before them (OpenMason #201):
// fixtures/ui_author/checks/java_checks.zip, one JSON object per line; long answers as FNV-1a hashes. A file that changed
// since is left out and counted. Then what a recording cannot show.
#include "contracts.hpp"
#include "entries.hpp"
#include "json.hpp"
#include "omui.hpp"
#include "references.hpp"
#include "script_check.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

extern const unsigned char mason_ui_prelude[];
extern const unsigned long mason_ui_prelude_size;

using namespace mason::ui;
using namespace mason::ui::author;
namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

void same(const std::string& what, const std::string& mine, const std::string& java, const std::string& shown = {}) {
    if (mine == java) return;
    if (++failures <= 20) std::fprintf(stderr, "DIFFERS %s\n  native: %s\n  java:   %s\n%s\n", what.substr(0, 1500).c_str(), mine.c_str(), java.c_str(), shown.substr(0, 3000).c_str());
}

std::string hash(std::string_view s) {
    uint64_t h = 0xcbf29ce484222325U;
    for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3U;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}

std::string file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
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
std::string text(const Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
int number(const Value& v) { return v.number() == nullptr ? 0 : static_cast<int>(*v.number()); }
std::vector<std::string> texts(const Value& v) {
    std::vector<std::string> out;
    for (const Value& s : items(v)) out.push_back(text(s));
    return out;
}
std::string joined(const std::vector<std::string>& all, const char* separator) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : separator) + s;
    return out;
}

// --- Hosts ------------------------------------------------------------------------------------------------

std::vector<HostRequirement> hosts(const Value& pairs) {
    std::vector<HostRequirement> out;
    for (const Value& p : items(pairs)) out.push_back({text(items(p)[0]), number(items(p)[1]), items(p).size() > 2});
    return out;
}

std::string summary(const Fixture& f) {
    std::string out;
    for (const Fixture::Root& r : f.roots) {
        out += r.name + "|" + r.contract + " v" + std::to_string(r.version) + "|" + r.type.describe() + "|" + write_json(r.value) + "|" + r.commit + (r.collection ? "|list\n" : "|\n");
    }
    for (const Fixture::Action& a : f.actions) {
        static constexpr const char* kPolicies[] = {"REJECT_WHILE_PENDING", "CANCEL_PREVIOUS", "PARALLEL"};
        out += a.spec.id + "|" + a.spec.contract + " v" + std::to_string(a.version) + "|" + a.spec.params.describe() + "|" + a.spec.result.describe() + "|"
            + kPolicies[static_cast<std::size_t>(a.spec.reentrancy)] + "|" + (a.spec.cancellable ? "true" : "false") + "|"
            + (!a.commits.empty() ? "commits " + a.commits : a.error ? "fails " + *a.error : a.pending ? "pending" : "answers " + write_json(a.result.value_or(Value()))) + "\n";
    }
    return out;
}

void check_fixture(const Value& fixture, const Requirements& need, const Host& host, const Value& java, const std::string& what) {
    Findings d;
    const Fixture f = read_fixture(fixture, need, "fixture.json", d);
    if (get(java, "error").string() != nullptr) {
        std::string first = d.list.empty() ? "none" : d.list[0].message;
        if (!d.list.empty() && d.list[0].code == "UNKNOWN_ENUM") first = "enum";  // Java named its own class here
        same("error of " + what, first, text(get(java, "error")));
        return;
    }
    CHECK(d.list.empty());
    same("fixture " + what, hash(summary(f)), text(get(java, "out")), summary(f));
    const std::vector<std::string> drift = compatibility(f, host);
    same("compatibility of " + what, drift.empty() ? "" : hash(joined(drift, "\n")), text(get(java, "compat")), joined(drift, "\n"));
}

// [path, value] sets a member, [path] removes it.
Value edited(const Value& v, const std::vector<std::string>& path, std::size_t at, const Value* to) {
    const bool last = at + 1 == path.size();
    if (v.array() != nullptr) {
        Array out = *v.array();
        const auto i = static_cast<std::size_t>(std::stoi(path[at]));
        if (last && to == nullptr) out.erase(out.begin() + static_cast<std::ptrdiff_t>(i));
        else out[i] = last ? *to : edited(out[i], path, at + 1, to);
        return out;
    }
    ValueMap out;
    for (const Field& f : *v.object()) out.insert(f);
    if (last && to == nullptr) out.erase(path[at]);
    else out.insert_or_assign(path[at], last ? *to : edited(out.find(path[at])->second, path, at + 1, to));
    return value_of(out);
}

// --- Scripts ----------------------------------------------------------------------------------------------

std::string shown(const std::vector<ScriptDiagnostic>& all) {
    static constexpr const char* kSeverities[] = {"ERROR ", "WARNING ", "INFO "};
    std::string out;
    for (const ScriptDiagnostic& d : all) out += kSeverities[static_cast<std::size_t>(d.severity)] + std::string(name(d.code)) + " " + d.chunk + ":" + std::to_string(d.line) + " " + d.message + "\n";
    return out;
}

struct Shift {  // the generator's random numbers
    uint64_t x;
    explicit Shift(uint64_t seed) : x(seed * 0x9E3779B97F4A7C15U + 1) {}
    std::size_t next(std::size_t n) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        return static_cast<std::size_t>(x % n);
    }
};

// The seeded damage the generator did to a script.
std::string mutated(std::string s, uint64_t seed) {
    static const std::string kTokens[] = {"ui.", "ui.qq(", "ui.setstate(", ":on('clik'", ":on(\"Pointer_Down\"", ":on( 'x\"", "function onOpen(", "function M.on_Input (", "function a:UPDATE(", "--", "--[[", "]]",
        "[==[", "]==]", "\"", "'", "\\", "\n", " ", "_", ".", ":", "x", "function ", "\t", "ui.TWEEN", "(", "\x1b"};
    const auto boundary = [&](std::size_t at) {
        while (at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) at++;
        return std::min(at, s.size());
    };
    Shift random(seed);
    for (std::size_t k = 1 + random.next(4); k > 0; k--) {
        const std::size_t from = boundary(random.next(s.size() + 1)), to = boundary(from + random.next(12)), op = random.next(3);
        if (op == 0) s.insert(from, kTokens[random.next(std::size(kTokens))]);
        else if (op == 1) s.erase(from, to - from);
        else s.insert(boundary(random.next(s.size() + 1)), s.substr(from, to - from));
    }
    return s;
}

int scripts = 0;
void check_mutants(const std::string& source, const std::string& chunk, const std::string& java, const std::string& what) {
    for (std::size_t i = 0; i * 8 < java.size(); i++, scripts++) {
        const std::string mine = shown(check_script(mutated(source, i + 1), chunk));
        same(what + " mutant " + std::to_string(i + 1), hash(mine).substr(0, 8), java.substr(i * 8, 8), mine);
    }
}

// --- Documents --------------------------------------------------------------------------------------------

std::string renamed(const Archive& a, const std::string& node, const std::string& name) {
    const RenameImpact r = rename_impact(a, node, name);
    std::string out = r.old_name + "|" + joined(r.rules, ",") + "|" + joined(r.script_mentions, ",");
    if (r.old_name.empty()) return "|\n";
    for (const auto& [id, sheet] : r.sheets) {
        out += "|" + id;
        for (const Rule& rule : sheet.rules) out += "{" + rule.selector + "}";
    }
    return out + "\n";
}

void check_document(const std::string& bytes, const Value& java, const std::string& what) {
    const Archive a = read_omui(std::string_view(bytes)).archive;
    std::string refs, names;
    for (const Reference& r : references(a)) refs += std::string(name(r.kind)) + "|" + r.where + "|" + r.target + "\n";
    same("references of " + what, hash(refs), text(get(java, "references")), refs);
    each_node(*a.document.root, [&](const Node& n) { names += renamed(a, n.id, "renamed"); });
    same("renames in " + what, hash(names), text(get(java, "renames")), names);
    for (const Value& s : items(get(java, "scripts"))) {
        const std::string id = text(items(s)[0]), source = a.scripts.find(id)->second, mine = shown(check_script(source, id + ".lua"));
        same("script " + id + " of " + what, hash(mine), text(items(s)[1]), mine);
        check_mutants(source, id + ".lua", text(items(s)[2]), what + " " + id);
    }
    for (const Value& p : items(get(java, "patches"))) {  // [node, new name, selectors, script, result]
        Archive patched = a;
        Sheet sheet;
        sheet.id = "patch";
        for (const std::string& s : texts(items(p)[2])) sheet.rules.push_back({s, {}, {}});
        patched.styles.insert_or_assign("patch", std::move(sheet));
        patched.scripts.insert_or_assign("patch", text(items(p)[3]));
        const std::string mine = renamed(patched, text(items(p)[0]), text(items(p)[1]));
        same("patched rename in " + what + " " + write_json(p), hash(mine), text(items(p)[4]), mine);
    }
}

// The folder with Stonebreak's own files, when there is a checkout beside this one.
fs::path game_files() {
    if (const char* set = std::getenv("STONEBREAK_UI")) return set;
    const fs::path beside = fs::path(GAME_DOCUMENTS) / "../../../../..";
    for (const char* name : {"Stonebreak", "SB - Project - IntelliJ"}) {
        if (const fs::path p = beside / name / "stonebreak-game/src/main/resources/ui"; fs::exists(p)) return p;
    }
    return {};
}

// --- The recording ----------------------------------------------------------------------------------------

void replay() {
    Findings d;
    const Entries zip = read_zip(file(fs::path(UI_AUTHOR_FIXTURES) / "checks/java_checks.zip"), {}, d, "recording");
    CHECK(!d.has_errors() && zip.size() == 1);
    if (failures > 0) return;
    std::istringstream lines{std::string((*zip.begin()).second.text())};
    const fs::path game = game_files();
    std::map<std::string, int> count;
    std::map<std::string, std::pair<std::string, Value>> bases;  // big fixtures: hash and content
    Host host;
    for (std::string line; std::getline(lines, line);) {
        const auto parsed = parse_json(line, "recording", d);
        CHECK(parsed.has_value());
        if (!parsed) return;
        const Value& c = *parsed;
        const std::string op = text(get(c, "op")), name = text(get(c, "file"));
        count[op]++;
        if (op == "api") {
            CHECK(number(get(c, "version")) == kUiApi && static_cast<std::size_t>(number(get(c, "count"))) == script_api().size());
            std::string rows;
            for (const ApiMember& m : script_api()) rows.append(m.owner).append("|").append(m.name).append("|").append(m.params).append("|").append(m.returns).append("|").append(m.doc).append(m.field ? "|true\n" : "|false\n");
            same("the ui API", hash(rows), text(get(c, "out")));
        } else if (op == "aliases") {  // the game's
            std::map<std::string, std::string, std::less<>> aliases;
            for (const Field& f : *get(c, "in").object()) aliases.emplace(f.first, text(f.second));
            set_widget_aliases(std::move(aliases));
        } else if (op == "host") {
            RecordReader r(&get(c, "in"), "host.json", &d);
            host = read_host(r);
            CHECK(d.list.empty());
        } else if (op == "fixture") {
            Requirements need;
            need.host_apis = hosts(get(c, "need"));
            check_fixture(get(c, "in"), need, host, c, line);
        } else if (op == "game") {
            if (!bases.contains(name)) {
                const std::string bytes = file((name == "repo" ? fs::path(GAME_DOCUMENTS) : game) / "fixtures/game-host.fixture.json");
                bases[name] = {hash(bytes), parse_json(bytes, name, d).value_or(Value())};
            }
            const auto& [input, base] = bases[name];
            if (input != text(get(c, "input"))) {
                count["left out: game"]++;
                continue;
            }
            Value fixture = base;
            for (const Value& e : items(get(c, "edits"))) fixture = edited(fixture, texts(items(e)[0]), 0, items(e).size() == 1 ? nullptr : &items(e)[1]);
            Requirements need;
            for (const auto& [id, version] : host.host_apis) need.host_apis.push_back({id, version});
            check_fixture(fixture, need, host, c, line);
        } else if (op == "profile") {
            const Array& n = items(get(c, "need"));
            RecordReader r(&get(c, "host"), "host.json", &d);
            std::string mine;
            static constexpr const char* kSeverities[] = {"ERROR ", "WARNING ", "INFO "};
            for (const Finding& f : check_host({number(n[0]), text(n[1]), texts(n[2]), hosts(n[3]), hosts(n[4])}, read_profile(r)).list) {
                mine += kSeverities[static_cast<std::size_t>(f.severity)] + f.code + " " + f.entry + (f.pointer.empty() ? "" : "#" + f.pointer) + ": " + f.message + "\n";
            }
            same("profile " + line, hash(mine), text(get(c, "out")), mine);
        } else if (op == "selector") {
            std::string mine;
            try {
                for (const Selector& s : parse_selectors(text(get(c, "in")), {"mine"})) {
                    for (const Selector::Compound& p : s.compounds) mine += (p.type.empty() ? "*" : p.type) + bracketed(p.names) + bracketed(p.classes) + bracketed(p.states) + (p.child ? ">" : " ");
                    mine += std::to_string(s.specificity) + ";";
                }
            } catch (const std::invalid_argument& e) {
                mine = e.what();
            }
            same("selector " + line, hash(mine), text(get(c, "out")), mine);
        } else if (op == "script") {
            const std::string source = file(fs::path(UI_DOCUMENTS) / name), mine = shown(check_script(source, "x.lua"));
            same("script " + name, hash(mine), text(get(c, "out")), mine);
            check_mutants(source, "x.lua", text(get(c, "mutants")), name);
        } else if (op == "chunk") {
            const std::string mine = shown(check_script(text(get(c, "in")), text(get(c, "chunk"))));
            same("chunk " + line, hash(mine), text(get(c, "out")), mine);
        } else if (op == "document") {
            const std::string where = text(get(c, "where"));
            const std::string bytes = file((where == "tests" ? fs::path(UI_DOCUMENTS) : where == "fixtures" ? fs::path(GAME_DOCUMENTS) : game) / name);
            if (hash(bytes) == text(get(c, "input"))) check_document(bytes, c, name);
            else count["left out: document"]++;
        } else {
            CHECK(!"an operation this test knows");
        }
    }
    for (const auto& [op, n] : count) std::printf("%-20s %d\n", op.c_str(), n);
    std::printf("%-20s %d\n", "mutated scripts", scripts);
}

// --- Beyond the recording ----------------------------------------------------------------------------------

// The prelude defines the functions the table lists, and no others.
void check_prelude() {
    const std::string prelude(reinterpret_cast<const char*>(mason_ui_prelude), mason_ui_prelude_size);
    const auto defined = [&](const std::string& before, std::string_view behind) {
        std::set<std::string> out;
        for (std::size_t at = prelude.find(before); at != std::string::npos; at = prelude.find(before, at + 1)) {
            const std::size_t from = at + before.size(), end = prelude.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_", from);
            if (end > from && std::string_view(prelude).substr(end).starts_with(behind)) out.insert(prelude.substr(from, end - from));
        }
        return out;
    };
    const auto listed = [](std::string_view owner) {
        std::set<std::string> out;
        for (const ApiMember& m : script_api()) if (m.owner == owner && !m.field) out.insert(std::string(m.name));
        return out;
    };
    CHECK(listed("ui").size() > 30);
    CHECK(defined("function ui.", "(") == listed("ui"));
    CHECK(defined("function Element:", "(") == listed("ui.Element"));
    CHECK(defined("function Canvas:", "(") == listed("ui.Canvas"));
    CHECK(defined("function Handle:", "(") == listed("ui.Handle"));
    CHECK(defined("\n    ", " = function(e)") == listed("ui.Event"));
}

Value json(std::string_view text) {
    Findings d;
    const auto v = parse_json(text, "test", d);
    CHECK(v.has_value());
    return v.value_or(Value());
}

void check_every_problem() {
    // Java stopped at the first; all are named, where they are, and the rest can be used.
    Findings d;
    const Fixture f = read_fixture(json(R"({"contracts": {"a": "plain"}, "a": 1, "b": 2, "data": {"no-id": 1}, "collections": {"b": {}, "c": {"items": [{}]}}, "actions": {"x": {}, "t:ok": {"reentrancy": "never"}, "t:fine": {}}})"), {}, "f.json", d);
    std::vector<std::string> at;
    for (const Finding& x : d.list) at.push_back(x.code + " " + x.entry + x.pointer);
    CHECK((at == std::vector<std::string>{"INVALID_ID f.json/data/no-id", "INVALID_ID f.json/contracts/a", "DUPLICATE_ID f.json/collections/b", "INVALID_VALUE f.json/collections/c/items",
        "UNKNOWN_ENUM f.json/actions/t:ok/reentrancy", "INVALID_ID f.json/actions/x"}));
    CHECK(f.roots.size() == 1 && f.roots[0].name == "b" && f.actions.size() == 1 && f.actions[0].spec.id == "t:fine");

    Findings h;
    const Value host = json(R"({"uiApi": 1, "layoutSemantics": ["flex-1"], "hostApis": {"t:a": 0}, "providers": 3, "roots": {"r": {"contract": "t:a", "type": "odd"}, "s-t": {"type": {"fields": {}}}}, "actions": {"t:go": {"contract": "t:a", "params": {"fields": {}}, "result": "any", "reentrancy": "maybe"}}})");
    RecordReader r(&host, "host.json", &h);
    read_host(r);
    at.clear();
    for (const Finding& x : h.list) at.push_back(x.code + " " + x.pointer);
    CHECK((at == std::vector<std::string>{"INVALID_VALUE /hostApis/t:a", "WRONG_TYPE /providers", "INVALID_VALUE /roots/r/type", "INVALID_ID /roots/s-t", "MISSING_FIELD /roots/s-t/contract", "UNKNOWN_ENUM /actions/t:go/reentrancy"}));
}

void check_unresolved() {
    const Archive a = read_omui(file(fs::path(UI_DOCUMENTS) / "omui/pause_menu.omui")).archive;
    CHECK(unresolved(a, [](const std::string&) { return true; }).empty());
    const auto missing = unresolved(a, [](const std::string& key) { return key != "panel"; });
    CHECK(!missing.empty());
    CHECK(!missing.empty() && missing[0].code == "OVERRIDE_TARGET_MISSING" && missing[0].element == "panel" && missing[0].message.starts_with("CLIP_TRACK at animations/"));
}

void check_types() {
    for (const char* type : {"\"any\"", "\"int?\"", R"({"fields": {"a": "int", "b": {"item": "any", "identity": "id", "nullable": true}}, "nullable": false})", R"({"item": "string", "nullable": false})"}) {
        const DataType t = DataType::read(json(type));
        CHECK(DataType::read(value_of(t)).describe() == t.describe());
    }
    CHECK(declared_contract("plain", {{"plain", 1}}) == "plain");  // no namespace
    CHECK(declared_contract("session", {{"a:session", 1}, {"b:net.session", 1}, {"a.b:session", 1}}) == "a:session");
    CHECK(declared_contract("vitals", {{"b:player.vitals", 1}, {"b:x.vitals", 1}}) == "b:x.vitals");
    CHECK(declared_contract("vitals", {{"b:vitalsx", 1}, {"b:player.vitalsx", 1}}).empty());
}

}  // namespace

int main() try {
    replay();
    check_prelude();
    check_every_problem();
    check_unresolved();
    check_types();
    if (failures > 0) std::fprintf(stderr, "%d failures\n", failures);
    return failures == 0 ? 0 : 1;
} catch (const FormatError& e) {
    std::fprintf(stderr, "%s\n", e.what());
    for (const Finding& f : e.findings.list) std::fprintf(stderr, "  %s %s %s: %s\n", f.code.c_str(), f.entry.c_str(), f.pointer.c_str(), f.message.c_str());
    return 1;
}
