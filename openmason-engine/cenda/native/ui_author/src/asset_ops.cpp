// Assets of documents, as operations. Sources come as [{name, origin, packId}]; what they hold is asked for (`find`).
#include "asset_edits.hpp"
#include "export_plan.hpp"
#include "ops.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

std::vector<std::string> texts(const Value& v) {
    std::vector<std::string> out;
    if (const Array* all = v.array()) for (const Value& s : *all) if (s.string() != nullptr) out.push_back(*s.string());
    return out;
}

Ids ids(const Value& v) {
    const std::vector<std::string> all = texts(v);
    return {all.begin(), all.end()};
}

Parts<std::string> text_map(const Value* v) {
    Parts<std::string> out;
    if (v != nullptr && v->object() != nullptr) for (const auto& [key, s] : *v->object()) if (s.string() != nullptr) out.emplace(key, *s.string());
    return out;
}

std::optional<Bytes> bytes_in(const Value& v, std::string_view key) {
    const Value* b = v.field(key);
    return b == nullptr || b->string() == nullptr ? std::nullopt : std::optional(Bytes(*b->string()));
}

// An answer is {location, bytes}, {location, sha256} from who keeps the bytes, or {failed: why}.
Sources sources_from(const Value& v, const Ask& ask) {
    Sources out;
    const Array* all = v.array();
    if (all == nullptr) return out;
    for (const Value& s : *all) {
        RecordReader r(&s, {}, nullptr);
        const auto find = [&ask, index = static_cast<double>(out.size())](const std::string& id, DependencyKind kind, const std::string& hint) -> std::optional<Found> {
            const Value answer = ask("find", Array{index, id, word(kind), optional_text(hint)});
            if (answer.is_null()) return std::nullopt;
            RecordReader a(&answer, {}, nullptr);
            if (const auto why = a.optional_text("failed")) throw IoFailure(*why);
            return Found{bytes_in(answer, "bytes").value_or(Bytes()), a.text("location"), a.text("sha256")};
        };
        out.push_back({r.text("name"), r.required_enum("origin", AssetOrigin::kProject), r.optional_text("packId"), find});
    }
    return out;
}

SizeOf container_from(const Ask& ask) {
    return [&ask](const std::string& bytes) -> std::optional<Size> {
        const Value answer = ask("texture_size", bytes);
        const Array* size = answer.array();
        if (size == nullptr || size->size() != 2) return std::nullopt;
        const auto n = [&](std::size_t i) { return (*size)[i].number() == nullptr ? 0 : static_cast<int>(*(*size)[i].number()); };
        return Size{n(0), n(1)};
    };
}

// {root, folder, containers}
Project project_from(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    return {ProjectFolder(path_from(r.text("root"))), r.text("folder"), {r.texts("containers")}};
}

// {table, rows: [a dependency with its placement, and a pack], document: {entry: sha256}, exported: {entry: sha256}}
Resolver resolver_from(const Value& v, const Sources& sources) {
    const auto entries = [&](std::string_view key) -> Resolver::Entry {
        return [hashes = text_map(v.field(key))](const std::string& entry) -> std::optional<Found> {
            const auto it = hashes.find(entry);
            return it == hashes.end() ? std::nullopt : std::optional(Found{Bytes(), entry, it->second});
        };
    };
    RecordReader r(&v, {}, nullptr);
    const std::vector<SbuiRow> rows = r.list("rows", [](RecordReader& row) {
        SbuiRow out;
        const std::string placement = row.text("placement");
        out.pack = row.optional_text("pack");
        out.dep = read_dependency(row);
        if (placement != "SHARED") out.dep.mode = DependencyMode::kEmbedded;
        if (placement == "EXPORT") out.location = AssetLocation::kSbui;
        return out;
    });
    return {r.text("table"), rows, entries("document"), entries("exported"), sources};
}

Value value_of(const Asset& a) {
    return Object{{"id", a.id}, {"kind", word(a.kind)}, {"sha256", a.sha256}, {"origin", word(a.origin)}, {"source", a.source}, {"location", a.location}};
}

Value value_of(const Size& s) {
    Array out;
    out.push_back(s.width), out.push_back(s.height);
    return out;
}

