#include "uidoc/documents.hpp"

#include "asset_edits.hpp"
#include "core/log.hpp"
#include "omui.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

author::SbuiArchive read_export(const fs::path& file) {
    const auto content = read_file(file);
    if (!content) throw std::runtime_error(to_utf8(file) + " cannot be read");
    author::SbuiOptions options;
    options.reject_stale = false;  // what was derived is not looked at
    return author::read_sbui(*content, options).archive;
}

fs::path unused(const fs::path& p) {
    std::error_code ec;
    fs::path out = p;
    for (int i = 2; fs::exists(out, ec); i++) out = p.parent_path() / from_utf8(to_utf8(p.stem()) + "_" + std::to_string(i) + ".omui");
    return out;
}

}  // namespace

// --- Open ones ---------------------------------------------------------------------------------------------

std::vector<UiDocumentPtr> Documents::all() const {
    std::vector<UiDocumentPtr> out;
    for (const auto& d : set_.all()) out.push_back(std::static_pointer_cast<UiDocument>(d));
    return out;
}

UiDocumentPtr Documents::active() const {
    for (const UiDocumentPtr& d : all()) {
        if (d.get() == set_.active()) return d;
    }
    return nullptr;
}

std::vector<UiDocumentPtr> Documents::unsaved() const {
    std::vector<UiDocumentPtr> out = all();
    std::erase_if(out, [](const UiDocumentPtr& d) { return !d->unsaved(); });
    return out;
}

UiDocumentPtr Documents::adopt(UiDocumentPtr d) {
    d->set_folder(project_.folder());
    d->stamps = [this](const UiDocument& of) { return stamps ? stamps(of) : UiDocument::Stamps{}; };
    d->home = [this](const UiDocument& of, std::string* why) {
        const fs::path target = project_.convention_path(of.id());
        std::error_code ec;
        if (target.empty() || !fs::exists(target, ec)) return target;
        *why = "A document already exists at " + project_.relative(target) + ": use Save As";
        return fs::path{};
    };
    d->on_saved = [this](UiDocument& of) {
        recovery_.clear(of);
        const std::string relative = project_.relative(of.path());
        of.message = "Saved " + (relative.empty() ? to_utf8(of.path()) : relative);
    };
    set_.add(d);
    return d;
}

void Documents::close(const UiDocument* d) {
    if (std::ranges::find(set_.all(), d, [](const auto& p) { return p.get(); }) == set_.all().end()) return;
    recovery_.clear(*d);
    set_.close(d);
}

bool Documents::close_keeping_recovery(const UiDocumentPtr& d) {
    if (std::ranges::find(set_.all(), d) == set_.all().end()) return false;
    const bool kept = d->unsaved() && recovery_.release(*d), was_active = set_.active() == d.get();
    set_.close(d.get());
    if (was_active && !set_.all().empty()) set_.activate(set_.all().back().get());
    return kept;
}

void Documents::close_all() {
    for (const UiDocumentPtr& d : all()) close(d.get());
}

// --- New and opened ----------------------------------------------------------------------------------------

UiDocumentPtr Documents::create(Template t, const std::string& document_id, const std::string& display_name) {
    author::Archive a = make_document(t, document_id, display_name);
    author::infer_features(a);
    return adopt(std::make_shared<UiDocument>(std::move(a), UiDocument::Origin::fresh));
}

Documents::Opened Documents::open(const fs::path& file) {
    const fs::path real = real_path(file);
    for (const UiDocumentPtr& d : all()) {
        for (const fs::path& own : {d->path(), d->imported_from()}) {
            if (own.empty() || real_path(own) != real) continue;
            activate(d.get());
            return {d, std::nullopt, {}};
        }
    }
    try {
        if (lower(to_utf8(real.extension())) == ".sbui") {
            return {adopt(std::make_shared<UiDocument>(author::import_editable(read_export(real)).document, UiDocument::Origin::sbui_copy, real)), std::nullopt, {}};
        }
        return {adopt(std::make_shared<UiDocument>(real)), recovery_.newer_than(real), {}};
    } catch (const std::exception& e) {
        log_warning("Cannot open UI document {}: {}", to_utf8(real), reason(e));
        return {nullptr, std::nullopt, "Cannot open " + to_utf8(real.filename()) + ": " + reason(e)};
    }
}

bool Documents::restore(UiDocument& d, const Recovery::Slot& slot) {
    try {
        const author::Archive recovered = Recovery::read(slot);
        // Refused, the slot stays: it is the only copy.
        const bool done = d.execute({"Restore recovered changes", [&](Edit& e) { e.doc = recovered; }});
        if (done) recovery_.clear(slot);
        return done;
    } catch (const std::exception& e) {
        d.message = "Cannot restore: " + reason(e);
        return false;
    }
}

Documents::Opened Documents::open_recovered(const Recovery::Slot& slot) {
    try {
        const auto d = std::make_shared<UiDocument>(Recovery::read(slot), UiDocument::Origin::recovered);
        std::error_code ec;
        if (!slot.file.empty() && fs::exists(slot.file, ec)) d->set_file(slot.file);
        recovery_.clear(slot);
        return {adopt(d), std::nullopt, {}};
    } catch (const std::exception& e) {
        return {nullptr, std::nullopt, "Cannot read recovery: " + reason(e)};
    }
}

