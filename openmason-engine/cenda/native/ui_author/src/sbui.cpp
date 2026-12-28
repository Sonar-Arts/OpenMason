#include "sbui.hpp"

#include "json.hpp"
#include "omui.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <set>

namespace mason::ui::author {

namespace {

constexpr Version kSchema{1, 0};
constexpr std::size_t kMaxRows = 4096;
constexpr std::string_view kDerived = "derived/", kSource = "source/", kGraphSource = "graph:", kDependencySource = "dependency:";

template <typename T, typename Key>
void sort_by(std::vector<T>& items, Key key) { std::ranges::stable_sort(items, {}, key); }

std::string source_entry(const std::string& document_id) {
    const std::size_t slash = document_id.rfind('/'), colon = document_id.find(':');
    const std::size_t from = std::max(slash == std::string::npos ? 0 : slash + 1, colon == std::string::npos ? 0 : colon + 1);
    return std::string(kSource) + document_id.substr(from) + ".omui";
}

SbuiRow read_row(RecordReader& r) {
    SbuiRow row;
    Dependency& d = row.dep;
    d.id = r.required_text("id");
    d.kind = r.required_enum("kind", DependencyKind::kImage);
    d.version = r.optional_text("version");
    d.sha256 = r.required_text("sha256");
    d.size = r.optional_long("size", 0, 0);
    d.mode = r.required_enum("mode", DependencyMode::kShared);
    row.location = r.optional_enum<AssetLocation>("location");
    d.entry = r.optional_text("entry");
    row.pack = r.optional_text("pack");
    d.requires_ids = sorted_unique(r.texts("requires"));
    d.optional = r.flag("optional", false);
    d.fallback = r.optional_text("fallback");
    d.license = r.optional_text("license");
    d.unknown = r.unknown();
    return row;
}

Value write_row(const SbuiRow& row, Form form) {
    const Dependency& d = row.dep;
    RecordWriter w(form);
    w.put("id", d.id).put("kind", word(d.kind)).text("version", d.version).put("sha256", d.sha256).put_unless("size", static_cast<double>(d.size), 0.0).put("mode", word(d.mode));
    if (row.location) w.put("location", word(*row.location));
    return w.text("entry", d.entry).text("pack", row.pack).texts("requires", d.requires_ids).put_unless("optional", d.optional, false)
        .text("fallback", d.fallback).text("license", d.license).unknown(d.unknown).build();
}

// --- Requirements of everything inside --------------------------------------------------------------------

Requirements union_of(const std::vector<const Requirements*>& docs, Findings& d) {
    Requirements out;
    out.ui_api = 0;
    std::vector<HostRequirement> apis, providers;
    for (const Requirements* r : docs) {
        out.ui_api = std::max(out.ui_api, r->ui_api);
        if (r == docs.front()) out.layout_semantics = r->layout_semantics;
        else if (out.layout_semantics != r->layout_semantics) {
            d.error("INCONSISTENT_MANIFEST", kManifest, "/layoutSemantics", "Embedded documents mix layout semantics '" + out.layout_semantics + "' and '" + r->layout_semantics + "'");
        }
        out.features.insert(out.features.end(), r->features.begin(), r->features.end());
        apis.insert(apis.end(), r->host_apis.begin(), r->host_apis.end());
        providers.insert(providers.end(), r->providers.begin(), r->providers.end());
    }
    out.features = sorted_unique(std::move(out.features));
    out.host_apis = merged_hosts(apis);
    out.providers = merged_hosts(providers);
    return out;
}

void check_covered(const Requirements& need, const Requirements& declared, Findings& d) {
    const auto error = [&](std::string_view p, const std::string& message) { d.error("INCONSISTENT_MANIFEST", kManifest, p, message); };
    if (declared.ui_api < need.ui_api) error("/uiApi", "Declares ui API " + std::to_string(declared.ui_api) + " < " + std::to_string(need.ui_api));
    if (declared.layout_semantics != need.layout_semantics) error("/layoutSemantics", "Does not match the embedded documents");
    for (const std::string& f : need.features) if (!std::ranges::binary_search(declared.features, f)) error("/requires", "Missing required feature '" + f + "'");
    const auto hosts = [&](const std::vector<HostRequirement>& wanted, const std::vector<HostRequirement>& have, std::string_view p) {
        for (const HostRequirement& n : wanted) {
            const auto h = std::ranges::find(have, n.id, &HostRequirement::id);
            if (h == have.end() || h->version < n.version || (h->optional && !n.optional)) {
                error(p, "Does not declare " + n.id + " v" + std::to_string(n.version) + (n.optional ? "" : " (required)"));
            }
        }
    };
    hosts(need.host_apis, declared.host_apis, "/hostApis");
    hosts(need.providers, declared.providers, "/providers");
}

// The component documents that travel along, by dependency id. All of them inflate within one budget.
Parts<Archive> components(const SbuiArchive& a, const Limits& limits, Findings& d) {
    int64_t remaining = limits.total_bytes;
    Parts<Archive> out;
    std::map<std::string, std::optional<Archive>> parsed;
    for (const SbuiRow& row : a.manifest.rows) {
        const Dependency& dep = row.dep;
        if (dep.kind != DependencyKind::kComponent || !dep.embedded() || !row.location || !dep.entry || a.source.dependencies.find(dep.id) == nullptr) continue;
        const auto [known, fresh] = parsed.try_emplace(std::string(word(*row.location)) + ":" + *dep.entry);
        const ByteMap& assets = *row.location == AssetLocation::kSource ? a.source.assets : a.assets;
        if (const auto bytes = assets.find(*dep.entry); fresh && bytes != assets.end()) {
            try {
                const Limits budget = limits.with_remaining(remaining);
                Findings nested;
                const Entries raw = read_zip(bytes->second.text(), budget, nested, "Cannot open embedded component");
                remaining -= raw.total_size();
                known->second = read_omui(raw, budget).archive;
            } catch (const FormatError& e) {
                d.error("INVALID_VALUE", *dep.entry, "", "Embedded component '" + dep.id + "' is invalid");
                d.add(e.findings);
            }
        }
        if (known->second) out.emplace(dep.id, *known->second);
    }
    return out;
}

std::optional<std::string> current_hash(const SbuiArchive& a, const Entries& source, std::string_view of) {
    if (of.starts_with(kGraphSource)) {
        const Bytes* graph = source.find(graph_entry(of.substr(kGraphSource.size())));
        return graph == nullptr ? std::nullopt : std::optional(graph->sha256());
    }
    if (of.starts_with(kDependencySource)) {
        const SbuiRow* row = a.manifest.find(of.substr(kDependencySource.size()));
        return row == nullptr ? std::nullopt : std::optional(row->dep.sha256);
    }
    return std::nullopt;
}

class Validator {
public:
    Validator(const SbuiArchive& a, const Entries& source, const SbuiOptions& options, Findings& d) : a_(a), m_(a.manifest), source_(source), options_(options), d_(d) {}

