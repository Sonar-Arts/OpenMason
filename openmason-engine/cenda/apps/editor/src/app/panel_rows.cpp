#include "app/panel_rows.hpp"

#include "app/cards.hpp"

#include <algorithm>

namespace mason::editor {

namespace {

ImVec4 faded(ImVec4 color, float alpha) {
    color.w = alpha;
    return color;
}

void push_button(const ImVec4& color, float rest, float hovered, float pressed) {
    ImGui::PushStyleColor(ImGuiCol_Button, faded(color, rest));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, faded(color, hovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, faded(color, pressed));
}

}  // namespace

void panel_heading(const std::string& title) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float bar = points(2), pad = points(4), height = ImGui::CalcTextSize(title.c_str()).y + pad * 2;
    const float width = std::min(ImGui::GetContentRegionAvail().x, points(250));
    ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
    for (float* const c : {&back.x, &back.y, &back.z}) *c *= 0.85f;
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, {at.x + bar, at.y + height}, ImGui::GetColorU32(ImGuiCol_HeaderActive), 1);
    list->AddRectFilled({at.x + bar, at.y}, {at.x + bar + width, at.y + height}, ImGui::GetColorU32(back), 1);
    // Twice, half a pixel apart: that is its bold.
    for (const float right : {0.f, 0.5f}) {
        ImGui::SetCursorScreenPos({at.x + bar + pad + right, at.y + pad});
        ImGui::TextUnformatted(title.c_str());
    }
    ImGui::SetCursorScreenPos({at.x, at.y + height});
    ImGui::Spacing();
}

bool axes_group(const char* title, float* xyz, float step, const char* format) {
    constexpr ImVec4 colors[]{{0.85f, 0.25f, 0.25f, 1}, {0.25f, 0.72f, 0.25f, 1}, {0.25f, 0.45f, 0.90f, 1}};
    constexpr const char *names[]{"X", "Y", "Z"}, *ids[]{"##x", "##y", "##z"};
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::Spacing();
    ImGui::PushID(title);
    const float pill = points(18), gap = points(4), height = ImGui::GetFrameHeight();
    bool changed = false;
    for (int k = 0; k < 3; ++k) {
        const float field = ImGui::GetContentRegionAvail().x - pill - gap;
        const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize(names[k]);
        ImDrawList* const list = ImGui::GetWindowDrawList();
        list->AddRectFilled(at, {at.x + pill, at.y + height}, ImGui::GetColorU32(faded(colors[k], 0.25f)), points(3));
        list->AddText({at.x + (pill - size.x) / 2, at.y + (height - size.y) / 2}, ImGui::GetColorU32(colors[k]), names[k]);
        ImGui::Dummy({pill, height});
        ImGui::SameLine(0, gap);
        ImGui::SetNextItemWidth(field);
        changed |= ImGui::DragFloat(ids[k], xyz + k, step, 0, 0, format);
    }
    ImGui::PopID();
    return changed;
}

SoftAccent::SoftAccent() {
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    push_button(accent, 0.2f, 0.4f, 0.55f);
    ImGui::PushStyleColor(ImGuiCol_Text, faded(accent, 1));
}

bool soft_danger_button(const char* label, ImVec2 size) {
    push_button(tone(Tone::danger), 0.45f, 0.65f, 0.8f);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(3);
    return pressed;
}

bool toggle_button(const char* label, bool on, ImVec2 size) {
    if (on) push_button(ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive), 0.6f, 0.78f, 0.9f);
    const bool pressed = ImGui::Button(label, size);
    if (on) ImGui::PopStyleColor(3);
    return pressed;
}

void help_even_if_disabled(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

}  // namespace mason::editor
