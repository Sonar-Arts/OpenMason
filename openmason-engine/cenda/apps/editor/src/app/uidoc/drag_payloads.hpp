// What is dragged between the panels of the UI workspace and onto its canvas. A payload is a text.
#pragma once

#include <imgui.h>

#include <optional>
#include <string>
#include <string_view>

namespace mason::editor::uiwork {

// An entry of the palette: "widget:<type>" or "component:<id>" (uidoc/palette.hpp makes the command of it).
inline constexpr const char* kPalettePayload = "OM_UI_PALETTE";
// An element of the hierarchy: its key. What is moved is everything that is selected; a drag selects its element first.
inline constexpr const char* kNodePayload = "OM_UI_NODE";

inline void set_drag_text(const char* type, std::string_view text) { ImGui::SetDragDropPayload(type, text.data(), text.size(), ImGuiCond_Once); }

struct Dropped {
    std::string text;
    bool delivered;  // the button was let go; before that only with ImGuiDragDropFlags_AcceptBeforeDelivery
};
// Between BeginDragDropTarget and EndDragDropTarget.
inline std::optional<Dropped> accept_drag_text(const char* type, ImGuiDragDropFlags flags) {
    const ImGuiPayload* const p = ImGui::AcceptDragDropPayload(type, flags);
    if (p == nullptr) return std::nullopt;
    return Dropped{{static_cast<const char*>(p->Data), static_cast<std::size_t>(p->DataSize)}, p->IsDelivery()};
}

}  // namespace mason::editor::uiwork