    std::vector<DerivedEntry> run() {
        const Manifest& src = a_.source.manifest;
        if (!is_logical_id(m_.asset_id)) error("INVALID_ID", "/assetId", "Invalid asset id '" + m_.asset_id + "'");
        if (m_.entry != src.document_id) error("INCONSISTENT_MANIFEST", "/entry", "Entry '" + m_.entry + "' is not the embedded document '" + src.document_id + "'");
        if (!m_.source.entry.starts_with(kSource) || !m_.source.entry.ends_with(".omui")) error("INVALID_VALUE", "/source/entry", "Source must be source/<name>.omui");
        if (m_.source.schema != src.schema) error("INCONSISTENT_MANIFEST", "/source/schemaVersion", "Does not match the embedded OMUI");
        if (digest(source_) != m_.source.digest) d_.error("HASH_MISMATCH", m_.source.entry, "", "Embedded OMUI does not match the recorded digest");
        std::vector<std::string> names{std::string(kManifest), m_.source.entry};
        for (const ByteMap* m : {&a_.assets, &a_.derived, &a_.extra}) for (const auto& [name, bytes] : *m) names.push_back(name);
        check_paths(names, d_);
        rows();
        for (const auto& [entry, bytes] : a_.assets) if (!collected_.contains(entry)) d_.warning("ORPHAN_ENTRY", entry, "", "No dependency row references this asset; preserved");
        const Parts<Archive> inside = components(a_, options_.limits, d_);
        std::vector<const Requirements*> docs{&src};
        for (const SbuiRow& row : m_.rows) if (const auto c = inside.find(row.dep.id); c != inside.end()) docs.push_back(&c->second.manifest);
        check_covered(union_of(docs, d_), m_, d_);
        check_features(m_.features, d_);
        check_component_cycles(a_.source, [&](const std::string& id) {
            const auto c = inside.find(id);
            return c == inside.end() ? nullptr : &c->second;
        }, d_);
        return derived();
    }

private:
    void error(std::string_view code, const std::string& p, std::string message) { d_.error(code, kManifest, p, std::move(message)); }

