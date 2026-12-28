#include "asset_edits.hpp"

#include "omui.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

constexpr int kMaxTries = 4096;  // as many as a table has rows

[[noreturn]] void fail(std::string_view code, const std::string& message) {
    Findings d;
    d.error(code, kDependencies, "", message);
    throw FormatError(message, std::move(d));
}

const Dependency& row_of(const Archive& doc, const std::string& id) {
    const Dependency* row = doc.dependencies.find(id);
    if (row == nullptr) fail("UNRESOLVED_REFERENCE", "'" + id + "' is not in the document's dependency table");
    return *row;
}

Dependency& row_of(Archive& doc, const std::string& id) { return const_cast<Dependency&>(row_of(std::as_const(doc), id)); }

void place(Dependency& row, DependencyMode mode, const std::optional<std::string>& entry, const Bytes& bytes) {
    row.mode = mode;
    row.entry = entry;
    row.sha256 = bytes.sha256();
    row.size = static_cast<int64_t>(bytes.size());
}

void share(Dependency& row, const Bytes& bytes, const std::string& path) {
    place(row, DependencyMode::kShared, std::nullopt, bytes);
    row.source_hint = path;
}

AssetEdit finished(std::string label, const Archive& before, Archive after, std::vector<ProjectWrite> writes, Findings d) {
    omui_entries(after);  // refuses what could not be saved
    return {std::move(label), before, std::move(after), std::move(writes), std::move(d)};
}

// `wanted`, or "name-2.ext" and so on: an entry that is free or has these bytes already.
std::string free_entry(const ByteMap& assets, const std::string& wanted, const Bytes& bytes) {
    if (const std::string problem = path_problem(wanted); !problem.empty()) fail("UNSAFE_ENTRY_PATH", "Cannot embed as '" + wanted + "': " + problem);
    const std::size_t dot = std::min(wanted.find('.', wanted.rfind('/') + 2), wanted.size());
    NameKeys taken;
    for (const auto& [name, asset] : assets) taken.insert(collision_key(name));
    for (int n = 1; n <= kMaxTries + 1; n++) {
        const std::string candidate = n == 1 ? wanted : wanted.substr(0, dot) + "-" + std::to_string(n) + wanted.substr(dot);
        const auto there = assets.find(candidate);
        if (there != assets.end() ? there->second == bytes : !name_clashes(candidate, taken)) return candidate;
    }
    fail("LIMIT_EXCEEDED", "No free entry name for '" + wanted + "'");
}

// The shared original of a row, from the first source that has it.
std::optional<Asset> original(const Dependency& row, const Sources& sources) {
    for (const AssetSource& s : sources) {
        if (s.pack) continue;
        try {
            if (auto found = s.find(row.id, row.kind, row.source_hint.value_or(""))) return Asset{row.id, row.kind, found->bytes, found->bytes.sha256(), s.origin, s.name, found->location};
        } catch (const IoFailure& e) {
            fail("MISSING_ENTRY", "Cannot read '" + row.id + "' from " + s.name + ": " + e.what());
        }
    }
    return std::nullopt;
}

std::optional<Found> project_copy(const Project& project, const std::string& id, DependencyKind kind, const std::string& hint) {
    try {
        return project.find(id, kind, hint);
    } catch (const IoFailure& e) {
        fail("MISSING_ENTRY", "Cannot read the project copy of '" + id + "': " + e.what());
    }
}

void report_scripts(const Archive& doc, const Ids& ids, Findings& d) {
    for (const std::string& script : scripts_mentioning(doc, ids)) {
        d.warning("ID_REMAPPED", script_entry(script), "", "Lua source mentions a renamed dependency id; scripts are never rewritten, update it by hand");
    }
}

}  // namespace

void apply_writes(const std::vector<ProjectWrite>& writes, const ProjectFolder& folder, bool undo) {
    const auto expect = [&](const ProjectWrite& w, bool back) {
        if (folder.read(w.path) != (back ? w.next : w.previous)) throw IoFailure("'" + w.path + "' changed outside this command; refusing to overwrite it");
    };
    const auto step = [&](const ProjectWrite& w, bool back) {
        expect(w, back);
        const std::optional<Bytes>& to = back ? w.previous : w.next;
        if (to) folder.write(w.path, *to);
        else folder.remove(w.path);
    };
    std::vector<const ProjectWrite*> steps;
    for (const ProjectWrite& w : writes) steps.push_back(&w);
    if (undo) std::ranges::reverse(steps);
    Ids seen;  // a later write to a file starts from what an earlier one leaves
    for (const ProjectWrite* w : steps) if (seen.insert(w->path).second) expect(*w, undo);
    std::size_t done = 0;
    try {
        for (; done < steps.size(); done++) step(*steps[done], undo);
    } catch (const IoFailure&) {
        while (done > 0) {
            try {
                step(*steps[--done], !undo);
            } catch (const IoFailure&) {  // the first failure is the one to report
            }
        }
        throw;
    }
}

