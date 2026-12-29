#include "app/uidoc/curve_field.hpp"

#include "app/cards.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace mason::editor::fields {

namespace ui = mason::ui;

namespace {

using Bezier = std::array<double, 4>;

constexpr Bezier kStart{0.25, 0.1, 0.25, 1};  // the "ease" of CSS, to begin with

double rounded(float v) { return static_cast<double>(std::floor(v * 1000 + 0.5f)) / 1000; }

// Time to the right, progress upwards, with the handles of the curve.
void draw(const Bezier& b, float size) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float pad = size * 0.2f, top = at.y + pad, span = size - 2 * pad, bottom = top + span, right = at.x + size;
    dl->AddRectFilled(at, {right, at.y + size}, ImGui::GetColorU32(ImGuiCol_FrameBg), 3);
    dl->AddLine({at.x, bottom}, {right, bottom}, ImGui::GetColorU32(ImGuiCol_Border), 1);
    dl->AddLine({at.x, top}, {right, top}, ImGui::GetColorU32(ImGuiCol_Border), 1);
    const ui::Easing easing{ui::Easing::Curve::kLinear, b};
    ImVec2 last{at.x, bottom};
    for (int i = 1; i <= 32; i++) {
        const float u = static_cast<float>(i) / 32;
        const ImVec2 next{at.x + u * size, bottom - easing.apply(u) * span};
        dl->AddLine(last, next, ImGui::GetColorU32(ImGuiCol_PlotLines), 2);
        last = next;
    }
    const ImU32 handle = ImGui::GetColorU32(ImGuiCol_CheckMark);
    const auto point = [&](double x, double y) { return ImVec2{at.x + static_cast<float>(x) * size, bottom - static_cast<float>(y) * span}; };
    dl->AddLine({at.x, bottom}, point(b[0], b[1]), handle, 1);
    dl->AddLine({right, top}, point(b[2], b[3]), handle, 1);
    dl->AddCircleFilled(point(b[0], b[1]), 3, handle);
    dl->AddCircleFilled(point(b[2], b[3]), 3, handle);
    ImGui::Dummy({size, size});
}

}  // namespace

CurveResult curve(const std::string& id, std::optional<ui::Easing::Curve> curve, const std::optional<Bezier>& bezier, float width) {
    using Curve = ui::Easing::Curve;
    CurveResult out;
    const std::string preview = bezier ? "custom curve" : !curve ? "--" : std::string(ui::word(*curve));
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(("##ease" + id).c_str(), preview.c_str())) {
        for (const std::string_view name : ui::Words<Curve>::names) {
            const Curve c = *ui::from_word<Curve>(name);
            if (ImGui::Selectable(std::string(name).c_str(), !bezier && c == curve)) out = {true, {c, {}}, true};
        }
        if (ImGui::Selectable("custom curve...", bezier.has_value())) out = {true, {curve.value_or(Curve::kLinear), bezier.value_or(kStart)}, true};
        ImGui::EndCombo();
    }
    if (!bezier) return out;
    constexpr const char* kNames[] = {"x1", "y1", "x2", "y2"};
    float p[4] = {};
    bool changed = false, ended = false;
    const float cell = (width - points(12)) / 4;
    for (std::size_t i = 0; i < 4; i++) {
        p[i] = static_cast<float>((*bezier)[i]);
        if (i > 0) ImGui::SameLine(0, points(4));
        ImGui::SetNextItemWidth(cell);
        const bool x = i % 2 == 0;
        changed |= ImGui::DragFloat(("##" + std::string(kNames[i]) + id).c_str(), &p[i], 0.01f, x ? 0.f : -10.f, x ? 1.f : 10.f, (std::string(kNames[i]) + " %.2f").c_str());
        ended |= ImGui::IsItemDeactivated();
    }
    const Bezier next{rounded(p[0]), rounded(p[1]), rounded(p[2]), rounded(p[3])};
    draw(next, std::min(width, points(120)));
    if (changed) return {true, {curve.value_or(Curve::kLinear), next}, ended};
    return ended ? CurveResult{.ended = true} : out;
}

}  // namespace mason::editor::fields
