#include "app/uidoc/panel_widgets.hpp"

#include "app/cards.hpp"
#include "app/uidoc/glyphs.hpp"
#include "core/files.hpp"

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <vector>

namespace mason::editor::widgets {

namespace {

float luminance(const ImVec4& c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

std::string numbered(const char* id, std::size_t i) { return std::string(id) + "_" + std::to_string(i); }

ImVec2 text_size(const std::string& s) { return ImGui::CalcTextSize(s.data(), s.data() + s.size()); }

}  // namespace

ImU32 color(ImGuiCol of, float alpha) {
    const ImVec4& c = ImGui::GetStyleColorVec4(of);
    return ImGui::ColorConvertFloat4ToU32({c.x, c.y, c.z, alpha});
}

ImU32 accent_text() {
    const ImVec4& a = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    const float k = luminance(ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)) > 0.5f ? 0.75f : 1.25f;
    return ImGui::ColorConvertFloat4ToU32({std::min(1.f, a.x * k), std::min(1.f, a.y * k), std::min(1.f, a.z * k), 1});
}

ImU32 on_accent() {
    return luminance(ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive)) > 0.55f ? glyphs::rgba(0.08f, 0.09f, 0.11f, 1) : glyphs::rgba(1, 1, 1, 1);
}

bool icon_button(const char* id, float size, const Glyph& glyph, const char* tooltip, bool on, bool enabled) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + size, at.y + size};
    const bool clicked = ImGui::InvisibleButton(id, {size, size}) && enabled;
    const bool hovered = ImGui::IsItemHovered() && enabled, held = ImGui::IsItemActive() && enabled;
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float r = std::max(points(3), size * 0.18f);
    if (on) {
        dl->AddRectFilled(at, end, accent(hovered ? 0.42f : 0.30f), r);
        dl->AddRect(at, end, accent(0.65f), r, 0, points(1));
    } else if (held) {
        dl->AddRectFilled(at, end, frame(1), r);
    } else if (hovered) {
        dl->AddRectFilled(at, end, color(ImGuiCol_ButtonHovered, 0.55f), r);
    }
    const float pad = size * 0.2f;
    glyph(dl, at.x + pad, at.y + pad, size - pad * 2, !enabled ? dim(0.5f) : on ? accent_text() : hovered ? text(1) : text(0.82f));
    if (tooltip != nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

int segmented(const char* id, int selected, float cell, std::initializer_list<Glyph> glyphs, std::initializer_list<const char*> tooltips) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float w = cell * static_cast<float>(glyphs.size()), r = std::max(points(3), cell * 0.2f), line = points(1);
    dl->AddRectFilled(at, {at.x + w, at.y + cell}, frame(1), r);
    int clicked = -1;
    for (std::size_t i = 0; i < glyphs.size(); i++) {
        const float x = at.x + static_cast<float>(i) * cell;
        const ImVec2 inner{x + line, at.y + line}, inner_end{x + cell - line, at.y + cell - line};
        ImGui::SetCursorScreenPos({x, at.y});
        if (ImGui::InvisibleButton(numbered(id, i).c_str(), {cell, cell})) clicked = static_cast<int>(i);
        const bool hovered = ImGui::IsItemHovered(), is = static_cast<int>(i) == selected;
        if (is) {
            dl->AddRectFilled(inner, inner_end, accent(0.34f), r - line);
            dl->AddRect(inner, inner_end, accent(0.7f), r - line, 0, line);
        } else if (hovered) {
            dl->AddRectFilled(inner, inner_end, color(ImGuiCol_ButtonHovered, 0.5f), r - line);
        }
        const float pad = cell * 0.2f;
        glyphs.begin()[i](dl, x + pad, at.y + pad, cell - pad * 2, is ? accent_text() : hovered ? text(1) : text(0.7f));
        if (hovered && i < tooltips.size()) ImGui::SetTooltip("%s", tooltips.begin()[i]);
    }
    ImGui::SetCursorScreenPos({at.x + w, at.y});
    ImGui::Dummy({0, cell});
    return clicked;
}

int segmented_text(const char* id, int selected, std::initializer_list<const char*> labels, float height, std::initializer_list<Glyph> lead) {
    const float pad = points(10), gap = points(4), inset = points(2);  // around a word, behind its glyph, around what is lit
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float icon = height * 0.5f, r = height * 0.25f;
    const auto glyph = [&](std::size_t i) { return i < lead.size() && lead.begin()[i] ? &lead.begin()[i] : nullptr; };
    std::vector<float> widths;
    float total = 0;
    for (std::size_t i = 0; i < labels.size(); i++) {
        widths.push_back(ImGui::CalcTextSize(labels.begin()[i]).x + pad * 2 + (glyph(i) != nullptr ? icon + gap : 0));
        total += widths.back();
    }
    dl->AddRectFilled(at, {at.x + total, at.y + height}, frame(1), r);
    int clicked = -1;
    float x = at.x;
    for (std::size_t i = 0; i < labels.size(); i++) {
        const ImVec2 inner{x + inset, at.y + inset}, inner_end{x + widths[i] - inset, at.y + height - inset};
        ImGui::SetCursorScreenPos({x, at.y});
        if (ImGui::InvisibleButton(numbered(id, i).c_str(), {widths[i], height})) clicked = static_cast<int>(i);
        const bool hovered = ImGui::IsItemHovered(), is = static_cast<int>(i) == selected;
        if (is) dl->AddRectFilled(inner, inner_end, accent(0.85f), r - points(1));
        else if (hovered) dl->AddRectFilled(inner, inner_end, color(ImGuiCol_ButtonHovered, 0.6f), r - points(1));
        const ImU32 ink = is ? on_accent() : hovered ? text(1) : text(0.75f);
        float tx = x + pad;
        if (const Glyph* const g = glyph(i)) {
            (*g)(dl, tx, at.y + (height - icon) / 2, icon, ink);
            tx += icon + gap;
        }
        dl->AddText({tx, at.y + (height - ImGui::GetTextLineHeight()) / 2}, ink, labels.begin()[i]);
        x += widths[i];
    }
    ImGui::SetCursorScreenPos({at.x + total, at.y});
    ImGui::Dummy({0, height});
    return clicked;
}

