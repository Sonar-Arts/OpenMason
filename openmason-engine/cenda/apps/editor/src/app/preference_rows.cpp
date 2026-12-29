#include "app/preference_rows.hpp"

#include "app/cards.hpp"

#include <algorithm>

namespace mason::editor::rows {

namespace {
void dim(const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
}
std::string hidden(const char* label) { return std::string("##") + label; }
}  // namespace

void section(const std::string& title) {
    std::string capitals = title;
    std::ranges::transform(capitals, capitals.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    ImGui::Dummy({0, points(6)});
    dim(capitals);
    ImGui::Separator();
    ImGui::Dummy({0, points(2)});
}

void group(const std::string& title) {
    ImGui::Spacing();
    dim(title);
    ImGui::Spacing();
}

void begin(const std::string& label, const std::string& tip) {
    const float left = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label.c_str());
    if (!tip.empty()) {
        ImGui::SameLine(left + points(kLabels) - ImGui::CalcTextSize("(?)").x - points(8));
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip.c_str());
    }
    ImGui::SameLine(left + points(kLabels));
    ImGui::SetNextItemWidth(points(kControls));
}

bool slider(const char* label, const char* tip, float& value, float low, float high, const char* format) {
    begin(label, tip);
    return ImGui::SliderFloat(hidden(label).c_str(), &value, low, high, format);
}

bool combo(const char* label, const char* tip, std::span<const char* const> items, int& chosen) {
    begin(label, tip);
    return ImGui::Combo(hidden(label).c_str(), &chosen, items.data(), static_cast<int>(items.size()));
}

bool checkbox(const char* label, const char* tip, bool& value) {
    begin(label, tip);
    return ImGui::Checkbox(hidden(label).c_str(), &value);
}

void keycap(const std::string& text, ImVec2 size) {
    const ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
    for (const ImGuiCol c : {ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive}) ImGui::PushStyleColor(c, back);
    ImGui::Button((text + "##keycap").c_str(), size);
    ImGui::PopStyleColor(3);
}

}  // namespace mason::editor::rows