AssetEdit embed(const Archive& doc, const std::string& id, const Sources& sources, const AssetNames& names) {
    row_of(doc, id);
    Findings d;
    Archive after = doc;
    for (const std::string& member : closure(doc, {id})) {
        const Dependency& row = row_of(doc, member);
        if (row.embedded()) continue;
        const auto found = original(row, sources);
        if (!found) {
            if (!row.optional || member == id) fail("MISSING_ENTRY", "Cannot embed '" + member + "': no shared source has it" + (member == id ? "" : " (required by '" + id + "')"));
            d.warning("MISSING_ENTRY", kDependencies, "", "Optional '" + member + "' was not found and stays shared");
            continue;
        }
        const std::string wanted = std::string(kAssets) + names.file(member, row.kind, row.source_hint.value_or("")), entry = free_entry(after.assets, wanted, found->bytes);
        if (entry != wanted) d.info("ENTRY_RENAMED", entry, "", "'" + wanted + "' is taken; snapshot of '" + member + "' stored as '" + entry + "'");
        after.assets.insert_or_assign(entry, found->bytes);
        place(row_of(after, member), DependencyMode::kEmbedded, entry, found->bytes);
        d.info("ASSET_EMBEDDED", entry, "", "Embedded '" + member + "' from " + found->text());
    }
    return finished("Embed " + id, doc, std::move(after), {}, std::move(d));
}

AssetEdit refresh(const Archive& doc, const std::string& id, const Sources& sources) {
    if (!row_of(doc, id).embedded()) fail("INVALID_VALUE", "'" + id + "' is shared; only embedded snapshots refresh");
    Findings d;
    Archive after = doc;
    for (const std::string& member : closure(doc, {id})) {
        const Dependency& row = row_of(doc, member);
        if (!row.embedded()) continue;
        const auto found = original(row, sources);
        if (!found) {
            d.warning("MISSING_ENTRY", kDependencies, "", "No shared original of '" + member + "' was found; its snapshot is kept");
            continue;
        }
        if (found->sha256 == row.sha256) continue;
        std::string entry = row.entry.value_or("");
        if (std::ranges::any_of(doc.dependencies.rows, [&](const Dependency& o) { return o.id != member && o.entry == row.entry; })) entry = free_entry(after.assets, entry, found->bytes);
        after.assets.insert_or_assign(entry, found->bytes);
        place(row_of(after, member), DependencyMode::kEmbedded, entry, found->bytes);
        d.info("ASSET_REFRESHED", entry, "", "Refreshed '" + member + "' from " + found->text());
    }
    return finished("Refresh embedded " + id, doc, std::move(after), {}, std::move(d));
}

AssetEdit extract(const Archive& doc, const std::string& id, const Project& project, Collision collision) {
    const Dependency& row = row_of(doc, id);
    if (!row.embedded()) fail("INVALID_VALUE", "'" + id + "' is already shared");
    const std::string entry = row.entry.value_or(""), hint = row.source_hint.value_or("");
    const auto snapshot = doc.assets.find(entry);
    if (snapshot == doc.assets.end()) fail("MISSING_ENTRY", "Snapshot '" + entry + "' of '" + id + "' is missing");
    const auto existing = project_copy(project, id, row.kind, hint);
    const std::string path = existing ? existing->location : project.placement(id, row.kind, hint, false), file = "project:" + path;
    Bytes linked = snapshot->second;
    Findings d;
    std::vector<ProjectWrite> writes;
    if (!existing) {
        writes.push_back({path, std::nullopt, linked});
        d.info("ASSET_EXTRACTED", kDependencies, "", "Extracted '" + id + "' to " + file);
    } else if (existing->bytes == linked) {
        d.info("ASSET_RELINKED", kDependencies, "", file + " already holds the snapshot of '" + id + "'; linked to it");
    } else if (collision == Collision::kFail) {
        fail("DUPLICATE_ID", file + " already holds '" + id + "' with different content; choose keep-project or replace");
    } else if (collision == Collision::kKeepProject) {
        linked = existing->bytes;
        d.warning("ASSET_RELINKED", kDependencies, "", "Linked '" + id + "' to " + file + "; the differing snapshot was dropped (undo restores it)");
    } else {
        writes.push_back({path, existing->bytes, linked});
        d.warning("ASSET_EXTRACTED", kDependencies, "", "Replaced " + file + " with the snapshot of '" + id + "' (undo restores the old file)");
    }
    Archive after = doc;
    share(row_of(after, id), linked, path);
    if (std::ranges::find(after.dependencies.rows, entry, &Dependency::entry) == after.dependencies.rows.end()) after.assets.erase(entry);
    return finished("Extract " + id + " to project", doc, std::move(after), std::move(writes), std::move(d));
}