bool search_field(const char* id, std::string& value, const char* hint) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {h * 0.95f, ImGui::GetStyle().FramePadding.y});
    ImGui::SetNextItemWidth(-1);
    // The cross lies on the field: it gets the mouse there, also while the field is typed into.
    ImGui::SetNextItemAllowOverlap();
    bool changed = ImGui::InputTextWithHint(id, hint, &value, ImGuiInputTextFlags_AutoSelectAll);
    ImGui::PopStyleVar();
    const ImVec2 cross{at.x + ImGui::GetItemRectSize().x - h, at.y};
    if (ImGui::IsItemActive()) ImGui::GetCurrentContext()->ActiveIdAllowOverlap = !value.empty() && ImGui::IsMouseHoveringRect(cross, {cross.x + h, cross.y + h});
    const float s = h * 0.5f, cx = at.x + h * 0.48f, cy = at.y + h / 2;
    dl->AddCircle({cx - s * 0.1f, cy - s * 0.1f}, s * 0.32f, dim(1), 12, points(1.4f));
    dl->AddLine({cx + s * 0.14f, cy + s * 0.14f}, {cx + s * 0.42f, cy + s * 0.42f}, dim(1), points(1.6f));
    if (!value.empty()) {
        ImGui::SetCursorScreenPos(cross);
        if (icon_button((std::string(id) + "_clear").c_str(), h, glyphs::cross, "Clear")) {
            value.clear();
            changed = true;
        }
    }
    return changed;
}

std::string trimmed(const std::string& typed) {
    constexpr std::string_view kBlanks = " \t\r\n";
    const std::size_t first = typed.find_first_not_of(kBlanks);
    return first == std::string::npos ? "" : typed.substr(first, typed.find_last_not_of(kBlanks) - first + 1);
}

std::string query_of(const std::string& typed) { return lower(trimmed(typed)); }

bool chip(const char* id, const std::string& label, bool removable, ImU32 tint) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float h = ImGui::GetTextLineHeight() + points(6), w = text_size(label).x + points(14) + (removable ? h - points(4) : 0);
    if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
    const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + w, at.y + h};
    dl->AddRectFilled(at, end, glyphs::with_alpha(tint, 0.22f), h / 2);
    dl->AddRect(at, end, glyphs::with_alpha(tint, 0.55f), h / 2, 0, points(1));
    dl->AddText({at.x + points(7), at.y + points(3)}, text(0.95f), label.data(), label.data() + label.size());
    ImGui::InvisibleButton(id, {w, h});
    if (!removable) return false;
    const float bx = end.x - h + points(2);
    const bool over = ImGui::IsMouseHoveringRect({bx, at.y}, end);
    dl->AddCircleFilled({bx + (h - points(4)) / 2, at.y + h / 2}, (h - points(8)) / 2, over ? glyphs::with_alpha(tint, 0.6f) : 0);
    glyphs::cross(dl, bx + points(2), at.y + points(4), h - points(8), text(over ? 1 : 0.6f));
    if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return over && ImGui::IsItemClicked();
}

void badge(const std::string& label, ImU32 tint) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const float h = ImGui::GetTextLineHeight(), w = text_size(label).x + points(10);
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += points(1);
    dl->AddRectFilled(at, {at.x + w, at.y + h}, glyphs::with_alpha(tint, 0.22f), points(4));
    dl->AddText({at.x + points(5), at.y}, glyphs::with_alpha(tint, 1), label.data(), label.data() + label.size());
    ImGui::Dummy({w, h + points(2)});
}

void caption(const std::string& label) {
    std::string shown = label;
    for (char& c : shown) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    ImGui::Dummy({0, points(2)});
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, line = at.y + ImGui::GetTextLineHeight() / 2;
    dl->AddText(at, dim(1), shown.data(), shown.data() + shown.size());
    dl->AddLine({at.x + text_size(shown).x + points(8), line}, {at.x + w, line}, border(0.6f), points(1));
    ImGui::Dummy({w, ImGui::GetTextLineHeight() + points(2)});
}

void empty_state(const char* title, const std::string& body) {
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy({0, points(18)});
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (w - ImGui::CalcTextSize(title).x) / 2));
    dim_text(title);
    if (body.empty()) return;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (w - std::min(w, text_size(body).x)) / 2));
    ImGui::TextWrapped("%s", body.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

void dim_text(const std::string& text) { ImGui::TextDisabled("%s", text.c_str()); }

void tip(const std::string& text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

}  // namespace mason::editor::widgets