    void rows() {
        std::set<std::string, std::less<>> seen;
        for (std::size_t i = 0; i < m_.rows.size(); i++) {
            const SbuiRow& row = m_.rows[i];
            const Dependency& dep = row.dep;
            const std::string p = "/dependencies/" + std::to_string(i);
            if (!seen.insert(dep.id).second) {
                error("DUPLICATE_ID", p + "/id", "'" + dep.id + "' has more than one resolution row");
                continue;
            }
            const Dependency* origin = a_.source.dependencies.find(dep.id);
            if (origin == nullptr) {
                error("INCONSISTENT_MANIFEST", p, "'" + dep.id + "' is not a dependency of the source");
                continue;
            }
            if (dep.kind != origin->kind || dep.version != origin->version || dep.requires_ids != origin->requires_ids || dep.optional != origin->optional
                || dep.fallback != origin->fallback || dep.license != origin->license) {
                error("INCONSISTENT_MANIFEST", p, "'" + dep.id + "' disagrees with its source row");
            }
            if (origin->embedded()) {
                if (!dep.embedded() || row.location != AssetLocation::kSource || origin->entry != dep.entry || origin->sha256 != dep.sha256) {
                    error("INCONSISTENT_MANIFEST", p, "Source-embedded '" + dep.id + "' must resolve to its source entry with the same hash");
                }
            } else if (!dep.embedded()) {
                if (row.location || dep.entry) error("INVALID_VALUE", p, "Shared rows have no location or entry");
                if (dep.sha256 != origin->sha256 || dep.size != origin->size) error("INCONSISTENT_MANIFEST", p, "Shared '" + dep.id + "' hash/size differs from the source");
            } else if (row.location != AssetLocation::kSbui || !dep.entry || !dep.entry->starts_with(kAssets)) {
                error("INVALID_VALUE", p, "Collected rows live under the SBUI's assets/");
            } else {
                collected_.insert(*dep.entry);
                const auto bytes = a_.assets.find(*dep.entry);
                if (bytes == a_.assets.end()) error("MISSING_ENTRY", p + "/entry", "Collected snapshot '" + *dep.entry + "' is missing");
                else if (bytes->second.sha256() != dep.sha256) d_.error("HASH_MISMATCH", *dep.entry, "", "Bytes do not match the hash recorded for '" + dep.id + "'");
            }
        }
        for (const Dependency& origin : a_.source.dependencies.rows) {
            if (!seen.contains(origin.id)) error("INCONSISTENT_MANIFEST", "/dependencies", "Source dependency '" + origin.id + "' has no resolution row");
        }
    }

