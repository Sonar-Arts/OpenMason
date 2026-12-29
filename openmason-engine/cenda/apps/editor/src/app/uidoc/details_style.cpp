// The Details panel: the style of an element as it is written, line by line, and as it came out, with the rule or layer each value is from.
#include "app/uidoc/details_panel.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/styles_panel.hpp"

#include <misc/cpp/imgui_stdlib.h>

namespace mason::editor::uiwork {

void DetailsPanel::draw_declarations(const DetailsTarget& t) {
    if (t.multi()) {
        ImGui::TextDisabled("Select a single element to see its raw declarations.");
        return;
    }
    static const ui::ValueMap kNone;
    const ui::ValueMap& style = !t.internal() ? t.node()->style : t.overridden != nullptr ? t.overridden->style : kNone;
    if (ImGui::BeginTable("##inline", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 1);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        for (const auto& [property, value] : style) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(property.c_str());
            ImGui::TableNextColumn();
            const fields::Result r = fields::text("raw_" + property, fields::display(value), "", -1, fields::parse_loose);
            if (r.changed) s_.run(t.set_style(property, r.value));
            if (const std::string problem = ui::style_problem(property, value); !problem.empty()) toned_text(Tone::error, problem);
            ImGui::TableNextColumn();
            if (widgets::icon_button(("##rm" + property).c_str(), ImGui::GetFrameHeight(), glyphs::cross, "Remove")) s_.run(t.set_style(property, std::nullopt));
        }
        ImGui::EndTable();
    }
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(w * 0.45f);
    if (ImGui::BeginCombo("##newProp", new_property_.empty() ? "+ property" : new_property_.c_str())) {
        for (const std::string_view name : ui::property_names()) {
            if (ImGui::Selectable(std::string(name).c_str())) new_property_ = name;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, 4);
    ImGui::SetNextItemWidth(w * 0.55f - ImGui::GetFrameHeight() - 8);
    const bool enter = ImGui::InputTextWithHint("##newValue", "value", &new_value_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, 4);
    const bool pressed = widgets::icon_button("##addDecl", ImGui::GetFrameHeight(), glyphs::plus, "Add declaration", false, !new_property_.empty());
    if ((pressed || enter) && !new_property_.empty()) {
        const fields::Maybe value = fields::parse_loose(new_value_);
        const std::string problem = value ? ui::style_problem(new_property_, *value) : "value required";
        if (problem.empty()) {
            s_.run(t.set_style(new_property_, value));
            new_property_.clear();
            new_value_.clear();
            new_value_problem_.clear();
        } else {
            new_value_problem_ = new_property_ + ": " + problem;
        }
    }
    if (!new_value_problem_.empty()) toned_text(Tone::error, new_value_problem_);
}

void DetailsPanel::draw_computed(const DetailsTarget& t) {
    if (!t.element) {
        ImGui::TextDisabled("Not in the running preview.");
        return;
    }
    if (!ImGui::BeginTable("##computed", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) return;
    ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 1);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.9f);
    ImGui::TableSetupColumn("From", ImGuiTableColumnFlags_WidthStretch, 1.3f);
    constexpr const char* kLayers[]{"rule", "inline", "override", "binding", "local", "animation"};
    for (const auto& [property, value] : t.shown.values) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(property.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(fields::display(value).c_str());
        ImGui::TableNextColumn();
        const auto it = t.trace.winners.find(property);
        if (it == t.trace.winners.end() || it->second.layer != StyleTrace::Layer::rule) {
            ImGui::TextDisabled("%s", it == t.trace.winners.end() ? "inherited" : kLayers[static_cast<std::size_t>(it->second.layer)]);
            continue;
        }
        const StyleTrace::Rule& rule = t.trace.rules[static_cast<std::size_t>(it->second.rule)];
        if (ImGui::Selectable((rule.selector + "##cmp" + property).c_str())) {
            s_.jump_sheet = rule.sheet;
            s_.jump_rule = rule.index;
            s_.focus = StylesPanel::kTitle;
        }
        widgets::tip("Sheet " + rule.sheet + ", rule " + std::to_string(rule.index) + ". Click to open it in Style Sheets.");
    }
    ImGui::EndTable();
}

}  // namespace mason::editor::uiwork