fs::path Documents::import_target(const fs::path& sbui) {
    if (project_.root().empty()) return {};
    return unused(project_.convention_path(read_export(sbui).source.manifest.document_id));
}

Documents::Opened Documents::import_into_project(const fs::path& sbui, fs::path target) {
    const auto project = project_.project();
    if (!project) return {nullptr, std::nullopt, "Import needs an open project"};
    try {
        const author::ProjectImport in = author::import_into_project(read_export(sbui), *project);
        author::apply_writes(in.edit.writes, project->folder);
        if (target.empty()) target = unused(project_.convention_path(in.edit.after.manifest.document_id));
        try {
            author::write_file(target, author::write_omui(in.edit.after));
        } catch (...) {
            author::apply_writes(in.edit.writes, project->folder, true);  // no assets without their document
            throw;
        }
        Opened out = open(target);
        if (out.document && !in.renamed.empty()) {
            std::string list;
            for (const auto& [from, to] : in.renamed) list += (list.empty() ? "" : ", ") + from + "=" + to;
            out.document->message = "Imported; renamed to avoid clobbering project assets: {" + list + "}";
        }
        return out;
    } catch (const std::exception& e) {
        log_warning("SBUI import failed for {}: {}", to_utf8(sbui), reason(e));
        return {nullptr, std::nullopt, "Import failed: " + reason(e)};
    }
}

// --- Saved and exported ------------------------------------------------------------------------------------

fs::path Documents::default_target(const UiDocument& d) const { return d.path().empty() ? project_.convention_path(d.id()) : d.path(); }

std::string Documents::save(UiDocument& d) {
    std::string error;
    return d.save(false, &error) == SaveResult::nowhere ? "Choose where to save (no project is open)" : error;
}

std::string Documents::save_as(UiDocument& d, const fs::path& target) {
    std::string error;
    d.save_as(target, &error);
    return error;
}

bool Documents::stamps_changed(const UiDocument& d) const {
    if (!stamps) return false;
    const auto recorded = [&](const std::string& entry) {
        const auto it = d.archive().editor.find(entry);
        return it == d.archive().editor.end() ? std::nullopt : std::optional(it->second);
    };
    return std::ranges::any_of(stamps(d), [&](const auto& stamp) { return stamp.second != recorded(stamp.first); });
}

std::vector<std::string> Documents::save_all() {
    // How a document is looked at belongs to the project as much as its edits do.
    for (const UiDocumentPtr& d : all()) {
        if (d->unsaved() || d->path().empty() || d->origin() == UiDocument::Origin::sbui_copy || !stamps_changed(*d)) continue;
        if (const std::string error = save(*d); !error.empty()) log_warning("UI document {}: view state not saved: {}", d->title(), error);
    }
    std::vector<std::string> failed;
    for (const UiDocumentPtr& d : unsaved()) {
        if (default_target(*d).empty()) {
            failed.push_back(d->title() + ": no location (use Save As)");
            continue;
        }
        const std::string error = save(*d);
        if (error.empty()) continue;
        log_warning("UI document {} not saved: {}", d->title(), error);
        d->message = error;
        failed.push_back(d->title() + ": " + error);
    }
    return failed;
}

fs::path Documents::default_export_target(const UiDocument& d) const {
    std::string stem = d.id().substr(d.id().rfind('/') + 1);  // npos + 1 is 0
    std::ranges::replace(stem, ':', '_');
    const fs::path name = from_utf8(stem + ".sbui"), root = project_.root();
    if (!root.empty()) return root / "Exports" / "UI" / name;
    return d.path().empty() ? name : d.path().parent_path() / name;
}

Documents::Exported Documents::export_to(const UiDocument& d, const fs::path& target, bool collect_all) {
    try {
        author::ExportRequest request;
        request.collect_all = collect_all;
        const author::PlannedExport e = author::export_document(d.archive(), project_.sources(), request, std::nullopt, texture_sizes(project_.game().textures));
        author::save_export(e, target);
        return {target, e.findings.list, {}, host_check(e.sbui)};
    } catch (const ui::FormatError& e) {
        return {target, e.findings.list, "Export blocked: " + first_reason(e), std::nullopt};
    } catch (const std::exception& e) {
        return {target, {}, "Export failed: " + reason(e), std::nullopt};
    }
}

std::optional<HostCheck> Documents::host_check(const author::SbuiArchive& sbui) const {
    if (!project_.game().host) return std::nullopt;
    try {
        return check_export(sbui, project_.sources(), project_.game());
    } catch (const std::exception& e) {
        ui::Findings d;
        d.warning("INVALID_VALUE", "", "", "The game host check could not run: " + reason(e));
        return HostCheck{d.list, {}};
    }
}

Deploy Documents::plan_deploy(const UiDocument& d, bool collect_all, const fs::path& resources) const {
    return uidoc::plan_deploy(d.archive(), d.path(), project_.sources(), collect_all, project_.game(), resources);
}

}  // namespace mason::editor::uidoc