AssetEdit relink(const Archive& doc, const std::string& id, const std::string& path, const Project& project) {
    if (row_of(doc, id).embedded()) fail("INVALID_VALUE", "'" + id + "' is an embedded snapshot owned by the document; extract it before relinking");
    if (const std::string problem = path_problem(path); !problem.empty()) fail("UNSAFE_ENTRY_PATH", "'" + path + "' is not a portable project path: " + problem);
    std::optional<Bytes> bytes;
    try {
        bytes = project.folder.read(path);
    } catch (const IoFailure& e) {
        fail("MISSING_ENTRY", "Cannot read project:" + path + ": " + e.what());
    }
    if (!bytes) fail("MISSING_ENTRY", "Nothing at project:" + path);
    Findings d;
    d.info("ASSET_RELINKED", kDependencies, "", "Relinked '" + id + "' to project:" + path);
    Archive after = doc;
    share(row_of(after, id), *bytes, path);
    return finished("Relink " + id, doc, std::move(after), {}, std::move(d));
}

AssetEdit rename(const Archive& doc, const std::string& from, const std::string& to) {
    row_of(doc, from);
    if (!is_logical_id(to)) fail("INVALID_ID", "'" + to + "' is not a logical id");
    if (doc.dependencies.find(to) != nullptr) fail("DUPLICATE_ID", "'" + to + "' is already in the dependency table");
    Findings d;
    d.info("ID_REMAPPED", kDependencies, "", "Renamed '" + from + "' to '" + to + "'");
    report_scripts(doc, {from}, d);
    return finished("Rename " + from, doc, remap(doc, {{from, to}}), {}, std::move(d));
}

ProjectImport import_into_project(const SbuiArchive& sbui, const Project& project) {
    const Imported imported = import_editable(sbui);
    const Archive& doc = imported.document;
    // "<id>-imported", "<id>-imported-2" and so on: one the table does not have, and the project not with other content.
    const auto free_id = [&](const Dependency& row, const Bytes& bytes) {
        for (int n = 1; n <= kMaxTries; n++) {
            const std::string id = row.id + "-imported" + (n == 1 ? "" : "-" + std::to_string(n));
            if (!is_logical_id(id)) break;
            if (doc.dependencies.find(id) != nullptr) continue;
            const auto there = project_copy(project, id, row.kind, "");
            if (!there || there->bytes == bytes) return id;
        }
        fail("DUPLICATE_ID", "No free id to import '" + row.id + "' under");
    };
    ProjectImport out;
    Archive after = doc;
    std::vector<ProjectWrite> writes;
    Findings d;
    Ids renamed;
    for (const auto& [id, bytes] : imported.collected) {
        const Dependency& row = row_of(doc, id);
        const std::string hint = row.source_hint.value_or("");
        std::string as = id, path;
        auto there = project_copy(project, id, row.kind, hint);
        if (there && there->bytes == bytes) {
            path = there->location;
            d.info("ASSET_RELINKED", kDependencies, "", "Reused project:" + path + " for '" + id + "'");
        } else {
            if (there) {
                as = free_id(row, bytes);
                out.renamed.emplace(id, as);
                renamed.insert(id);
                d.warning("ID_REMAPPED", kDependencies, "", "project:" + there->location + " already holds '" + id + "' with different content; imported as '" + as + "'");
                there = project_copy(project, as, row.kind, "");  // the hint names the other file
                path = there ? there->location : project.convention_path(as, row.kind, hint);
            } else {
                path = project.placement(id, row.kind, hint, true);
            }
            if (!there) {
                writes.push_back({path, std::nullopt, bytes});
                d.info("ASSET_EXTRACTED", kDependencies, "", "Imported '" + as + "' to project:" + path);
            }
        }
        share(row_of(after, id), bytes, path);
    }
    report_scripts(after, renamed, d);
    after = remap(after, out.renamed);
    const std::string& id = after.manifest.document_id;
    try {
        if (const auto there = project.find(id, DependencyKind::kComponent, "")) {
            d.warning("DUPLICATE_ID", kManifest, "/documentId", "project:" + there->location + " already uses document id '" + id + "'; save the import under a new id or replace it");
        }
    } catch (const IoFailure&) {  // only advice
    }
    out.edit = finished("Import " + sbui.manifest.asset_id, doc, std::move(after), std::move(writes), std::move(d));
    return out;
}

}  // namespace mason::ui::author