Value value_of(const ProjectWrite& w) {
    Object out{{"path", w.path}};
    if (w.previous) out.emplace_back("previous", w.previous->text());
    if (w.next) out.emplace_back("next", w.next->text());
    return out;
}

Value value_of(const AssetEdit& e, bool with_before = false) {
    Array writes;
    for (const ProjectWrite& w : e.writes) writes.push_back(value_of(w));
    Object out{{"label", e.label}, {"after", author::value_of(e.after)}, {"writes", std::move(writes)}, {"diagnostics", author::value_of(e.findings)}};
    if (with_before) out.emplace_back("before", author::value_of(e.before));
    return out;
}

ExportRequest request_from(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    return {r.text("mode") == "COLLECT_ALL", text_map(v.field("packs"))};
}

// The collected assets by id only: the caller has their bytes.
Value value_of(const ExportPlan& p) {
    Array items, apis, providers, collected;
    for (const PlanItem& i : p.items) items.push_back(write_plan_item(i, Form::kFull));
    for (const HostRequirement& h : p.host_apis) apis.push_back(write_host(h, Form::kFull));
    for (const HostRequirement& h : p.providers) providers.push_back(write_host(h, Form::kFull));
    for (const auto& [id, bytes] : p.collected) collected.push_back(id);
    Object packs;
    for (const auto& [id, pack] : p.packs) packs.emplace_back(id, pack);
    return Object{{"documentId", p.document_id}, {"items", std::move(items)}, {"hostApis", std::move(apis)}, {"providers", std::move(providers)},
                  {"collected", std::move(collected)}, {"packs", std::move(packs)}, {"diagnostics", author::value_of(p.findings)}, {"report", export_report(p)}};
}

std::vector<DerivedInput> derived_from(const Value& v) {
    const Value holder(Object{{"derived", v}});
    RecordReader r(&holder, {}, nullptr);
    return r.list("derived", [](RecordReader& d) {
        return DerivedInput{d.text("name"), d.required_enum("kind", DerivedKind::kGraphLua), d.text("source"), Bytes(d.text("bytes")), d.text("compiler"), d.text("compilerVersion")};
    });
}

}  // namespace

