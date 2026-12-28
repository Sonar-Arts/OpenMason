#include "assets.hpp"

#include "json.hpp"
#include "miniz.h"
#include "vocabulary.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>

namespace mason::ui::author {

namespace fs = std::filesystem;

// --- Files ------------------------------------------------------------------------------------------------

fs::path path_from(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

namespace {

std::string text_of(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

// What the filesystem throws, as an IoFailure.
template <typename Fn>
auto io(Fn&& fn) {
    try {
        return fn();
    } catch (const fs::filesystem_error& e) {
        throw IoFailure(e.what());
    }
}

bool is_below(const fs::path& p, const fs::path& folder) { return std::mismatch(folder.begin(), folder.end(), p.begin(), p.end()).first == folder.end(); }

}  // namespace

void write_file(const fs::path& file, std::string_view bytes) {
    io([&] {
        const fs::path target = fs::is_symlink(file) ? fs::canonical(file) : file;  // a link stays a link
        if (target.has_parent_path()) fs::create_directories(target.parent_path());
        fs::path temp = target.parent_path() / ".";
        temp += target.filename();
        temp += "." + std::to_string(std::random_device{}()) + ".tmp";
        std::error_code ignored;
        try {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            out.close();
            if (!out) throw IoFailure("Cannot write " + text_of(temp));
            if (fs::exists(target)) fs::permissions(temp, fs::status(target).permissions());
            fs::rename(temp, target);
        } catch (...) {
            fs::remove(temp, ignored);
            throw;
        }
    });
}

ProjectFolder::ProjectFolder(const fs::path& root) : root_(fs::absolute(root).lexically_normal()) {
    if (!root_.has_filename() && root_ != root_.root_path()) root_ = root_.parent_path();
}

fs::path ProjectFolder::resolve(const std::string& relative) const {
    if (const std::string problem = path_problem(relative); !problem.empty()) throw IoFailure("Unsafe project path '" + relative + "': " + problem);
    const fs::path p = root_ / path_from(relative);
    // A file that is yet to be written is judged by the folder it lands in; a link that leads nowhere is not written through.
    const bool inside = io([&] {
        if (!fs::exists(root_)) return true;
        fs::path existing = p;
        while (!fs::exists(fs::symlink_status(existing))) existing = existing.parent_path();
        return fs::exists(existing) && is_below(fs::canonical(existing), fs::canonical(root_));
    });
    if (!inside) throw IoFailure("Project path '" + relative + "' escapes the project");
    return p;
}

std::optional<Bytes> ProjectFolder::read(const std::string& relative) const {
    const fs::path p = resolve(relative);
    return io([&]() -> std::optional<Bytes> {
        if (!fs::is_regular_file(p)) return std::nullopt;
        const int64_t limit = Limits().entry_bytes;
        if (fs::file_size(p) > static_cast<std::uintmax_t>(limit)) throw IoFailure("'" + relative + "' exceeds " + std::to_string(limit) + " bytes");
        std::ifstream in(p, std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(in), {}};
        if (!in) throw IoFailure("'" + relative + "' cannot be read");
        return Bytes(std::move(bytes));
    });
}

void ProjectFolder::write(const std::string& relative, const Bytes& bytes) const { write_file(resolve(relative), bytes.text()); }
void ProjectFolder::remove(const std::string& relative) const { io([&] { return fs::remove(resolve(relative)); }); }

std::vector<std::string> AssetNames::extensions(DependencyKind kind) const {
    switch (kind) {
        case DependencyKind::kSprites: return {".sprites.json"};
        case DependencyKind::kImage: return {".png"};
        case DependencyKind::kComponent: return {".omui"};
        case DependencyKind::kStylesheet: return {".uss.json"};
        case DependencyKind::kScript: return {".lua"};
        case DependencyKind::kFont: return {".ttf", ".otf"};
        case DependencyKind::kSound: return {".ogg", ".wav"};
        case DependencyKind::kTexture: break;
    }
    std::vector<std::string> out = containers;
    if (std::ranges::find(out, ".omt") == out.end()) out.push_back(".omt");
    return out;
}

namespace {

std::string path_of(std::string id) {
    std::ranges::replace(id, ':', '/');
    return id;
}

}  // namespace

std::vector<std::string> AssetNames::candidates(const std::string& id, DependencyKind kind) const {
    std::vector<std::string> out = extensions(kind);
    for (std::string& extension : out) extension.insert(0, path_of(id));
    return out;
}

std::string AssetNames::file(const std::string& id, DependencyKind kind, const std::string& hint) const {
    const std::vector<std::string> all = extensions(kind);
    std::string extension = all.front();
    const std::string name = hint.substr(hint.rfind('/') + 1);  // npos + 1 is 0
    if (const auto known = std::ranges::find_if(all, [&](const std::string& e) { return hint.ends_with(e); }); known != all.end()) extension = *known;
    else if (const std::size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0) extension = name.substr(dot);
    return path_of(id) + extension;
}

// --- Sources ----------------------------------------------------------------------------------------------

AssetSource mounted_source(const std::optional<std::string>& pack, std::string prefix, AssetNames names, ReadFile read) {
    if (pack && !is_logical_id(*pack)) throw std::invalid_argument("Pack ids are logical ids: " + *pack);
    if (!prefix.empty() && !prefix.ends_with('/')) throw std::invalid_argument("prefix must end with '/': " + prefix);
    const auto find = [prefix = std::move(prefix), names = std::move(names), read = std::move(read)](const std::string& id, DependencyKind kind, const std::string&) -> std::optional<Found> {
        for (const std::string& name : names.candidates(id, kind)) if (auto bytes = read(prefix + name)) return Found{std::move(*bytes), prefix + name};
        return std::nullopt;
    };
    return {pack ? "pack:" + *pack : "packaged", pack ? AssetOrigin::kPack : AssetOrigin::kPackaged, pack, find};
}

AssetSource Project::source() const {
    return {"project", AssetOrigin::kProject, std::nullopt, [this](const std::string& id, DependencyKind kind, const std::string& hint) { return find(id, kind, hint); }};
}

std::optional<Found> Project::find(const std::string& id, DependencyKind kind, const std::string& hint) const {
    std::vector<std::string> paths = candidates(id, kind);
    if (path_problem(hint).empty()) paths.insert(paths.begin(), hint);
    for (const std::string& path : paths) if (auto bytes = folder.read(path)) return Found{std::move(*bytes), path};
    return std::nullopt;
}

std::vector<std::string> Project::candidates(const std::string& id, DependencyKind kind) const {
    std::vector<std::string> out = names.candidates(id, kind);
    for (std::string& path : out) path.insert(0, folder_of_ui);
    return out;
}

std::string Project::convention_path(const std::string& id, DependencyKind kind, const std::string& hint) const { return folder_of_ui + names.file(id, kind, hint); }

std::string Project::placement(const std::string& id, DependencyKind kind, const std::string& hint, bool imported) const {
    return path_problem(hint).empty() && (!imported || hint.starts_with(folder_of_ui)) ? hint : convention_path(id, kind, hint);
}

// --- Resolution -------------------------------------------------------------------------------------------

namespace {

constexpr int kMaxFallbacks = 16;

std::vector<SbuiRow> rows_of(const Archive& a) {
    std::vector<SbuiRow> out;
    for (const Dependency& d : a.dependencies.rows) out.push_back({d, std::nullopt, std::nullopt});
    return out;
}

Resolver::Entry entry_of(const ByteMap& entries) {
    return [&entries](const std::string& name) -> std::optional<Found> {
        const auto it = entries.find(name);
        return it == entries.end() ? std::nullopt : std::optional(Found{it->second, name});
    };
}

bool exported(const SbuiRow& row) { return row.location == AssetLocation::kSbui; }

Asset asset_of(const SbuiRow& row, Found found, AssetOrigin origin, const std::string& source) {
    std::string sha = found.sha256.empty() ? found.bytes.sha256() : std::move(found.sha256);
    return {row.dep.id, row.dep.kind, std::move(found.bytes), std::move(sha), origin, source, std::move(found.location)};
}

}  // namespace

const Asset* Resolution::find(const std::string& id) const {
    const auto it = assets.find(id);
    return it == assets.end() ? nullptr : &it->second;
}

Resolver::Resolver(std::string_view table, const std::vector<SbuiRow>& rows, Entry document, Entry exported, const Sources& sources)
    : table_(table), document_(std::move(document)), exported_(std::move(exported)), sources_(sources) {
    for (const SbuiRow& r : rows) rows_.insert_or_assign(r.dep.id, r);
}

Resolver::Resolver(const Archive& doc, const Sources& sources) : Resolver(kDependencies, rows_of(doc), entry_of(doc.assets), nullptr, sources) {}
Resolver::Resolver(const SbuiArchive& sbui, const Sources& sources) : Resolver(kManifest, sbui.manifest.rows, entry_of(sbui.source.assets), entry_of(sbui.assets), sources) {}

const SbuiRow* Resolver::row(const std::string& id, Findings& d) const {
    const auto it = rows_.find(id);
    if (it != rows_.end()) return &it->second;
    d.error("UNRESOLVED_REFERENCE", table_, "", "'" + id + "' is not in the dependency table");
    return nullptr;
}

std::optional<Asset> Resolver::resolve_one(const std::string& id, Findings& d) const {
    const SbuiRow* r = row(id, d);
    return r == nullptr ? std::nullopt : locate(*r, d);
}

std::optional<Asset> Resolver::resolve(const std::string& id, Findings& d) const {
    const auto warn = [&](std::string message) { d.warning("MISSING_ENTRY", table_, "", std::move(message)); };
    std::string current = id;
    Ids visited{id};
    for (int hop = 0; hop <= kMaxFallbacks; hop++) {
        const SbuiRow* r = row(current, d);
        if (r == nullptr) return std::nullopt;
        if (auto a = locate(*r, d)) return a;
        if (!r->dep.optional) {
            d.error("MISSING_ENTRY", table_, "", "Required dependency '" + current + "' was not found (" + looked_in(*r) + ")" + (current == id ? "" : " while falling back for '" + id + "'"));
            return std::nullopt;
        }
        if (!r->dep.fallback) {
            warn("Optional dependency '" + current + "' was not found and has no fallback; it is left out");
            return std::nullopt;
        }
        const std::string& next = *r->dep.fallback;
        warn("Optional dependency '" + current + "' was not found; using fallback '" + next + "'");
        if (!visited.insert(next).second) {
            d.error("DEPENDENCY_CYCLE", table_, "", "Fallback chain of '" + id + "' loops at '" + next + "'");
            return std::nullopt;
        }
        current = next;
    }
    d.error("LIMIT_EXCEEDED", table_, "", "Fallback chain of '" + id + "' is longer than " + std::to_string(kMaxFallbacks));
    return std::nullopt;
}

Resolution Resolver::resolve_all() const {
    Resolution out;
    for (const auto& [id, r] : rows_) if (auto a = resolve(id, out.findings)) out.assets.emplace(id, std::move(*a));
    return out;
}

std::vector<Asset> Resolver::candidates(const std::string& id) const {
    std::vector<Asset> out;
    const auto it = rows_.find(id);
    if (it == rows_.end() || it->second.dep.embedded()) return out;
    const SbuiRow& r = it->second;
    for (const AssetSource* s : eligible(r)) {
        try {
            if (auto found = s->find(id, r.dep.kind, r.dep.source_hint.value_or(""))) out.push_back(asset_of(r, std::move(*found), s->origin, s->name));
        } catch (const IoFailure&) {  // locate reports it of the source that owns the asset
        }
    }
    return out;
}

std::optional<Asset> Resolver::locate(const SbuiRow& r, Findings& d) const {
    const Dependency& dep = r.dep;
    if (dep.embedded()) {
        auto found = dep.entry ? (exported(r) ? exported_ : document_)(*dep.entry) : std::nullopt;
        if (!found) return std::nullopt;
        Asset a = asset_of(r, std::move(*found), exported(r) ? AssetOrigin::kExport : AssetOrigin::kDocument, exported(r) ? "export" : "document");
        if (a.sha256 == dep.sha256) return a;
        d.error("HASH_MISMATCH", *dep.entry, "", "Embedded snapshot of '" + dep.id + "' does not match its recorded hash");
        return std::nullopt;
    }
    for (const AssetSource* s : eligible(r)) {
        try {
            auto found = s->find(dep.id, dep.kind, dep.source_hint.value_or(""));
            if (!found) continue;
            Asset a = asset_of(r, std::move(*found), s->origin, s->name);
            if (a.sha256 != dep.sha256) {
                d.warning("HASH_MISMATCH", table_, "", "Shared '" + dep.id + "' at " + a.text() + " differs from the recorded hash (the document is behind the shared asset)");
            }
            return a;
        } catch (const IoFailure& e) {
            d.error("MISSING_ENTRY", table_, "", "Cannot read '" + dep.id + "' from " + s->name + ": " + e.what());
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::vector<const AssetSource*> Resolver::eligible(const SbuiRow& r) const {
    std::vector<const AssetSource*> out;
    for (const AssetSource& s : sources_) if (s.pack == r.pack) out.push_back(&s);
    return out;
}

std::string Resolver::looked_in(const SbuiRow& r) const {
    if (r.dep.embedded()) return (exported(r) ? "export entry " : "document entry ") + r.dep.entry.value_or("");
    std::string names;
    for (const AssetSource* s : eligible(r)) names += (names.empty() ? "looked in " : ", ") + s->name;
    if (!names.empty()) return names;
    return r.pack ? "pack '" + *r.pack + "' is not mounted" : "no shared sources are configured";
}

// --- References -------------------------------------------------------------------------------------------

namespace {

// Shows fn every text of a document that is, or may be, the id of a dependency or a reference to a sprite; fn may
// change it. Unknown fields are not looked at: nobody knows what they mean.
class References {
public:
    explicit References(std::function<void(std::string&)> fn) : fn_(std::move(fn)) {}

    void visit(Archive& a) const {
        Content& c = a.document;
        c.root = node(*c.root);
        for (std::string& s : c.style_sheets) fn_(s);
        if (!c.code_behind.empty()) fn_(c.code_behind);
        if (c.component) {
            params(c.component->params);
            for (SignalDef& s : c.component->signals) params(s.args);
        }
        for (auto& [id, s] : a.styles) {
            values(s.variables);
            for (Rule& r : s.rules) values(r.style);
        }
        for (auto& [id, g] : a.graphs) {
            params(g.variables);
            nodes(g.nodes);
            for (GraphFunction& f : g.functions) nodes(f.nodes);
        }
        for (auto& [id, clip] : a.animations) for (AnimTrack& t : clip.tracks) for (AnimKey& k : t.keys) k.value = value(k.value);
        for (Dependency& d : a.dependencies.rows) {
            for (std::string& s : d.requires_ids) fn_(s);
            if (d.fallback) fn_(*d.fallback);
        }
    }

private:
    std::shared_ptr<const Node> node(const Node& n) const {
        auto out = std::make_shared<Node>(n);
        values(out->props);
        values(out->style);
        if (out->instance) {
            fn_(out->instance->component);
            values(out->instance->params);
            for (Override& o : out->instance->overrides) values(o.props), values(o.style);
            for (auto& [slot, content] : out->instance->slots) children(content);
        }
        children(out->children);
        return out;
    }

    void children(NodeList& list) const { for (auto& c : list) c = node(*c); }
    void params(std::vector<Param>& list) const { for (Param& p : list) if (p.default_value) p.default_value = value(*p.default_value); }
    void values(ValueMap& map) const { for (auto& [key, v] : map) v = value(v); }
    void nodes(std::vector<GraphNode>& list) const { for (GraphNode& n : list) values(n.inputs), values(n.props); }

    Value value(const Value& v) const {
        if (const std::string* s = v.string()) {
            std::string out = *s;
            fn_(out);
            if (out != *s) return out;
            const auto ref = parse_sprite_ref(*s);
            if (!ref) return v;
            out = ref->sheet;
            fn_(out);
            return out == ref->sheet ? v : Value(SpriteRef{out, ref->name}.text());
        }
        if (const Array* a = v.array()) {
            Array out = *a;
            for (Value& item : out) item = value(item);
            return out;
        }
        if (const Object* o = v.object()) {
            Object out = *o;
            for (Field& f : out) f.second = value(f.second);
            return out;
        }
        return v;
    }

    std::function<void(std::string&)> fn_;
};

}  // namespace

Ids referenced(const Archive& a) {
    Ids out;
    Archive copy = a;
    References([&](const std::string& s) { if (a.dependencies.find(s) != nullptr) out.insert(s); }).visit(copy);
    return out;
}

SpriteRefs sprite_refs(const Archive& a) {
    SpriteRefs out;
    if (std::ranges::find(a.dependencies.rows, DependencyKind::kSprites, &Dependency::kind) == a.dependencies.rows.end()) return out;
    Archive copy = a;
    References([&](const std::string& s) {
        const auto ref = parse_sprite_ref(s);
        const Dependency* row = ref ? a.dependencies.find(ref->sheet) : nullptr;
        if (row != nullptr && row->kind == DependencyKind::kSprites) out[ref->sheet].insert(ref->name);
    }).visit(copy);
    return out;
}

Ids closure(const Archive& a, const Ids& roots, bool fallbacks) {
    Ids seen;
    std::vector<std::string> todo(roots.begin(), roots.end());
    while (!todo.empty()) {
        const Dependency* row = a.dependencies.find(todo.back());
        todo.pop_back();
        if (row == nullptr || !seen.insert(row->id).second) continue;
        todo.insert(todo.end(), row->requires_ids.begin(), row->requires_ids.end());
        if (fallbacks && row->fallback) todo.push_back(*row->fallback);
    }
    return seen;
}

Ids scripts_mentioning(const Archive& a, const Ids& ids) {
    Ids out;
    for (const auto& [script, source] : a.scripts) if (std::ranges::any_of(ids, [&](const std::string& id) { return source.contains(id); })) out.insert(script);
    return out;
}

Archive remap(const Archive& a, const std::map<std::string, std::string>& renames) {
    Archive out = a;
    if (renames.empty()) return out;
    const auto rename = [&](std::string& s) { if (const auto it = renames.find(s); it != renames.end()) s = it->second; };
    References(rename).visit(out);
    for (Dependency& d : out.dependencies.rows) {
        rename(d.id);
        d.requires_ids = sorted_unique(std::move(d.requires_ids));
    }
    std::ranges::stable_sort(out.dependencies.rows, {}, &Dependency::id);
    return out;
}

// --- Textures ---------------------------------------------------------------------------------------------

SpriteBinding sprite_binding(const std::string& sheet, const std::string* authored, const FindRow& row) {
    const auto is_texture = [&](const std::string& id) {
        const Dependency* r = row(id);
        return r != nullptr && (r->kind == DependencyKind::kTexture || r->kind == DependencyKind::kImage);
    };
    std::vector<std::string> textures;
    if (const Dependency* r = row(sheet)) std::ranges::copy_if(r->requires_ids, std::back_inserter(textures), is_texture);
    const std::string name = "Sprite sheet '" + sheet + "'";
    if (textures.size() == 1) return {textures.front(), {}};
    if (textures.size() > 1) return {{}, name + " requires several textures " + bracketed(textures) + "; it must require exactly one"};
    if (authored != nullptr && is_texture(*authored)) return {*authored, name + " does not require its texture '" + *authored + "'; embedding the sheet would leave it behind"};
    return {{}, name + " requires no texture" + (authored == nullptr ? "" : " and its authored texture '" + *authored + "' is not in the dependency table")};
}

namespace {

std::optional<Size> png_size(const std::string& b) {
    const auto be32 = [&](std::size_t at) {
        uint32_t n = 0;
        for (std::size_t i = at; i < at + 4; i++) n = n << 8U | static_cast<unsigned char>(b[i]);
        return static_cast<int>(n);
    };
    if (b.size() < 24) return std::nullopt;
    const Size s{be32(16), be32(20)};
    return s.width > 0 && s.height > 0 ? std::optional(s) : std::nullopt;
}

// The canvas of an .omt whose layers are all there (libomformat reads the same; it is not part of this library).
std::optional<Size> omt_size(const std::string& bytes) {
    mz_zip_archive zip{};
    if (mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0) == 0) return std::nullopt;
    const std::unique_ptr<mz_zip_archive, decltype(&mz_zip_reader_end)> closing(&zip, &mz_zip_reader_end);
    const auto entry = [&](const std::string& name) {
        std::size_t size = 0;
        const std::unique_ptr<void, decltype(&mz_free)> data(mz_zip_reader_extract_file_to_heap(&zip, name.c_str(), &size, MZ_ZIP_FLAG_CASE_SENSITIVE), &mz_free);
        return data ? std::string(static_cast<const char*>(data.get()), size) : std::string();
    };
    Findings ignored;
    const auto manifest = parse_json(entry("manifest.json"), "", ignored);
    if (!manifest) return std::nullopt;
    RecordReader r(&*manifest, {}, nullptr);
    auto canvas = r.record("canvasSize");
    std::vector<RecordReader> layers = r.records("layers");
    if (!canvas || layers.empty()) return std::nullopt;
    Ids files;
    for (RecordReader& layer : layers) {
        const std::string file = layer.text("dataFile");
        const double opacity = layer.optional_number("opacity", 0, 0, 1);
        if (opacity < 0 || opacity > 1 || !files.insert(file).second || entry(file).empty()) return std::nullopt;
    }
    const double width = canvas->optional_number("width", 0, 0, 0), height = canvas->optional_number("height", 0, 0, 0);
    if (width < 1 || height < 1 || width > INT32_MAX || height > INT32_MAX) return std::nullopt;
    return Size{static_cast<int>(width), static_cast<int>(height)};
}

}  // namespace

std::optional<Size> texture_size(const std::string& bytes, const SizeOf& container) {
    if (bytes.starts_with("\x89PNG\r\n\x1A\n")) return png_size(bytes);
    if (auto size = omt_size(bytes)) return size;
    return container ? container(bytes) : std::nullopt;
}

}  // namespace mason::ui::author
