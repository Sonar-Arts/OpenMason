// Assets of UI documents (native/ui_author: assets, asset_edits, export_plan, live_index): what the Java code they came
// from answered for the same documents and source folders (fixtures/ui_author/assets/recorded.json). Most of it goes
// through the operations, with native sources answering what they ask.
#include "asset_edits.hpp"
#include "export_plan.hpp"
#include "json.hpp"
#include "live_index.hpp"
#include "mason/ui_author.h"
#include "omui.hpp"
#include "ops.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>

using namespace mason::ui;
using namespace mason::ui::author;
namespace fs = std::filesystem;

namespace {

int failures = 0;
std::map<std::string, int> counts;

void check(bool ok, const std::string& what) {
    if (ok) return;
    if (++failures <= 20) std::fprintf(stderr, "FAIL %s\n", what.c_str());
}
void same(const Value& actual, const Value& expected, const std::string& what) {
    if (canonical(actual) == canonical(expected)) return;
    check(false, what + "\n  expected " + write_json(canonical(expected)) + "\n  actual " + write_json(canonical(actual)));
}

std::string read_all(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// --- The recording ----------------------------------------------------------------------------------------

std::string base64(std::string_view s) {
    std::string out;
    unsigned bits = 0, n = 0;
    for (const char c : s) {
        if (c == '=') break;
        const auto digit = std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/").find(c);
        bits = bits << 6U | static_cast<unsigned>(digit);
        if ((n += 6) >= 8) out += static_cast<char>(bits >> (n -= 8) & 0xFFU);
    }
    return out;
}

// "@12" stands for a value that several cases share, "=..." for bytes.
class Recording {
public:
    explicit Recording(const Value& all) : shared_(*all.field("values")->array()), known_(shared_.size()) {}

    Value expand(const Value& v) {
        if (const std::string* s = v.string()) {
            if (s->starts_with('=')) return base64(std::string_view(*s).substr(1));
            if (s->size() < 2 || (*s)[0] != '@' || std::isdigit(static_cast<unsigned char>((*s)[1])) == 0) return v;
            const auto i = static_cast<std::size_t>(std::stoul(s->substr(1)));
            if (!known_[i]) known_[i] = expand(shared_[i]);
            return *known_[i];
        }
        if (const Array* a = v.array()) {
            Array out;
            for (const Value& item : *a) out.push_back(expand(item));
            return out;
        }
        if (const Object* o = v.object()) {
            Object out;
            for (const auto& [key, item] : *o) out.emplace_back(key, expand(item));
            return out;
        }
        return v;
    }

private:
    const Array& shared_;
    std::vector<std::optional<Value>> known_;
};

// --- Sources, and calls that ask them ---------------------------------------------------------------------

const AssetNames kNames{{".sbt"}};

fs::path temp_folder() {
    static const fs::path root = [] {
        fs::path p = fs::temp_directory_path() / ("mason-assets-test-" + std::to_string(std::hash<std::string>()(fs::current_path().string())));
        fs::remove_all(p);
        return p;
    }();
    static int n = 0;
    fs::path p = root / std::to_string(n++);
    fs::create_directories(p);
    return p;
}

struct World {
    std::vector<std::shared_ptr<Project>> projects;
    Sources sources;

    explicit World(const Value* v) {
        if (v == nullptr || v->array() == nullptr) return;
        for (const Value& s : *v->array()) {
            const ByteMap files = bytes_from(s.field("files"));
            if (const Value* folder = s.field("folder")) {
                projects.push_back(std::make_shared<Project>(Project{ProjectFolder(temp_folder()), *folder->string(), kNames}));
                for (const auto& [path, bytes] : files) projects.back()->folder.write(path, bytes);
                sources.push_back(projects.back()->source());
                continue;
            }
            Ids broken;
            if (const Value* b = s.field("broken")) for (const Value& path : *b->array()) broken.insert(*path.string());
            const Value* pack = s.field("pack");
            sources.push_back(mounted_source(pack == nullptr ? std::nullopt : std::optional(*pack->string()), *s.field("prefix")->string(), kNames, [files, broken](const std::string& path) {
                if (broken.contains(path)) throw IoFailure("disk error at " + path);
                const auto it = files.find(path);
                return it == files.end() ? std::nullopt : std::optional(it->second);
            }));
        }
    }

    Value wire() const {
        Array out;
        for (const AssetSource& s : sources) {
            if (s.pack) out.push_back(Object{{"name", s.name}, {"origin", word(s.origin)}, {"packId", *s.pack}});
            else out.push_back(Object{{"name", s.name}, {"origin", word(s.origin)}});
        }
        return out;
    }
};

std::optional<Size> game_texture(const std::string& bytes) { return bytes.starts_with("SBT!") ? texture_size(bytes.substr(4), nullptr) : std::nullopt; }

// Answers as Java does; `keeps_bytes`: with hashes only.
struct Host {
    const World& world;
    bool keeps_bytes = false;
    std::vector<uint8_t> reply = {};

    Value answer(std::string_view question, const Value& about) const {
        if (question == "texture_size") {
            const auto size = game_texture(*about.string());
            return size ? Value(Array{size->width, size->height}) : Value();
        }
        const Array& a = *about.array();
        try {
            const std::string hint = a[3].string() == nullptr ? "" : *a[3].string();
            const auto found = world.sources.at(static_cast<std::size_t>(*a[0].number())).find(*a[1].string(), *from_word<DependencyKind>(*a[2].string()), hint);
            if (!found) return {};
            return keeps_bytes ? Object{{"location", found->location}, {"sha256", found->bytes.sha256()}} : Object{{"location", found->location}, {"bytes", found->bytes.text()}};
        } catch (const IoFailure& e) {
            return Object{{"failed", e.what()}};
        }
    }
    static int64_t ask(void* user, const char* question, const uint8_t* in, int64_t length, const uint8_t** out) {
        auto& host = *static_cast<Host*>(user);
        std::size_t at = 0;
        const Value v = host.answer(question, decode({in, static_cast<std::size_t>(length)}, at, kDocumentDepth));
        host.reply.clear();
        if (v.is_null()) return 0;
        encode(v, host.reply);
        *out = host.reply.data();
        return static_cast<int64_t>(host.reply.size());
    }
};

Value call(const char* operation, Array arguments, const World& world, bool keeps_bytes = false) {
    Host host{world, keeps_bytes};
    std::vector<uint8_t> in;
    encode(std::move(arguments), in);
    const uint8_t* out = nullptr;
    int64_t length = mua_call(operation, in.data(), static_cast<int64_t>(in.size()), &Host::ask, &host, &out);
    const bool refused = length == MUA_ERR_FORMAT;
    if (refused) length = mua_last_length();
    if (length < 0) return check(false, std::string(operation) + ": " + mua_last_error()), Value();
    std::size_t at = 0;
    const Value v = decode({out, static_cast<std::size_t>(length)}, at, kDocumentDepth);
    return refused ? Value(Object{{"refused", v}}) : v;
}

// --- What a case compares ---------------------------------------------------------------------------------

const Value& field(const Value& v, std::string_view key) {
    static const Value kNone;
    const Value* f = v.field(key);
    return f == nullptr ? kNone : *f;
}

Array only(const Value& v) {
    Array out;
    out.push_back(v);
    return out;
}

Value asset_row(const Value& a) {
    Array out;
    for (const char* key : {"id", "kind", "sha256", "origin", "source", "location"}) out.push_back(field(a, key));
    return out;
}

Value table_of(std::string_view name, const std::vector<SbuiRow>& rows, const ByteMap& document, const ByteMap& exported) {
    Array out;
    for (const SbuiRow& row : rows) {
        Object o = *write_dependency(row.dep, Form::kFull).object();
        o.emplace_back("placement", !row.dep.embedded() ? "SHARED" : row.location == AssetLocation::kSbui ? "EXPORT" : "DOCUMENT");
        if (row.pack) o.emplace_back("pack", *row.pack);
        out.push_back(std::move(o));
    }
    const auto hashes = [](const ByteMap& m) {
        Object h;
        for (const auto& [entry, bytes] : m) h.emplace_back(entry, bytes.sha256());
        return h;
    };
    return Object{{"table", name}, {"rows", std::move(out)}, {"document", hashes(document)}, {"exported", hashes(exported)}};
}
Value table_of(const Archive& doc) {
    std::vector<SbuiRow> rows;
    for (const Dependency& d : doc.dependencies.rows) rows.push_back({d, std::nullopt, std::nullopt});
    return table_of(kDependencies, rows, doc.assets, {});
}
Value table_of(const SbuiArchive& a) { return table_of(kManifest, a.manifest.rows, a.source.assets, a.assets); }

std::vector<std::string> ids_of(const Archive& doc) {
    std::vector<std::string> out;
    for (const Dependency& d : doc.dependencies.rows) out.push_back(d.id);
    return out;
}

Value resolution(const Value& table, const World& world, bool strict) {
    Array ids;
    for (const Value& row : *field(table, "rows").array()) ids.push_back(field(row, "id"));
    const Value r = call("asset_resolve", {table, world.wire(), std::move(ids), strict}, world, true);
    Object assets;
    for (const auto& [id, a] : *field(r, "assets").object()) assets.emplace_back(id, asset_row(a));
    return Object{{"assets", std::move(assets)}, {"diagnostics", field(r, "diagnostics")}};
}

std::string file_hash(const Value& archive) { return Bytes(write_omui(archive_from(archive))).sha256(); }

Value edit_row(const Value& e, const Value& before) {
    if (e.field("refused") != nullptr) return e;
    const Archive after = archive_from(field(e, "after"));
    Array rows;
    for (const Dependency& d : after.dependencies.rows) rows.push_back(write_dependency(d));
    return Object{{"label", field(e, "label")}, {"rows", std::move(rows)}, {"sha256", file_hash(field(e, "after"))},
                  {"changes", !(canonical(value_of(archive_from(before))) == canonical(field(e, "after")))}, {"writes", field(e, "writes")}, {"diagnostics", field(e, "diagnostics")}};
}

Value plan_row(const Value& p) {
    Findings ignored;
    Object origins;
    for (const Value& i : *field(p, "items").array()) if (const Value* o = i.field("origin")) origins.emplace_back(*field(i, "id").string(), *o);
    return Object{{"report", *parse_json(*field(p, "report").string(), "", ignored)}, {"origins", std::move(origins)}, {"collected", field(p, "collected")}, {"packs", field(p, "packs")}};
}

// Java met the pack assignments and the components with sheets of their own in the order of hash maps.
Value in_any_order(const Value& v) {
    if (const Object* o = v.object()) {
        Object out;
        for (const auto& [key, item] : *o) out.emplace_back(key, in_any_order(item));
        return out;
    }
    const Array* a = v.array();
    if (a == nullptr) return v;
    Array out = *a;
    std::ranges::sort(out, {}, [](const Value& item) { return write_json(canonical(item)); });
    return out;
}

Value expected(const Value& c) {
    const Value* refused = c.field("refused");
    return refused == nullptr ? field(c, "expect") : Value(Object{{"refused", *refused}});
}

Value export_of(const Value& c, const World& world) {
    return call("export_document", {field(c, "doc"), world.wire(), field(c, "request"), field(c, "assetId"), Array()}, world);
}

SbuiArchive exported(const Value& c) {
    const World world(c.field("world"));
    return sbui_from(field(export_of(c, world), "sbui"));
}

Value project_wire(const fs::path& root) {
    Array containers;
    containers.push_back(".sbt");
    const std::u8string text = root.u8string();
    return Object{{"root", std::string(text.begin(), text.end())}, {"folder", "UI/"}, {"containers", std::move(containers)}};
}

// The files of a recorded project, in a folder of their own, for operations that read them themselves.
fs::path written(const Value& world) {
    const fs::path root = temp_folder();
    for (const auto& [path, bytes] : bytes_from((*world.array())[0].field("files"))) ProjectFolder(root).write(path, bytes);
    return root;
}

Value files_below(const fs::path& root) {
    Object out;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        if (!e.is_regular_file()) continue;
        const std::u8string name = fs::relative(e.path(), root).generic_u8string();
        out.emplace_back(std::string(name.begin(), name.end()), read_all(e.path()));
    }
    return out;
}

Archive real_document(const std::string& file) {
    const bool game = file.starts_with("game:");
    return read_omui(read_all(fs::path(game ? GAME_DOCUMENTS : UI_DOCUMENTS) / file.substr(file.find(':') + 1))).archive;
}
// The components a game ships, below shared/.
Sources real_sources() {
    static const ProjectFolder folder{fs::path(GAME_DOCUMENTS)};
    return {mounted_source(std::nullopt, "shared/", kNames, [](const std::string& path) { return folder.read(path); })};
}

void replay(const Value& c, const std::string& op, const std::string& what) {
    if (op == "resolve") {
        const World world(c.field("world"));
        const Value* e = c.field("export");
        same(resolution(e != nullptr ? table_of(exported(*e)) : table_of(archive_from(field(c, "doc"))), world, false), expected(c), what);
    } else if (op == "strict") {
        const World world(c.field("world"));
        const Archive doc = archive_from(field(c, "doc"));
        Object out = *resolution(table_of(doc), world, true).object(), candidates;
        for (const std::string& id : ids_of(doc)) {
            Array rows;
            const Value found = call("asset_candidates", {table_of(doc), world.wire(), id}, world, true);
            for (const Value& a : *found.array()) rows.push_back(asset_row(a));
            candidates.emplace_back(id, std::move(rows));
        }
        out.emplace_back("candidates", std::move(candidates));
        same(out, expected(c), what);
    } else if (op == "references") {
        const World none(nullptr);
        const Archive doc = archive_from(field(c, "doc"));
        Array sprites;
        for (const auto& [sheet, names] : sprite_refs(doc)) for (const std::string& name : names) sprites.push_back(sheet + "#" + name);
        Object closures, reachable, scripts;
        for (const std::string& id : ids_of(doc)) {
            closures.emplace_back(id, text_list(closure(doc, {id})));
            reachable.emplace_back(id, call("asset_reachable", {field(c, "doc"), text_list(Ids{id})}, none));
            scripts.emplace_back(id, text_list(scripts_mentioning(doc, {id})));
        }
        same(Object{{"referenced", call("asset_references", only(field(c, "doc")), none)}, {"sprites", std::move(sprites)}, {"closures", std::move(closures)}, {"reachable", std::move(reachable)}, {"scripts", std::move(scripts)}},
             expected(c), what);
    } else if (op == "plan") {
        const World world(c.field("world"));
        const Value plan = plan_row(call("export_plan", {field(c, "doc"), world.wire(), field(c, "request")}, world));
        if (canonical(plan) == canonical(expected(c))) return;
        counts["plan, in another order"]++;
        same(in_any_order(plan), in_any_order(expected(c)), what);
    } else if (op == "export") {
        const World world(c.field("world"));
        const Value e = export_of(c, world);
        if (e.field("refused") != nullptr) return same(in_any_order(e), in_any_order(expected(c)), what);
        try {
            same(Object{{"sha256", Bytes(write_sbui(sbui_from(field(e, "sbui")))).sha256()}, {"diagnostics", field(e, "diagnostics")}}, expected(c), what);
        } catch (const FormatError& refused) {
            same(Object{{"refused", Object{{"what", refused.what()}, {"findings", value_of(refused.findings)}}}}, expected(c), what);
        }
    } else if (op == "embed" || op == "refresh") {
        const World world(c.field("world"));
        const char* name = op == "embed" ? "asset_embed" : "asset_refresh";
        same(edit_row(call(name, {field(c, "doc"), field(c, "id"), world.wire(), text_list(kNames.containers)}, world), field(c, "doc")), expected(c), what);
    } else if (op == "extract" || op == "relink") {
        const World none(nullptr);
        const Value project = project_wire(written(field(c, "world")));
        const Value e = op == "extract" ? call("asset_extract", {field(c, "doc"), field(c, "id"), project, field(c, "policy")}, none)
                                        : call("asset_relink", {field(c, "doc"), field(c, "id"), field(c, "path"), project}, none);
        same(edit_row(e, field(c, "doc")), expected(c), what);
    } else if (op == "rename") {
        same(edit_row(call("asset_rename", {field(c, "doc"), field(c, "id"), field(c, "to")}, World(nullptr)), field(c, "doc")), expected(c), what);
    } else if (op == "import") {
        const fs::path root = written(field(c, "world"));
        const Value before = files_below(root), i = call("asset_import", {value_of(exported(field(c, "export"))), project_wire(root)}, World(nullptr));
        if (i.field("refused") != nullptr) return same(i, expected(c), what);
        const Value& edit = field(i, "edit");
        same(Object{{"edit", edit_row(edit, field(edit, "before"))}, {"before", file_hash(field(edit, "before"))}, {"remapped", field(i, "remapped")}}, expected(c), what);
        // Its writes, and back.
        const Value root_text = field(project_wire(root), "root");
        if (!call("project_write", {root_text, field(edit, "writes"), false}, World(nullptr)).is_null()) {  // two assets of one name, or a folder of that name
            return same(files_below(root), before, what + ": refused");
        }
        for (const Value& w : *field(edit, "writes").array()) same(field(files_below(root), *field(w, "path").string()), field(w, "next"), what + ": applied");
        same(call("project_write", {root_text, field(edit, "writes"), true}, World(nullptr)), Value(), what + ": undo");
        same(files_below(root), before, what + ": undone");
    } else if (op == "writes") {
        const fs::path root = written(field(c, "world"));
        const Value failed = call("project_write", {field(project_wire(root), "root"), field(c, "writes"), field(c, "undo")}, World(nullptr));
        Object out{{"files", files_below(root)}};
        if (!failed.is_null()) out.emplace_back("failed", failed);
        same(out, expected(c), what);
    } else if (op == "texture") {
        same(call("texture_size", only(field(c, "bytes")), World(nullptr)), expected(c), what);
    } else if (op == "names") {
        Object files;
        for (const auto& [hint, file] : *field(field(c, "expect"), "files").object()) files.emplace_back(hint, call("asset_file", {"t:ui/a", field(c, "kind"), hint, text_list(kNames.containers)}, World(nullptr)));
        same(Object{{"files", std::move(files)}, {"candidates", text_list(kNames.candidates("t:ui/a", *from_word<DependencyKind>(*field(c, "kind").string())))}}, expected(c), what);
    } else if (op == "live") {
        const Project project{ProjectFolder(temp_folder()), "UI/", kNames};
        LiveIndex live;
        for (const Value& doc : *field(c, "docs").array()) live.track(archive_from(doc), field(c, "project").is_true() ? &project : nullptr);
        if (const Value* gone = c.field("untrack")) live.untrack(*gone->string());
        Object assets, files;
        for (const auto& [id, documents] : *field(field(c, "expect"), "assets").object()) assets.emplace_back(id, text_list(live.asset_changed(id)));
        for (const auto& [path, documents] : *field(field(c, "expect"), "files").object()) files.emplace_back(path, text_list(live.file_changed(path)));
        same(Object{{"assets", std::move(assets)}, {"files", std::move(files)}}, expected(c), what);
    } else if (op == "real") {
        const Archive doc = real_document(*field(c, "file").string());
        const ExportRequest request{field(field(c, "request"), "mode") == Value("COLLECT_ALL")};
        const ExportPlan plan = plan_export(doc, real_sources(), request, nullptr);
        Object out{{"report", Bytes(export_report(plan)).sha256()}, {"referenced", text_list(referenced(doc))}, {"refused", Array()}};
        try {
            out.emplace_back("sbui", Bytes(write_sbui(export_document(doc, real_sources(), request, std::nullopt, nullptr).sbui)).sha256());
        } catch (const FormatError& e) {
            std::ranges::find(out, "refused", &Field::first)->second = value_of(e.findings);
        }
        same(out, expected(c), what);
    } else if (op == "real-edit") {
        const Archive doc = real_document(*field(c, "file").string());
        const std::string& id = *field(c, "id").string();
        Object out{{"rename", Bytes(write_omui(rename(doc, id, "zz:renamed").after)).sha256()}};
        try {
            out.emplace_back("embed", Bytes(write_omui(embed(doc, id, real_sources(), kNames).after)).sha256());
        } catch (const FormatError&) {
        }
        same(out, expected(c), what);
    } else {
        check(false, "no such case: " + op);
    }
}

// --- What a recording cannot hold -------------------------------------------------------------------------

template <typename Fn>
bool fails(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const IoFailure&) {
        return true;
    }
}

