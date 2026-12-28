#include "app/toolbar.hpp"

#include "app/cards.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace mason::editor {

namespace {

constexpr float kDividerGap = 8;

ImVec4 with_alpha(ImGuiCol color, float alpha) {
    ImVec4 c = ImGui::GetStyleColorVec4(color);
    c.w = alpha;
    return c;
}

// rest: of a button that is not on.
bool flat_button(const char* label, ImVec2 size, bool on, ImVec4 rest) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? with_alpha(ImGuiCol_HeaderActive, 0.6f) : rest);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? with_alpha(ImGuiCol_HeaderActive, 0.78f) : with_alpha(ImGuiCol_HeaderHovered, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, with_alpha(ImGuiCol_HeaderActive, on ? 0.9f : 0.7f));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(3);
    return pressed;
}

}  // namespace

Toolbar::Toolbar(Kind kind) : kind_(kind), gap_(points(kind == Kind::view ? 4.f : 2.f)) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {points(8), points(kind == Kind::view ? 5.f : 6.f)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap_, points(4)});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(kind == Kind::view ? 4.f : 3.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::BeginGroup();
    group_from_ = ImGui::GetCursorScreenPos().x;
}

Toolbar::~Toolbar() {
    end_group();
    ImGui::EndGroup();
    ImGui::PopStyleVar(4);
}

void Toolbar::next() {
    if (!std::exchange(first_, false)) ImGui::SameLine(0, gap_);
}

bool Toolbar::button(const char* label, const std::string& tip, bool enabled) {
    next();
    ImGui::BeginDisabled(!enabled);
    const bool pressed = flat_button(label, {}, false, {});
    ImGui::EndDisabled();
    help(tip);
    return pressed;
}

bool Toolbar::toggle(const char* label, bool& on, const std::string& tip) {
    next();
    const bool pressed = flat_button(label, {}, on, {});
    if (pressed) on = !on;
    help(tip);
    return pressed;
}

int Toolbar::choice(std::span<const char* const> labels, int now, std::span<const std::string> tips) {
    int pressed = -1;
    float width = points(62);
    for (const char* label : labels) width = std::max(width, ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (i == 0) next();
        else ImGui::SameLine(0, points(1));
        if (flat_button(labels[i], {width, 0}, static_cast<int>(i) == now, with_alpha(ImGuiCol_FrameBg, 0.6f))) pressed = static_cast<int>(i);
        help(tips[i]);
    }
    return pressed;
}

bool Toolbar::combo(const char* id, std::span<const char* const> items, int& now, const std::string& tip) {
    next();
    float width = 0;
    for (const char* item : items) width = std::max(width, ImGui::CalcTextSize(item).x);
    ImGui::SetNextItemWidth(width + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetFrameHeight());
    const int before = now;
    if (ImGui::BeginCombo(id, items[static_cast<std::size_t>(now)])) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (ImGui::Selectable(items[i], static_cast<int>(i) == now)) now = static_cast<int>(i);
        }
        ImGui::EndCombo();
    }
    help(tip);
    return now != before;
}

ImGuiID Toolbar::group_id() const { return ImGui::GetID(("##group" + std::to_string(group_)).c_str()); }

// Its width is only known once it was drawn: remembered for the next frame.
void Toolbar::end_group() {
    if (!first_) ImGui::GetStateStorage()->SetFloat(group_id(), ImGui::GetItemRectMax().x - group_from_);
    ++group_;
}

bool Toolbar::fits(float width) const {
    const float right = ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x;
    return ImGui::GetItemRectMax().x + points(1 + kDividerGap * 2) + width <= right;
}

void Toolbar::divide() {
    end_group();
    if (fits(ImGui::GetStateStorage()->GetFloat(group_id()))) {
        ImGui::SameLine(0, points(kDividerGap));
        line();
    }
    first_ = true;
    group_from_ = ImGui::GetCursorScreenPos().x;
}

void Toolbar::line() {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetFrameHeight(), inset = points(kind_ == Kind::view ? 2.f : 5.f);
    const ImVec4 color = kind_ == Kind::view ? with_alpha(ImGuiCol_Separator, 0.6f) : with_alpha(ImGuiCol_Border, 0.4f);
    ImGui::GetWindowDrawList()->AddLine({at.x, at.y + inset}, {at.x, at.y + height - inset}, ImGui::GetColorU32(color));
    ImGui::Dummy({points(1), height});
    ImGui::SameLine(0, points(kDividerGap));
}

float Toolbar::width_of(std::span<const char* const> buttons) {
    float width = 0;
    for (const char* b : buttons) width += ImGui::CalcTextSize(b).x + points(8) * 2 + points(4);
    return width;
}

void Toolbar::to_the_right(float width) {
    end_group();
    if (fits(width)) {
        ImGui::SameLine(0, points(kDividerGap));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width - points(1 + kDividerGap));
        line();
    }
    first_ = true;
    group_from_ = ImGui::GetCursorScreenPos().x;
}

void Toolbar::text_at_the_right(const std::string& text) {
    ImGui::SameLine(0, points(kDividerGap));
    const float room = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text.c_str()).x - points(8);
    if (room <= 0) return ImGui::NewLine();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(with_alpha(ImGuiCol_TextDisabled, 0.7f), "%s", text.c_str());
}

float pill(ImVec2 at, const std::string& text, Tone t) {
    const ImVec2 size = ImGui::CalcTextSize(text.c_str()), pad{points(8), points(4)};
    const ImVec2 end{at.x + size.x + pad.x * 2, at.y + size.y + pad.y * 2};
    constexpr float tint = 0.1f;
    const ImVec4 back = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), color = tone(t);
    const auto mixed = [](float a, float b) { return a + (b - a) * tint; };
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, end, ImGui::GetColorU32({mixed(back.x, color.x), mixed(back.y, color.y), mixed(back.z, color.z), 0.88f}), points(4));
    list->AddRect(at, end, ImGui::GetColorU32(with_alpha(ImGuiCol_Border, 0.85f)), points(4));
    list->AddText({at.x + pad.x, at.y + pad.y}, ImGui::GetColorU32(color), text.c_str());
    return end.y;
}

}  // namespace mason::editor
