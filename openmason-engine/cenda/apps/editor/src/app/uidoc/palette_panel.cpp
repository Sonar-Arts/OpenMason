#include "app/uidoc/palette_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/drag_payloads.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"

#include <algorithm>

namespace mason::editor::uiwork {

void PalettePanel::draw() {
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    s_.note_focus();
    widgets::search_field("##paletteSearch", search_, "Search widgets and components");
    ImGui::Spacing();
    if (ImGui::BeginChild("##paletteList")) {
        const std::string query = widgets::query_of(search_);
        for (const PaletteSection& section : palette(s_.doc(), s_.project)) {
            const bool found = std::ranges::any_of(section.items, [&](const PaletteItem& i) { return matches(i, query); });
            if (!found && !query.empty()) continue;
            bool open = !shut_.contains(section.name);
            if (foldout(section.name.c_str(), open)) shut_.erase(section.name);
            else shut_.insert(section.name);
            ImGui::Spacing();
            if (open) {
                if (!found) widgets::dim_text(section.name == "Components" ? "No components yet. Save a Component document under UI/ to reuse it here." : "Nothing here");
                for (const PaletteItem& i : section.items) {
                    if (matches(i, query)) row(i, s_.doc() != nullptr);
                }
            }
            ImGui::Spacing();
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

void PalettePanel::row(const PaletteItem& item, bool enabled) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float line = ImGui::GetTextLineHeight(), h = line + points(12), w = ImGui::GetContentRegionAvail().x, icon = h - points(8), pad = points(4);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(("##pal_" + item.payload).c_str(), {w, h});
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) dl->AddRectFilled(at, {at.x + w, at.y + h}, widgets::accent(0.14f), points(4));
    const ImU32 tint = glyphs::type_color(item.type, 1);
    dl->AddRectFilled({at.x + pad, at.y + pad}, {at.x + pad + icon, at.y + pad + icon}, glyphs::with_alpha(tint, 0.18f), points(4));
    glyphs::widget(dl, item.type, at.x + points(6), at.y + points(6), icon - points(4), tint);
    dl->AddText({at.x + icon + points(12), at.y + (h - line) / 2}, enabled ? widgets::text(1) : widgets::dim(1), item.label.c_str());
    if (!item.feature.empty()) {
        const float fw = ImGui::CalcTextSize(item.feature.c_str()).x + points(10), fx = at.x + w - fw - pad;
        dl->AddRectFilled({fx, at.y + points(5)}, {fx + fw, at.y + h - points(5)}, widgets::frame(1), points(4));
        dl->AddText({fx + points(5), at.y + (h - line) / 2}, widgets::dim(1), item.feature.c_str());
    }
    if (hovered && !ImGui::IsMouseDragging(0)) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(item.label.c_str());
        widgets::dim_text(item.description);
        if (!item.feature.empty()) widgets::dim_text("Adds \"" + item.feature + "\" to the document's requires.");
        widgets::dim_text("Drag onto the canvas or hierarchy, or double-click to add.");
        ImGui::EndTooltip();
    }
    if (!enabled) return;
    if (hovered && ImGui::IsMouseDoubleClicked(0)) s_.run(place_palette_item(item.payload, s_.project, s_.insertion_point()));
    if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) return;
    set_drag_text(kPalettePayload, item.payload);
    const ImVec2 shown = ImGui::GetCursorScreenPos();
    glyphs::widget(ImGui::GetWindowDrawList(), item.type, shown.x, shown.y, line, tint);
    ImGui::Dummy({line, line});
    ImGui::SameLine();
    ImGui::TextUnformatted(item.label.c_str());
    ImGui::EndDragDropSource();
}

}  // namespace mason::editor::uiwork