    std::vector<DerivedEntry> derived() {
        std::vector<DerivedEntry> stale;
        std::set<std::string, std::less<>> listed;
        for (std::size_t i = 0; i < m_.derived.size(); i++) {
            const DerivedEntry& x = m_.derived[i];
            const std::string p = "/derived/" + std::to_string(i);
            listed.insert(x.entry);
            if (!x.entry.starts_with(kDerived)) {
                error("INVALID_VALUE", p + "/entry", "Derived caches live under derived/");
                continue;
            }
            const auto bytes = a_.derived.find(x.entry);
            if (bytes == a_.derived.end()) {
                error("MISSING_ENTRY", p + "/entry", "Derived cache '" + x.entry + "' is missing");
                continue;
            }
            if (bytes->second.sha256() != x.sha256) d_.error("HASH_MISMATCH", x.entry, "", "Derived bytes do not match their recorded hash");
            const auto current = current_hash(a_, source_, x.source);
            if (!current) {
                error("UNRESOLVED_REFERENCE", p + "/source", "No source '" + x.source + "'");
                continue;
            }
            const auto compiler = options_.compiler_versions.find(x.kind);
            const bool changed = *current != x.source_sha256;
            if (!changed && (compiler == options_.compiler_versions.end() || compiler->second == x.compiler_version)) continue;
            stale.push_back(x);
            const std::string why = changed ? "its source changed" : "compiler " + x.compiler + " is now " + compiler->second + ", cache built by " + x.compiler_version;
            if (options_.reject_stale) d_.error("STALE_DERIVED", x.entry, "", "Stale derived cache: " + why);
            else d_.warning("STALE_DERIVED", x.entry, "", "Stale derived cache (rebuild): " + why);
        }
        for (const auto& [entry, bytes] : a_.derived) if (!listed.contains(entry)) d_.warning("ORPHAN_ENTRY", entry, "", "Derived entry not listed in the manifest; preserved");
        return stale;
    }

