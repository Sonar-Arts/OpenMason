#include "app/asset/tab_widgets.hpp"

#include <imgui_internal.h>

#include "asset/container.hpp"

#include <imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::assetui {

bool InFront::update() {
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const ImGuiWindow* const now = GImGui->NavWindow;
    // The menu bar belongs to the window behind everything, which has nothing to work in itself.
    const bool behind = now == nullptr || std::string_view(now->RootWindow->Name).starts_with("###shell");
    const bool back = lent_ && !popup && !focused && behind;
    lent_ = is_ && popup && !focused;
    is_ = focused || lent_ || back;
    return back;
}

void tip(const std::string& text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

void group_heading(const std::string& title) {
    std::string capitals = title;
    std::ranges::transform(capitals, capitals.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    gap(6);
    dim(capitals);
    ImGui::Separator();
    gap(2);
}

void error_line(const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::error));
    line("  " + text);
    ImGui::PopStyleColor();
}

std::optional<std::string> text_field(const char* label, const std::string& hint, const std::string& now, float width) {
    std::string text = now;
    if (width > 0) ImGui::SetNextItemWidth(points(width));
    return ImGui::InputTextWithHint(label, hint.c_str(), &text) ? std::optional(std::move(text)) : std::nullopt;
}

std::optional<std::string> text_area(const char* id, const std::string& now) {
    std::string text = now;
    return ImGui::InputTextMultiline(id, &text, {-1, points(80)}) ? std::optional(std::move(text)) : std::nullopt;
}

std::optional<asset::Loop> loop_list(const char* label, asset::Loop now) {
    int chosen = static_cast<int>(now);
    ImGui::SetNextItemWidth(points(kLoopList));
    const bool changed = ImGui::Combo(label, &chosen, "Clip default\0Loop\0Play once\0");
    tip("Clip default: use the loop flag stored in the clip.\n"
        "Loop: wrap forever (e.g. a spinning fan).\n"
        "Play once: run through a single time and hold the final pose\n"
        "(e.g. a door opening).");
    return changed ? std::optional(static_cast<asset::Loop>(chosen)) : std::nullopt;
}

SlotUse file_slot(const char* label, const std::string& name, const std::string& size, const char* when_empty, const std::string& path) {
    SlotUse use = SlotUse::none;
    ImGui::PushID(label);
    ImGui::Indent(points(20));
    dim(label);
    ImGui::SameLine(points(80));
    if (name.empty()) {
        dim(when_empty);
        ImGui::SameLine();
        if (ImGui::SmallButton("Set...")) use = SlotUse::pick;
    } else {
        line(name);
        if (!path.empty()) tip(path);
        if (!size.empty()) {
            ImGui::SameLine();
            dim("(" + size + ")");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Replace...")) use = SlotUse::pick;
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) use = SlotUse::clear;
    }
    ImGui::Unindent(points(20));
    ImGui::PopID();
    return use;
}

SlotUse file_slot(const char* label, const asset::Part& part) {
    return part ? file_slot(label, part.label.empty() ? "(loaded)" : part.label, asset::human_bytes(part.bytes->size()), "(unset)") : file_slot(label, "", "", "(unset)");
}

}  // namespace mason::editor::assetui
