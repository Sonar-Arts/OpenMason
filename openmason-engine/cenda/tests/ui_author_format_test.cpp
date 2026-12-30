// The authoring formats against what the Java implementation made of the same input (fixtures/ui_author/format, recorded
// before it was removed): every shipped and test document read and written again, thousands of edited and damaged ones.
#include "json.hpp"
#include "omui.hpp"
#include "sbui.hpp"
#include "sprites.hpp"
#include "style.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include "mason/sha256.hpp"
#include "miniz.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>

using namespace mason::ui;
using namespace mason::ui::author;

namespace {

int g_failures = 0;
std::map<std::string, int> g_counts;

void check(bool ok, const std::string& what, const std::string& expected, const std::string& actual) {
    if (ok) return;
    if (++g_failures <= 12) std::printf("FAIL %s\n  expected %s\n  actual   %s\n", what.c_str(), expected.c_str(), actual.c_str());
}

std::string file(const std::string& name) {
    static std::map<std::string, std::string> all;
    const auto [it, added] = all.try_emplace(name);
    if (added) {
        const std::string path = name.starts_with("ui/") ? UI_DOCUMENTS "/" + name.substr(3) : GAME_DOCUMENTS "/" + name.substr(5);
        std::ifstream in(path, std::ios::binary);
        it->second.assign(std::istreambuf_iterator<char>(in), {});
        if (it->second.empty()) check(false, "cannot read " + path, "", "");
    }
    return it->second;
}

const Value& get(const Value& v, std::string_view key) {
    static const Value kNone;
    const Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}
std::string str(const Value& v) { return v.string() == nullptr ? std::string() : *v.string(); }
const Array& items(const Value& v) { return *v.array(); }

Value findings(const Findings& d) {
    Array out;
    for (const Finding& f : d.list) out.push_back(std::string(1, "EWI"[static_cast<int>(f.severity)]) + "|" + f.code + "|" + f.entry + "|" + f.pointer + "|" + f.message);
    return out;
}

// What Jackson said about malformed text was its own; the code and the place are the format's.
Value comparable(const Value& list) {
    Array out;
    for (const Value& v : items(list)) {
        std::string s = str(v);
        const bool own_words = s.contains("|MALFORMED_JSON|") || s.contains("|DUPLICATE_KEY|") || s.contains("Unknown draft alignment") || (s.contains("|LIMIT_EXCEEDED|") && s.starts_with("E|LIMIT_EXCEEDED|t|"));
        if (own_words) s.erase(s.rfind('|'));
        out.push_back(std::move(s));
    }
    return out;
}

void same(const Value& expected, const Value& actual, const std::string& what) { check(expected == actual, what, write_json(expected), write_json(actual)); }

Value edited(const Value& v, const Array& path, std::size_t i, const std::string& op, const Value& value) {
    const bool last = i + 1 == path.size();
    if (const double* at = path[i].number()) {
        Array out = items(v);
        const auto k = static_cast<std::size_t>(*at);
        if (!last) out[k] = edited(out[k], path, i + 1, op, value);
        else if (op == "remove") out.erase(out.begin() + static_cast<std::ptrdiff_t>(k));
        else if (op == "repeat") out.insert(out.begin() + static_cast<std::ptrdiff_t>(k), Value(out[k]));
        else out[k] = value;
        return out;
    }
    ValueMap out(v.object()->begin(), v.object()->end());
    const std::string key = str(path[i]);
    if (!last) out[key] = edited(out[key], path, i + 1, op, value);
    else if (op == "remove") out.erase(key);
    else out[key] = value;
    return value_of(out);
}

Value parsed(std::string_view text) {
    Findings d;
    return parse_json(text, "", d).value_or(Value());
}

std::string sha_of(const Archive& a) {
    try {
        return mason::sha256(write_omui(a));
    } catch (const FormatError& e) {
        std::string list = "refused ";
        return list;
    }
}

template <typename Read>
Value omui_result(Read&& read) {
    Array out;
    try {
        const ReadArchive r = read();
        out.emplace_back();
        out.push_back(findings(r.findings));
        out.push_back(sha_of(r.archive));
        // A document survives the trip through a program's values.
        check(sha_of(r.archive) == sha_of(archive_from(value_of(r.archive))), "round trip as values", "", "");
    } catch (const FormatError& e) {
        out.push_back(e.what());
        out.push_back(findings(e.findings));
        out.emplace_back();
    }
    return out;
}

std::string attempt(const auto& write) {
    try {
        return mason::sha256(write());
    } catch (const FormatError&) {
        return "refused";
    }
}

template <typename Read>
Value sbui_result(Read&& read) {
    Array out;
    try {
        const ReadSbui r = read();
        out.emplace_back();
        out.push_back(findings(r.findings));
        out.push_back(attempt([&] { return write_sbui(r.archive); }));
        Array stale;
        for (const DerivedEntry& e : r.stale) stale.push_back(e.entry);
        out.push_back(std::move(stale));
        out.push_back(attempt([&] { return write_omui(import_portable(r.archive).document); }));
        out.push_back(attempt([&] { return write_sbui(export_sbui(r.archive.source, {}).archive); }));
        check(attempt([&] { return write_sbui(r.archive); }) == attempt([&] { return write_sbui(sbui_from(value_of(r.archive))); }), "round trip as values", "", "");
    } catch (const FormatError& e) {
        out.push_back(e.what());
        out.push_back(findings(e.findings));
        out.emplace_back();
    }
    return out;
}

// The recorded result of a read, findings compared by what is the format's.
void same_result(const Value& expected, const Value& actual, const std::string& what) {
    Array e = items(expected), a = items(actual);
    e[1] = comparable(e[1]), a[1] = comparable(a[1]);
    if (e.size() > 2 && str(e[2]).starts_with("refused ")) e[2] = "refused ";
    same(e, a, what);
}

SbuiOptions editor() {
    SbuiOptions o;
    o.reject_stale = false;
    return o;
}

Entries unzipped(const std::string& bytes) {
    Findings d;
    return read_zip(bytes, {}, d, "");
}

void whole(const Value& c) {
    const std::string name = str(get(c, "file")), bytes = file(name);
    if (name.ends_with(".sbui")) same_result(get(c, "result"), sbui_result([&] { return read_sbui(bytes, editor()); }), name);
    else same_result(get(c, "result"), omui_result([&] { return read_omui(bytes); }), name);
    same(get(c, "digest"), digest(unzipped(bytes)), name + " digest");
}

ReadArchive upgraded(const std::string& bytes) {
    Upgraded u = upgrade_omui(bytes);
    return {std::move(u.archive), std::move(u.findings)};
}

void upgrade(const Value& c) {
    const std::string name = str(get(c, "file"));
    Findings d;
    std::string refused, stages, sha;
    try {
        const Upgraded u = upgrade_omui(file(name));
        d = u.findings;
        stages = bracketed(u.stages);
        sha = sha_of(u.archive);
    } catch (const FormatError& e) {
        d = e.findings;
        refused = e.what();
    }
    same(get(c, "refused").is_null() ? Value("") : get(c, "refused"), refused, name + " upgrade");
    same(get(c, "stages").is_null() ? Value("") : get(c, "stages"), stages, name + " stages");
    same(get(c, "sha").is_null() ? Value("") : get(c, "sha"), sha, name + " upgraded bytes");
    same(comparable(get(c, "findings")), comparable(findings(d)), name + " upgrade findings");
}

void edits(const Value& c) {
    const std::string name = str(get(c, "file"));
    const bool sbui = name.ends_with(".sbui"), inner = get(c, "inner").is_true();
    Entries entries = unzipped(file(name));
    if (inner) {
        for (const auto& [n, bytes] : Entries(entries)) if (n.starts_with("source/")) entries = unzipped(bytes.text());
    }
    for (const Value& e : items(get(c, "edits"))) {
        const std::string entry = str(get(e, "e"));
        entries.put(entry, Bytes(write_json(edited(parsed(entries.find(entry)->text()), items(get(e, "p")), 0, str(get(e, "op")), get(e, "v")))));
    }
    const std::string what = name + " with " + write_json(get(c, "edits"));
    if (sbui && !inner) return same_result(get(c, "result"), sbui_result([&] { return read_sbui(entries, editor()); }), what);
    const bool draft = name.contains("draft") && !name.contains("upgraded");
    same_result(get(c, "result"), omui_result([&] { return draft ? upgraded(write_zip(entries)) : read_omui(entries); }), what);
}

void broken(const Value& c) {
    std::string bytes = file(str(get(c, "file")));
    const auto at = static_cast<std::size_t>(*get(c, "at").number());
    const int to = static_cast<int>(*get(c, "to").number());
    if (to < 0) bytes.resize(at);
    else bytes[at] = static_cast<char>(static_cast<unsigned char>(to));
    Findings d;
    Value sum;
    try {
        sum = digest(read_zip(bytes, {}, d, ""));
    } catch (const FormatError&) {
    }
    const std::string what = str(get(c, "file")) + " byte " + std::to_string(at) + " = " + std::to_string(to);
    same(get(c, "digest"), sum, what);
    // The first reason decides; which one a damaged header gives first is not the format's to say.
    const auto code = [](const Value& list) { return items(list).empty() ? std::string() : str(items(list)[0]).substr(0, str(items(list)[0]).find('|', 2)); };
    same(code(get(c, "findings")), code(findings(d)), what + " " + write_json(findings(d)));
}

void sheets(const Value& c) {
    Value v = parsed(file(str(get(c, "file"))));
    for (const Value& e : items(get(c, "edits"))) v = edited(v, items(get(e, "p")), 0, str(get(e, "op")), get(e, "v"));
    Findings d;
    const SpriteSheet s = *read_sprites(write_json(v), "x", d);
    const std::string what = "sheet with " + write_json(get(c, "edits"));
    same(get(c, "findings"), findings(d), what);
    same(get(c, "sha"), mason::sha256(write_json(write_sprites(s))), what);
    same(get(c, "check"), findings(check_sprites(s, static_cast<int>(*get(c, "w").number()), static_cast<int>(*get(c, "h").number()), "x").findings), what);
    const Value full = write_sprites(s, Form::kFull);
    RecordReader r(&full, {}, nullptr);
    same(write_sprites(s), write_sprites(read_sprites(r)), "sheet as values");
}

void number(const Value& c) {
    uint64_t bits = 0;
    const std::string hex = str(items(c)[0]);
    std::from_chars(hex.data(), hex.data() + hex.size(), bits, 16);
    same(items(c)[1], number_text(std::bit_cast<double>(bits)), "number " + hex);
}

void json(const Value& c) {
    Findings d;
    const auto v = parse_json(str(items(c)[0]), "t", d);
    same(items(c)[1], v ? Value(write_json(*v)) : Value(), "JSON " + str(items(c)[0]));
    same(comparable(items(c)[2]), comparable(findings(d)), "JSON " + str(items(c)[0]));
}

Value none_if_empty(const std::string& s) { return s.empty() ? Value() : Value(s); }

void name(const Value& c) {
    const std::string w = str(items(c)[0]);
    const auto ref = parse_sprite_ref(w);
    const States custom{"custom"};
    same(c, Array{w, none_if_empty(path_problem(w)), is_logical_id(w), is_local_id(w), is_part_id(w), is_widget_type(w), is_data_path(w), is_override_target(w), none_if_empty(target_problem(w)),
                  is_identifier(w), ref ? Value(ref->sheet + " " + ref->name) : Value(), none_if_empty(selector_problem(w, custom)), none_if_empty(std::string(selector_feature(w))), is_theme_name(w), is_custom_property(w)}, "name " + w);
}

void style(const Value& c, const Array& odd, const std::vector<std::string>& words) {
    const std::string p = str(items(c)[0]);
    std::string all;
    const auto add = [&](const Value& v) {
        const std::string problem = style_problem(p, v), feature(style_feature(p, v));
        all += (problem.empty() ? "null" : problem) + ";" + (feature.empty() ? "null" : feature) + "\n";
    };
    for (const Value& v : odd) add(v);
    for (const std::string& w : words) add(w);
    same(items(c)[1], mason::sha256(all), "style property " + p);
}

void free_entries() {
    const auto free = [](const char* entry, const char* taken) {
        std::set<std::string, std::less<>> all;
        all.insert(taken);
        return free_entry(entry, all);
    };
    same("assets/a~2.png", free("assets/a.png", "assets/a.png"), "free entry");
    same("assets/a~2", free("assets/a", "assets/a/b.png"), "free entry: a folder of that name");
    same("assets/collected~2/a/b", free("assets/a/b", "assets/a"), "free entry: a file where a folder is needed");
    same("assets/x.png", free("assets/x.png", "assets/a.png"), "free entry: nothing in the way");
}

// a uses b, b uses a.
void component_cycle() {
    const auto user = [](const char* id, const char* component) {
        Array children;
        children.push_back(Object{{"id", "use"}, {"type", "Instance"}, {"instance", Object{{"component", component}}}});
        return archive_from(Object{{"manifest", Object{{"documentId", id}}}, {"document", Object{{"root", Object{{"id", "root"}, {"type", "Box"}, {"children", std::move(children)}}}}}});
    };
    const Archive a = user("t:a", "t:b"), b = user("t:b", "t:a");
    Findings d;
    check_component_cycles(a, [&](const std::string& id) { return id == "t:a" ? &a : id == "t:b" ? &b : nullptr; }, d);
    check(d.list.size() == 1 && d.list[0].message == "Recursive composition: t:a -> t:b -> t:a", "component cycle", "one", write_json(findings(d)));
}

// An entry is as large as what comes out of it, whatever its few packed bytes and its header say.
void bomb() {
    mz_zip_archive zip{};
    mz_zip_writer_init_heap(&zip, 0, 0);
    const std::string manifest = R"({"format":"omui"})", zeros(std::size_t{8} << 20, '\0');
    mz_zip_writer_add_mem(&zip, "manifest.json", manifest.data(), manifest.size(), MZ_BEST_COMPRESSION);
    mz_zip_writer_add_mem(&zip, "assets/bomb.bin", zeros.data(), zeros.size(), MZ_BEST_COMPRESSION);
    void* data = nullptr;
    std::size_t size = 0;
    mz_zip_writer_finalize_heap_archive(&zip, &data, &size);
    const std::string bytes(static_cast<const char*>(data), size);
    mz_free(data);
    mz_zip_writer_end(&zip);
    check(bytes.size() < 64 * 1024, "bomb", "a small file", std::to_string(bytes.size()));
    Limits one_megabyte;
    one_megabyte.entry_bytes = one_megabyte.total_bytes = int64_t{1} << 20;
    std::string code = "accepted";
    try {
        Findings d;
        read_zip(bytes, one_megabyte, d, "bomb");
    } catch (const FormatError& e) {
        code = e.findings.list.empty() ? "" : e.findings.list.front().code;
    }
    check(code == "LIMIT_EXCEEDED", "bomb", "LIMIT_EXCEEDED", code);
}

}  // namespace