void folders() {
    const fs::path outside = temp_folder(), root = temp_folder();
    const ProjectFolder folder(root / "");
    for (const char* bad : {"../outside.omt", "/abs.omt", "a/./b.omt", "C:/x.omt", "a\\b.omt", ".hidden/x"}) check(fails([&] { folder.read(bad); }), std::string("a path that is none: ") + bad);
    write_file(outside / "secret.txt", "secret");
    std::error_code no_links;
    fs::create_directory_symlink(outside, root / "UI", no_links);
    if (!no_links) {
        check(fails([&] { folder.read("UI/secret.txt"); }) && fails([&] { folder.write("UI/new.png", Bytes("x")); }) && !fs::exists(outside / "new.png"), "a link out of the project");
        fs::create_symlink(outside / "nowhere", root / "dangling.png", no_links);
        check(fails([&] { folder.write("dangling.png", Bytes("x")); }) && !fs::exists(outside / "nowhere"), "a link to nowhere");
        folder.write("inside/real.png", Bytes("1"));
        fs::create_symlink(root / "inside" / "real.png", root / "link.png", no_links);
        folder.write("link.png", Bytes("2"));
        check(fs::is_symlink(root / "link.png") && folder.read("inside/real.png") == Bytes("2"), "writing through a link inside the project");
    }
    folder.write("\xC3\xA4/\xE2\x82\xAC.png", Bytes("euro"));
    check(folder.read("\xC3\xA4/\xE2\x82\xAC.png") == Bytes("euro") && !folder.read("gone.png"), "names in UTF-8");
    check(files_below(ProjectFolder(root / "not" / "there").read("a.png") ? root : outside).object()->size() == 1, "a folder that is not there is empty");
}