    const SbuiArchive& a_;
    const SbuiManifest& m_;
    const Entries& source_;
    const SbuiOptions& options_;
    Findings& d_;
    std::set<std::string, std::less<>> collected_;
};

ReadSbui read_entries(const Entries& entries, const SbuiOptions& options, Findings d) {
    const Bytes* manifest = entries.find(kManifest);
    if (manifest == nullptr) d.error("MISSING_ENTRY", kManifest, "", "Required entry is missing");
    else if (static_cast<int64_t>(manifest->size()) > options.limits.json_bytes) d.error("LIMIT_EXCEEDED", kManifest, "", "Manifest is too large");
    d.throw_if_errors("Cannot read SBUI manifest");
    const Value json = read_json_entry(entries, kManifest, options.limits, d, "Cannot read SBUI manifest");
    const Version version = manifest_version(json, "sbui", d, "Cannot read SBUI manifest");
    if (version.major != kSchema.major) {
        d.error("UNSUPPORTED_SCHEMA_VERSION", kManifest, "/schemaVersion", "SBUI schema " + version.text() + " is not readable by this " + kSchema.text()
                + " reader; re-export from the embedded source");
    } else if (version.minor > kSchema.minor) {
        d.warning("NEWER_MINOR_VERSION", kManifest, "/schemaVersion", "SBUI schema " + version.text() + " is newer than " + kSchema.text() + "; unknown optional data is preserved");
    }
    d.throw_if_errors("Unsupported SBUI schema");
    ReadSbui out;
    SbuiArchive& a = out.archive;
    RecordReader r(&json, kManifest, &d);
    a.manifest = read_sbui_manifest(r);
    d.throw_if_errors("Malformed SBUI manifest");
    const std::string& source_name = a.manifest.source.entry;
    const Bytes* source = entries.find(source_name);
    if (source == nullptr) d.error("MISSING_ENTRY", source_name, "", "Embedded source OMUI is missing");
    d.throw_if_errors("Incomplete SBUI archive");

    // One budget for the whole export: what is nested inflates within what the outer archive left over, so that nesting
    // cannot multiply the bound.
    int64_t remaining = options.limits.total_bytes - entries.total_size();
    Entries source_entries;
    try {
        const Limits inner = options.limits.with_remaining(remaining);
        Findings nested;
        source_entries = read_zip(source->text(), inner, nested, "Cannot open embedded OMUI");
        remaining -= source_entries.total_size();
        ReadArchive read = read_omui(source_entries, inner);
        a.source = std::move(read.archive);
        d.add(read.findings);
    } catch (const FormatError& e) {
        d.error("INVALID_VALUE", source_name, "", "Embedded source OMUI is invalid");
        d.add(e.findings);
        throw FormatError("Invalid SBUI source", d);
    }
    a.source_bytes = *source;
    for (const auto& [name, bytes] : entries) {
        if (name == kManifest || name == source_name) continue;
        if (name.starts_with(kAssets)) a.assets.emplace(name, bytes);
        else if (name.starts_with(kDerived)) a.derived.emplace(name, bytes);
        else {
            d.info("UNKNOWN_ENTRY", name, "", "Unrecognized entry preserved verbatim");
            a.extra.emplace(name, bytes);
        }
    }
    SbuiOptions budgeted = options;
    budgeted.limits = options.limits.with_remaining(remaining);
    out.stale = Validator(a, source_entries, budgeted, d).run();
    d.throw_if_errors("Invalid SBUI archive");
    out.findings = std::move(d);
    return out;
}

// A row's unknown fields cannot take a name the SBUI row uses itself.
ValueMap row_unknown(const Dependency& dep) {
    static constexpr std::string_view kFields[] = {"id", "kind", "version", "sha256", "size", "mode", "location", "entry", "pack", "requires", "optional", "fallback", "license"};
    ValueMap out = dep.unknown;
    std::erase_if(out, [](const auto& f) { return std::ranges::find(kFields, f.first) != std::end(kFields); });
    return out;
}

SbuiRow exported_row(const Dependency& dep, const ExportOptions& options, ByteMap& assets, Findings& d) {
    SbuiRow row{dep, std::nullopt, std::nullopt};
    row.dep.source_hint.reset();
    row.dep.unknown = row_unknown(dep);
    if (dep.embedded()) {
        row.location = AssetLocation::kSource;
        return row;
    }
    row.dep.entry.reset();
    const auto bytes = options.collected.find(dep.id);
    if (bytes == options.collected.end()) {
        if (options.collect_all && !dep.optional) d.error("MISSING_ENTRY", "", "", "Collect-all export is missing required dependency '" + dep.id + "'");
        if (const auto pack = options.packs.find(dep.id); pack != options.packs.end()) row.pack = pack->second;
        return row;
    }
    if ((dep.kind == DependencyKind::kFont || dep.kind == DependencyKind::kSound) && !dep.license) {
        d.error("MISSING_FIELD", kDependencies, "", "Cannot redistribute '" + dep.id + "' without licence provenance");
    }
    if (bytes->second.sha256() != dep.sha256) {
        d.warning("HASH_MISMATCH", "", "", "Shared '" + dep.id + "' changed since the document last recorded it; the export snapshots the current bytes");
    }
    const std::string entry = collected_entry(dep);
    if (const std::string problem = path_problem(entry); !problem.empty()) d.error("UNSAFE_ENTRY_PATH", entry, "", "Cannot collect '" + dep.id + "': " + problem);
    for (const auto& [other, b] : assets) {
        if (collision_key(other) == collision_key(entry)) d.error("DUPLICATE_ENTRY", entry, "", "Collected '" + dep.id + "' and another dependency both collect to '" + other + "'");
    }
    assets.insert_or_assign(entry, bytes->second);
    row.dep.sha256 = bytes->second.sha256();
    row.dep.size = static_cast<int64_t>(bytes->second.size());
    row.dep.mode = DependencyMode::kEmbedded;
    row.dep.entry = entry;
    row.location = AssetLocation::kSbui;
    return row;
}

}  // namespace

std::string free_entry(const std::string& entry, const NameKeys& taken) {
    if (!name_clashes(entry, taken)) return entry;
    const std::size_t slash = entry.rfind('/'), dot = entry.rfind('.');
    const std::size_t end = dot != std::string::npos && dot > slash + 1 ? dot : entry.size();
    const bool blocked = file_on_path(collision_key(entry), taken);
    const std::size_t first = entry.find('/') + 1;
    // Every candidate is another one, so that one of these is free, unless the first folder itself is a file.
    for (std::size_t n = 2; n <= taken.size() + 2; n++) {
        const std::string number = "~" + std::to_string(n);
        const std::string candidate = blocked ? entry.substr(0, first) + "collected" + number + "/" + entry.substr(first) : entry.substr(0, end) + number + entry.substr(end);
        if (!name_clashes(candidate, taken)) return candidate;
    }
    throw std::invalid_argument("No free entry name for '" + entry + "'");
}

const SbuiRow* SbuiManifest::find(std::string_view id) const {
    const auto it = std::ranges::find(rows, id, [](const SbuiRow& r) -> std::string_view { return r.dep.id; });
    return it == rows.end() ? nullptr : &*it;
}

std::vector<HostRequirement> merged_hosts(const std::vector<HostRequirement>& all) {
    std::map<std::string, HostRequirement> out;
    for (const HostRequirement& h : all) {
        const auto [it, added] = out.try_emplace(h.id, HostRequirement{h.id, h.version, h.optional});
        if (added) continue;
        it->second.version = std::max(it->second.version, h.version);
        it->second.optional = it->second.optional && h.optional;
    }
    std::vector<HostRequirement> list;
    for (auto& [id, h] : out) list.push_back(std::move(h));
    return list;
}

SbuiManifest read_sbui_manifest(RecordReader& r) {
    SbuiManifest m;
    r.raw("format");
    m.schema = parse_version(r.required_text("schemaVersion")).value_or(kSchema);
    m.asset_id = r.required_text("assetId");
    m.entry = r.required_text("entry");
    if (auto s = r.record("source")) {
        const auto version = parse_version(s->required_text("schemaVersion"));
        if (!version) s->error("INVALID_VALUE", "schemaVersion", "Expected \"MAJOR.MINOR\"");
        m.source = {s->required_text("entry"), s->required_text("digest"), version.value_or(kSchema), s->unknown()};
    } else {
        r.missing("source");
    }
    m.ui_api = r.required_int("uiApi", 0, kMaxVersion);
    m.layout_semantics = r.required_text("layoutSemantics");
    m.features = sorted_unique(r.texts("requires"));
    m.host_apis = read_hosts(r, "hostApis");
    m.providers = read_hosts(r, "providers");
    std::vector<RecordReader> rows = r.records("dependencies"), derived = r.records("derived");
    if (r.reports() && (rows.size() > kMaxRows || derived.size() > kMaxRows)) {
        r.error("LIMIT_EXCEEDED", {}, "More than " + std::to_string(kMaxRows) + " rows");
        rows.clear(), derived.clear();
    }
    for (RecordReader& row : rows) m.rows.push_back(read_row(row));
    for (RecordReader& x : derived) {
        m.derived.push_back({x.required_text("entry"), x.required_enum("kind", DerivedKind::kGraphLua), x.required_text("source"), x.required_text("sourceSha256"),
                             x.required_text("sha256"), x.required_text("compiler"), x.required_text("compilerVersion"), x.unknown()});
    }
    sort_by(m.rows, [](const SbuiRow& row) -> const std::string& { return row.dep.id; });
    sort_by(m.derived, &DerivedEntry::entry);
    m.unknown = r.unknown();
    return m;
}

Value value_of(const DerivedEntry& x, Form form) {
    return RecordWriter(form).put("entry", x.entry).put("kind", word(x.kind)).put("source", x.source).put("sourceSha256", x.source_sha256).put("sha256", x.sha256)
        .put("compiler", x.compiler).put("compilerVersion", x.compiler_version).unknown(x.unknown).build();
}

Value write_sbui_manifest(const SbuiManifest& m, Form form) {
    const auto host = [form](const HostRequirement& h) { return write_host(h, form); };
    RecordWriter w(form);
    if (form == Form::kCanonical) w.put("format", "sbui");
    return w.put("schemaVersion", m.schema.text()).put("assetId", m.asset_id).put("entry", m.entry)
        .put("source", RecordWriter(form).put("entry", m.source.entry).put("digest", m.source.digest).put("schemaVersion", m.source.schema.text()).unknown(m.source.unknown).build())
        .put("uiApi", m.ui_api).put("layoutSemantics", m.layout_semantics).texts("requires", m.features).list("hostApis", m.host_apis, host)
        .list("providers", m.providers, host).list("dependencies", m.rows, [form](const SbuiRow& row) { return write_row(row, form); })
        .list("derived", m.derived, [form](const DerivedEntry& x) { return value_of(x, form); }).unknown(m.unknown).build();
}

SbuiArchive sbui_from(const Value& v) {
    SbuiArchive a;
    RecordReader manifest(v.field("manifest"), {}, nullptr);
    a.manifest = read_sbui_manifest(manifest);
    if (const Value* source = v.field("source")) a.source = archive_from(*source);
    if (const Value* bytes = v.field("sourceBytes"); bytes != nullptr && bytes->string() != nullptr) a.source_bytes = Bytes(*bytes->string());
    a.assets = bytes_from(v.field("assets"));
    a.derived = bytes_from(v.field("derived"));
    a.extra = bytes_from(v.field("extraEntries"));
    return a;
}

Value value_of(const SbuiArchive& a) {
    return Object{{"manifest", write_sbui_manifest(a.manifest, Form::kFull)}, {"source", value_of(a.source)}, {"sourceBytes", a.source_bytes.text()},
                  {"assets", value_of(a.assets)}, {"derived", value_of(a.derived)}, {"extraEntries", value_of(a.extra)}};
}

ReadSbui read_sbui(std::string_view bytes, const SbuiOptions& options) {
    Findings d;
    const Entries entries = read_zip(bytes, options.limits, d, "Cannot open SBUI archive");
    return read_entries(entries, options, std::move(d));
}

ReadSbui read_sbui(const Entries& entries, const SbuiOptions& options) { return read_entries(entries, options, {}); }

Entries sbui_entries(const SbuiArchive& a) {
    Findings d;
    Entries source;
    try {
        source = read_zip(a.source_bytes.text(), {}, d, "Refusing to write an invalid SBUI export");
    } catch (const FormatError&) {  // d has the reasons; what follows from them is reported with them
    }
    Validator(a, source, {}, d).run();
    d.throw_if_errors("Refusing to write an invalid SBUI export");
    Entries out;
    out.put(std::string(kManifest), Bytes(write_json(write_sbui_manifest(a.manifest))));
    out.put(a.manifest.source.entry, a.source_bytes);
    for (const ByteMap* m : {&a.assets, &a.derived}) for (const auto& [name, bytes] : *m) out.put(name, bytes);
    for (const auto& [name, bytes] : a.extra) out.put_absent(name, bytes);
    try {
        read_sbui(out, {});
    } catch (const FormatError& e) {
        throw FormatError("Refusing to write an SBUI export the reader could not reopen", e.findings);
    }
    return out;
}

std::string write_sbui(const SbuiArchive& a) { return checked_size(write_zip(sbui_entries(a)), "SBUI"); }

std::string collected_entry(const Dependency& dep) {
    std::string path = dep.id;
    std::ranges::replace(path, ':', '/');
    const std::string_view hint = dep.source_hint ? std::string_view(*dep.source_hint) : std::string_view();
    const std::string_view file = hint.substr(hint.rfind('/') + 1);  // npos + 1 is 0
    const std::size_t dot = file.rfind('.');
    return std::string(kAssets) + path + (dot == std::string_view::npos || dot == 0 ? "" : std::string(file.substr(dot)));
}

Exported export_sbui(const Archive& source, const ExportOptions& options) {
    Findings d;
    const Entries source_entries = omui_entries(source);
    Exported out;
    SbuiArchive& a = out.archive;
    a.source = source;
    a.source_bytes = Bytes(write_zip(source_entries));
    SbuiManifest& m = a.manifest;
    static_cast<Requirements&>(m) = source.manifest;
    m.asset_id = options.asset_id.value_or(source.manifest.document_id);
    m.entry = source.manifest.document_id;
    m.source = {source_entry(source.manifest.document_id), digest(source_entries), source.manifest.schema};
    for (const Dependency& dep : source.dependencies.rows) m.rows.push_back(exported_row(dep, options, a.assets, d));
    for (const auto& [id, bytes] : options.collected) if (source.dependencies.find(id) == nullptr) d.error("UNRESOLVED_REFERENCE", "", "", "Collected '" + id + "' is not a dependency of the document");
    d.throw_if_errors("Export blocked");
    std::vector<DerivedEntry> derived;
    for (const DerivedInput& in : options.derived) {
        const std::string entry = std::string(kDerived) + in.name, problem = path_problem(entry);
        const auto hash = current_hash(a, source_entries, in.source);
        if (!problem.empty() || !hash) {
            d.error("INVALID_VALUE", entry, "", !problem.empty() ? problem : "No source '" + in.source + "'");
            continue;
        }
        a.derived.insert_or_assign(entry, in.bytes);
        derived.push_back({entry, in.kind, in.source, *hash, in.bytes.sha256(), in.compiler, in.compiler_version});
    }
    d.throw_if_errors("Export blocked");
    // What every component document that travels along needs too.
    const Parts<Archive> inside = components(a, {}, d);
    std::vector<const Requirements*> docs{&source.manifest};
    for (const auto& [id, c] : inside) docs.push_back(&c.manifest);
    const Requirements all = union_of(docs, d);
    d.throw_if_errors("Export blocked");
    static_cast<Requirements&>(m) = all;
    m.derived = std::move(derived);
    sort_by(m.derived, &DerivedEntry::entry);
    Validator(a, source_entries, {}, d).run();
    d.throw_if_errors("Export blocked");
    out.findings = std::move(d);
    return out;
}

Imported import_editable(const SbuiArchive& sbui) {
    Imported out{sbui.source, {}};
    Array collected;
    for (const SbuiRow& row : sbui.manifest.rows) {
        if (row.location != AssetLocation::kSbui) continue;
        if (const auto bytes = sbui.assets.find(row.dep.entry.value_or("")); bytes != sbui.assets.end()) out.collected.emplace(row.dep.id, bytes->second);
        collected.push_back(Object{{"id", row.dep.id}, {"sha256", row.dep.sha256}});
    }
    Object provenance{{"importedFrom", sbui.manifest.asset_id}, {"sbuiSchemaVersion", sbui.manifest.schema.text()}, {"sourceDigest", sbui.manifest.source.digest}};
    if (!collected.empty()) provenance.emplace_back("collected", std::move(collected));
    out.document.editor.insert_or_assign("editor/provenance.json", Bytes(write_json(provenance)));
    return out;
}

Imported import_portable(const SbuiArchive& sbui) {
    Imported out = import_editable(sbui);
    NameKeys taken;
    for (const auto& [entry, bytes] : out.document.assets) taken.insert(collision_key(entry));
    for (Dependency& dep : out.document.dependencies.rows) {
        const auto bytes = out.collected.find(dep.id);
        if (bytes == out.collected.end()) continue;
        const std::string entry = free_entry(*sbui.manifest.find(dep.id)->dep.entry, taken);
        taken.insert(collision_key(entry));
        out.document.assets.insert_or_assign(entry, bytes->second);
        dep.sha256 = bytes->second.sha256();
        dep.size = static_cast<int64_t>(bytes->second.size());
        dep.mode = DependencyMode::kEmbedded;
        dep.entry = entry;
    }
    Findings d;
    validate(out.document, d);
    d.throw_if_errors("Portable import of '" + sbui.manifest.asset_id + "' is not a valid document");
    return out;
}

}  // namespace mason::ui::author
