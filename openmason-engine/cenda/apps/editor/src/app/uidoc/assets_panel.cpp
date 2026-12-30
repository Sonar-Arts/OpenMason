#include "app/uidoc/assets_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/palette.hpp"

#include <misc/cpp/imgui_stdlib.h>

namespace mason::editor::uiwork {

namespace {

using Kind = ProjectContext::Entry::Kind;

bool is_document(Kind k) { return k == Kind::screen || k == Kind::component || k == Kind::exported; }

struct Look {
    const char* caption;
    std::string_view glyph;
};
Look look_of(Kind k) {
    switch (k) {
        case Kind::screen: return {"Screens", "Box"};
        case Kind::component: return {"Components", kInstance};
        case Kind::exported: return {"Exports (open as editable copies)", glyphs::kGameWidget};
        case Kind::stylesheet: return {"Shared Style Sheets", "Label"};
        case Kind::script: return {"Shared Scripts", "Canvas"};
        case Kind::other: break;
    }
    return {"Unreadable", "?"};
}

void three_dots(ImDrawList* dl, float x, float y, float s, ImU32 color) {
    for (const float at : {0.2f, 0.5f, 0.8f}) dl->AddCircleFilled({x + s / 2, y + s * at}, s * 0.08f, color);
}

}  // namespace

void AssetsPanel::draw() {
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    s_.note_focus();
    if (ImGui::BeginTabBar("##assetTabs")) {
        if (ImGui::BeginTabItem("Project")) {
            project_files();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Dependencies")) {
            dependencies();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

// --- Files of the project ---------------------------------------------------------------------------------------

void AssetsPanel::project_files() {
    if (s_.project.root().empty()) return widgets::empty_state("No project open", "UI documents live in a project's UI folder.");
    if (primary_button("+ New")) ask_.create();
    ImGui::SameLine();
    if (ImGui::Button("Import SBUI...")) ask_.import_sbui();
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) s_.project.entries(true);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##assetSearch", "filter", &search_);
    const std::string query = widgets::query_of(search_);
    const std::vector<Entry> entries = s_.project.entries();  // a copy: what a row does may look for them again
    if (entries.empty()) {
        return widgets::empty_state("No UI files yet", "New documents are saved under UI/<namespace>/... so screens find the components they use automatically.");
    }
    if (ImGui::BeginChild("##assetList")) {
        std::optional<Kind> last;
        for (const Entry& e : entries) {
            if (!lower(e.label()).contains(query) && !lower(e.relative).contains(query)) continue;
            if (e.kind != last) widgets::caption(look_of(e.kind).caption);
            last = e.kind;
            entry_row(e);
        }
    }
    ImGui::EndChild();
}

void AssetsPanel::entry_row(const Entry& e) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float s = ImGui::GetTextLineHeight(), h = s + points(8), w = ImGui::GetContentRegionAvail().x, pad = points(4);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const UiDocument* const active = s_.doc();
    const bool in_front = active != nullptr && e.path == active->path();
    const std::string id = to_utf8(e.path), label = e.label();
    ImGui::InvisibleButton(("##ent" + id).c_str(), {w, h});
    const bool hovered = ImGui::IsItemHovered();
    if (in_front || hovered) dl->AddRectFilled(at, {at.x + w, at.y + h}, widgets::accent(in_front ? 0.22f : 0.12f), points(3));
    const std::string_view glyph = look_of(e.kind).glyph;
    glyphs::widget(dl, glyph, at.x + pad, at.y + pad, s, glyphs::type_color(glyph, 1));
    dl->AddText({at.x + s + points(12), at.y + pad}, e.kind == Kind::other ? ImGui::ColorConvertFloat4ToU32(tone(Tone::error)) : widgets::text(1), label.c_str());
    dl->AddText({at.x + s + points(20) + ImGui::CalcTextSize(label.c_str()).x, at.y + pad}, widgets::dim(0.8f), e.relative.c_str());
    if (hovered && ImGui::IsMouseDoubleClicked(0)) open(e);
    if (hovered) {
        ImGui::SetTooltip("%s", ((e.document_id.empty() ? "" : e.document_id + "\n") + e.relative + (e.kind == Kind::component ? "\nDrag from the Palette to place it" : "") +
                                 "\nDouble-click to open").c_str());
    }
    if (!ImGui::BeginPopupContextItem(("##entctx" + id).c_str())) return;
    if (is_document(e.kind) && ImGui::MenuItem("Open")) open(e);
    if (e.kind == Kind::component && s_.doc() != nullptr && ImGui::MenuItem("Place in Current Document")) {
        s_.run(place_palette_item("component:" + e.document_id, s_.project, s_.insertion_point()));
    }
    if (e.kind == Kind::exported && ImGui::MenuItem("Import into Project")) ask_.opened(s_.documents.import_into_project(e.path));
    if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(e.relative.c_str());
    ImGui::EndPopup();
}

void AssetsPanel::open(const Entry& e) {
    if (is_document(e.kind)) ask_.opened(s_.documents.open(e.path));
}

// --- Dependency table -------------------------------------------------------------------------------------------

void AssetsPanel::dependencies() {
    UiDocument* const doc = s_.doc();
    if (doc == nullptr) return widgets::empty_state("No document", "");
    if (doc->archive().dependencies.rows.empty()) {
        return widgets::empty_state("No dependencies", "Components, textures, shared sheets and scripts the document uses are listed here with where they resolve from.");
    }
    if (resolved_for_ != doc->shared_archive() || resolved_epoch_ != s_.asset_epoch()) {
        resolved_for_ = doc->shared_archive();
        resolved_epoch_ = s_.asset_epoch();
        try {
            const author::Sources sources = s_.project.sources();
            resolution_ = author::Resolver(*resolved_for_, sources).resolve_all();
        } catch (const std::exception&) {
            resolution_ = {};
        }
    }
    widgets::dim_text("Embedded rows are snapshots inside the document; shared rows resolve by id (project, then the game).");
    if (ImGui::BeginTable("##deps", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Mode", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Resolves From", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        const ArchivePtr shown = doc->shared_archive();  // what a row does changes the document
        for (const author::Dependency& d : shown->dependencies.rows) dependency_row(d);
        ImGui::EndTable();
    }
    if (!relink_id_.empty()) relink_row();
}

void AssetsPanel::dependency_row(const author::Dependency& d) {
    const bool embedded = d.embedded();
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(d.id.c_str());
    ImGui::TableNextColumn();
    widgets::dim_text(std::string(ui::word(d.kind)));
    ImGui::TableNextColumn();
    widgets::badge(embedded ? "embedded" : "shared", embedded ? glyphs::rgba(0.86f, 0.62f, 0.30f, 1) : glyphs::rgba(0.40f, 0.72f, 0.95f, 1));
    ImGui::TableNextColumn();
    if (const author::Asset* const a = resolved(d.id)) {
        widgets::dim_text(a->text());
        if (!embedded && !d.sha256.empty() && d.sha256 != a->sha256) {
            ImGui::SameLine();
            widgets::badge("changed", glyphs::rgba(0.95f, 0.75f, 0.30f, 1));
            widgets::tip("The shared file changed since this document recorded it (it already draws the new version). Actions > Accept Current Version records it.");
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::error));
        ImGui::TextUnformatted(("MISSING" + (d.source_hint ? "  (hint " + *d.source_hint + ")" : "")).c_str());
        ImGui::PopStyleColor();
    }
    ImGui::TableNextColumn();
    const std::string popup = "##depactions" + d.id;
    if (widgets::icon_button(("##depmenu" + d.id).c_str(), ImGui::GetFrameHeight(), three_dots, "Actions")) ImGui::OpenPopup(popup.c_str());
    if (ImGui::BeginPopup(popup.c_str())) {
        actions(d);
        ImGui::EndPopup();
    }
}

void AssetsPanel::actions(const author::Dependency& d) {
    using author::Archive;
    const bool embedded = d.embedded();
    const std::optional<author::Project> project = s_.project.project();
    if (!embedded && ImGui::MenuItem("Embed Snapshot")) {
        edit([&](const Archive& a) { return author::embed(a, d.id, s_.project.sources(), {extensions_of(s_.project.game().textures)}); });
    }
    if (embedded && ImGui::MenuItem("Refresh Snapshot from Project")) edit([&](const Archive& a) { return author::refresh(a, d.id, s_.project.sources()); });
    if (embedded && project && ImGui::BeginMenu("Extract to Project")) {
        const auto extract = [&](const char* label, author::Collision collision) {
            if (ImGui::MenuItem(label)) edit([&](const Archive& a) { return author::extract(a, d.id, *project, collision); });
        };
        extract("Keep the project's copy if different", author::Collision::kKeepProject);
        extract("Replace the project's copy", author::Collision::kReplace);
        extract("Fail on a different copy", author::Collision::kFail);
        ImGui::EndMenu();
    }
    if (!embedded && project && ImGui::MenuItem("Relink to Project File...")) {
        relink_id_ = d.id;
        relink_path_ = d.source_hint.value_or("");
    }
    const bool image = d.kind == ui::DependencyKind::kTexture || d.kind == ui::DependencyKind::kImage;
    if (image && ImGui::MenuItem("Edit Texture")) s_.edit_texture(d.id);
    if (image && ImGui::MenuItem("Slice into Sprites...")) {
        try {
            if (s_.run(new_sheet(s_.doc()->archive(), s_.project, d.id))) s_.edit_sheet = d.id + "_sprites";
        } catch (const std::exception& e) {
            s_.doc()->message = e.what();
        }
    }
    if (d.kind == ui::DependencyKind::kSprites && ImGui::MenuItem("Edit Sprites")) s_.edit_sheet = d.id;
    const author::Asset* const a = resolved(d.id);
    if (!embedded && project && a != nullptr && a->origin == ui::AssetOrigin::kProject && a->sha256 != d.sha256 && ImGui::MenuItem("Accept Current Version")) {
        edit([&](const Archive& of) { return author::relink(of, d.id, a->location, *project); });
    }
    if (ImGui::MenuItem("Copy Id")) ImGui::SetClipboardText(d.id.c_str());
}

void AssetsPanel::relink_row() {
    ImGui::Separator();
    ImGui::TextUnformatted(("Relink " + relink_id_ + " to project path:").c_str());
    ImGui::SetNextItemWidth(-points(150));
    ImGui::InputTextWithHint("##relink", "UI/mygame/ui/textures/panel.omt", &relink_path_);
    ImGui::SameLine();
    const std::optional<author::Project> project = s_.project.project();
    if (ImGui::Button("Relink") && project) {
        edit([&](const author::Archive& a) { return author::relink(a, relink_id_, widgets::trimmed(relink_path_), *project); });
        relink_id_.clear();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) relink_id_.clear();
}

void AssetsPanel::edit(const std::function<author::AssetEdit(const author::Archive&)>& plan) {
    UiDocument& doc = *s_.doc();
    try {
        author::AssetEdit e = plan(doc.archive());
        const std::string note = e.findings.list.empty() ? "" : e.findings.list.front().message;
        s_.run(asset_edit(std::move(e)));
        if (doc.message.empty()) doc.message = note;
        resolved_for_ = nullptr;
    } catch (const ui::FormatError& e) {
        doc.message = first_reason(e);
    } catch (const std::exception& e) {
        doc.message = e.what();
    }
}

}  // namespace mason::editor::uiwork