void saves(const Value& doc) {
    const fs::path root = temp_folder();
    const ExportRequest request;
    const std::vector<DerivedInput> none;
    const PlannedExport e = export_document(archive_from(doc), {}, request, std::nullopt, nullptr, &none);
    save_export(e, root / "menu.sbui");
    save_export(e, root / "menu.v2");
    check(read_all(root / "menu.sbui") == write_sbui(e.sbui) && read_all(root / "menu.report.json") == export_report(e.plan), "an export and its report");
    check(fs::exists(root / "menu.v2.report.json") && files_below(root).object()->size() == 4, "nothing else is left");
}

}  // namespace

int main() {
    Findings d;
    const auto all = parse_json(read_all(fs::path(UI_AUTHOR_FIXTURES) / "assets" / "recorded.json"), "recorded.json", d);
    if (!all) return std::fprintf(stderr, "no recording\n"), 1;
    Recording recording(*all);
    int n = 0;
    for (const Value& stored : *field(*all, "cases").array()) {
        const Value c = recording.expand(stored);
        const std::string op = *field(c, "op").string();
        counts[op]++;
        try {
            replay(c, op, "case " + std::to_string(n) + " " + op);
        } catch (const FormatError& e) {
            check(false, "case " + std::to_string(n) + " " + op + ": " + e.what() + write_json(value_of(e.findings)));
        } catch (const std::exception& e) {
            check(false, "case " + std::to_string(n) + " " + op + ": " + e.what());
        }
        n++;
    }
    folders();
    saves(Object{{"manifest", Object{{"schemaVersion", "1.0"}, {"documentId", "t:ui/s"}, {"kind", "screen"}, {"uiApi", 1}, {"layoutSemantics", "flex-1"}}},
                 {"document", Object{{"root", Object{{"id", "root"}, {"type", "Box"}}}}}});
    fs::remove_all(temp_folder().parent_path());
    for (const auto& [op, times] : counts) std::printf("%s: %d\n", op.c_str(), times);
    std::printf("ui_author_assets: %d cases, %d failures\n", n, failures);
    return failures == 0 ? 0 : 1;
}