void add_asset_ops(Ops& ops) {
    // --- Resolution ---
    ops["asset_resolve"] = [](const Args& a) -> Value {  // table, sources, ids, without fallbacks? -> {assets: {id: asset}, diagnostics}
        const Sources sources = sources_from(a.at(1), a.ask);
        const Resolver resolver = resolver_from(a.at(0), sources);
        Findings d;
        Object assets;
        for (const std::string& id : ids(a.at(2))) if (const auto found = a.flag(3) ? resolver.resolve_one(id, d) : resolver.resolve(id, d)) assets.emplace_back(id, value_of(*found));
        return Object{{"assets", std::move(assets)}, {"diagnostics", author::value_of(d)}};
    };
    ops["asset_candidates"] = [](const Args& a) -> Value {  // table, sources, id -> [asset]
        const Sources sources = sources_from(a.at(1), a.ask);
        Array out;
        for (const Asset& found : resolver_from(a.at(0), sources).candidates(a.text(2))) out.push_back(value_of(found));
        return out;
    };
    ops["asset_file"] = [](const Args& a) -> Value {  // id, kind, hint, containers -> its name by convention
        return AssetNames{texts(a.at(3))}.file(a.text(0), from_word<DependencyKind>(a.text(1)).value_or(DependencyKind::kImage), a.text(2));
    };
    ops["asset_references"] = [](const Args& a) -> Value { return text_list(referenced(archive_from(a.at(0)))); };
    ops["asset_reachable"] = [](const Args& a) -> Value { return text_list(closure(archive_from(a.at(0)), ids(a.at(1)), true)); };  // document, ids
    ops["texture_size"] = [](const Args& a) -> Value {
        const auto size = texture_size(a.text(0), container_from(a.ask));
        return size ? value_of(*size) : Value();
    };
    ops["sprite_binding"] = [](const Args& a) -> Value {  // sheet, the texture it was made for, rows -> {texture, problem, fatal}
        const Value holder(Object{{"dependencies", a.at(2)}});
        RecordReader r(&holder, {}, nullptr);
        const Dependencies rows = read_dependencies(r);
        const SpriteBinding b = sprite_binding(a.text(0), a.at(1).string(), [&](const std::string& id) { return rows.find(id); });
        return Object{{"texture", optional_text(b.texture)}, {"problem", optional_text(b.problem)}, {"fatal", b.texture.empty()}};
    };

    // --- Edits: {label, after, writes: [{path, previous, next}], diagnostics} ---
    ops["asset_embed"] = [](const Args& a) -> Value { return value_of(embed(archive_from(a.at(0)), a.text(1), sources_from(a.at(2), a.ask), {texts(a.at(3))})); };  // document, id, sources, containers
    ops["asset_refresh"] = [](const Args& a) -> Value { return value_of(refresh(archive_from(a.at(0)), a.text(1), sources_from(a.at(2), a.ask))); };
    ops["asset_extract"] = [](const Args& a) -> Value {  // document, id, project, policy
        const std::string& policy = a.text(3);
        return value_of(extract(archive_from(a.at(0)), a.text(1), project_from(a.at(2)), policy == "KEEP_PROJECT" ? Collision::kKeepProject : policy == "REPLACE" ? Collision::kReplace : Collision::kFail));
    };
    ops["asset_relink"] = [](const Args& a) -> Value { return value_of(relink(archive_from(a.at(0)), a.text(1), a.text(2), project_from(a.at(3)))); };  // document, id, path, project
    ops["asset_rename"] = [](const Args& a) -> Value { return value_of(rename(archive_from(a.at(0)), a.text(1), a.text(2))); };
    ops["asset_import"] = [](const Args& a) -> Value {  // export, project -> {edit, remapped: {id: id}}
        const ProjectImport i = import_into_project(sbui_from(a.at(0)), project_from(a.at(1)));
        Object renamed;
        for (const auto& [from, to] : i.renamed) renamed.emplace_back(from, to);
        return Object{{"edit", value_of(i.edit, true)}, {"remapped", std::move(renamed)}};
    };
    ops["project_write"] = [](const Args& a) -> Value {  // root, writes, undo? -> nil, or why nothing was written
        std::vector<ProjectWrite> writes;
        if (const Array* all = a.at(1).array()) {
            for (const Value& w : *all) {
                RecordReader r(&w, {}, nullptr);
                writes.push_back({r.text("path"), bytes_in(w, "previous"), bytes_in(w, "next")});
            }
        }
        try {
            apply_writes(writes, ProjectFolder(path_from(a.text(0))), a.flag(2));
            return {};
        } catch (const IoFailure& e) {
            return e.what();
        }
    };

    // --- Export ---
    ops["export_plan"] = [](const Args& a) -> Value {  // document, sources, {mode, packs}
        return value_of(plan_export(archive_from(a.at(0)), sources_from(a.at(1), a.ask), request_from(a.at(2)), container_from(a.ask)));
    };
    ops["export_document"] = [](const Args& a) -> Value {  // document, sources, {mode, packs}, asset id, derived; nil: its graphs
        const std::vector<DerivedInput> derived = derived_from(a.at(4));
        const PlannedExport e = export_document(archive_from(a.at(0)), sources_from(a.at(1), a.ask), request_from(a.at(2)), a.at(3).string() == nullptr ? std::nullopt : std::optional(a.text(3)),
                                                container_from(a.ask), a.at(4).is_null() ? nullptr : &derived);
        return Object{{"sbui", author::value_of(e.sbui)}, {"plan", value_of(e.plan)}, {"diagnostics", author::value_of(e.findings)}};
    };
    ops["sprite_check"] = [](const Args& a) -> Value {  // document, {id: bytes} of what its sheets and textures resolve to
        Resolution resolution;
        for (const auto& [id, bytes] : bytes_from(&a.at(1))) {
            Asset asset;
            asset.bytes = bytes;
            resolution.assets.emplace(id, std::move(asset));
        }
        return author::value_of(check_sprite_use(archive_from(a.at(0)), resolution, container_from(a.ask)));
    };
}

}  // namespace mason::ui::author