int main() {
    std::ifstream archive(UI_AUTHOR_FIXTURES "/format/recorded.zip", std::ios::binary);
    std::istringstream in(unzipped(std::string(std::istreambuf_iterator<char>(archive), {})).find("recorded.tsv")->text());
    Array odd;
    std::vector<std::string> words;
    std::vector<Value> styles;
    for (std::string line; std::getline(in, line);) {
        const std::size_t tab = line.find('\t');
        const std::string kind = line.substr(0, tab);
        const Value c = parsed(std::string_view(line).substr(tab + 1));
        g_counts[kind]++;
        if (kind == "odd") odd.push_back(c);
        else if (kind == "whole") whole(c);
        else if (kind == "upgrades") upgrade(c);
        else if (kind == "edits") edits(c);
        else if (kind == "broken") broken(c);
        else if (kind == "sheets") sheets(c);
        else if (kind == "numbers") number(c);
        else if (kind == "json") json(c);
        else if (kind == "names") words.push_back(str(items(c)[0])), name(c);
        else styles.push_back(c);
    }
    free_entries();
    component_cycle();
    bomb();
    for (const Value& c : styles) style(c, odd, words);
    if (property_names().size() != styles.size()) check(false, "style properties", std::to_string(styles.size()), std::to_string(property_names().size()));
    for (const auto& [kind, n] : g_counts) std::printf("%s %d  ", kind.c_str(), n);
    std::printf("\n%d failures\n", g_failures);
    return g_failures == 0 && g_counts["edits"] > 1000 ? 0 : 1;
}
