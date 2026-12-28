// What an export does with each asset of a document, and whether it may go ahead (docs/ui-program/ui-asset-resolution.md
// section 5, ui-sprites.md section 5). A plan writes nothing.
#pragma once

#include "assets.hpp"

namespace mason::ui {

enum class PlanAction { kSourceEmbedded, kCollected, kShipsShared, kFallback, kOmitted, kMissing };
template <>
struct Words<PlanAction> { static constexpr std::string_view names[] = {"source-embedded", "collected", "ships-shared", "fallback", "omitted", "missing"}; };

}  // namespace mason::ui

namespace mason::ui::author {

struct ExportRequest {
    bool collect_all = false;       // shared assets travel along, instead of being deployed beside the export
    Parts<std::string> packs = {};  // the resource pack a shared asset ships in, by id
};

struct PlanItem {
    std::string id;
    DependencyKind kind = DependencyKind::kImage;
    PlanAction action = PlanAction::kMissing;
    bool optional = false;
    std::optional<AssetOrigin> origin;  // where the bytes are, with their hash; none: nowhere
    std::optional<std::string> location, sha256;
    std::string recorded_sha256;
    int64_t size = 0;
    std::optional<std::string> pack, license, fallback;
    std::vector<std::string> shadowed;  // sources further down that have other bytes under the id
};

struct ExportPlan {
    std::string document_id;
    bool collect_all = false;
    std::vector<PlanItem> items;                        // one for each row, by id
    std::vector<HostRequirement> host_apis, providers;  // of the document and the components it carries
    ByteMap collected;                                  // by id
    Parts<std::string> packs;                           // of what stays shared
    Findings findings;                                  // an error blocks the export
};

// `container` reads the size of a game's own texture files; null for none.
ExportPlan plan_export(const Archive& doc, const Sources& sources, const ExportRequest& request, const SizeOf& container);
// The sprites of the document alone, as plan_export checks them.
Findings check_sprite_use(const Archive& doc, const Resolution& resolution, const SizeOf& container);

Value write_plan_item(const PlanItem& item, Form form = Form::kCanonical);
// The .report.json that is kept beside an export.
std::string export_report(const ExportPlan& plan);

struct PlannedExport {
    SbuiArchive sbui;
    ExportPlan plan;
    Findings findings;  // of the plan, then of the exporter
};
// Plans and exports, with the document's graphs compiled unless `derived` says what to put there. `asset_id`: none for
// the document's. Throws a FormatError when anything blocks it.
PlannedExport export_document(const Archive& doc, const Sources& sources, const ExportRequest& request, const std::optional<std::string>& asset_id,
                              const SizeOf& container, const std::vector<DerivedInput>* derived = nullptr);
// The report first: a crash never leaves an export without one.
void save_export(const PlannedExport& e, const std::filesystem::path& file);

}  // namespace mason::ui::author
