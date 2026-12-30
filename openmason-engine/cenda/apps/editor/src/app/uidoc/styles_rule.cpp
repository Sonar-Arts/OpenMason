// One rule of a sheet, as a card: its selector, what it declares and its transitions.
#include "app/uidoc/styles_panel.hpp"

#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "app/uidoc/curve_field.hpp"
#include "app/uidoc/details_rows.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/value_fields.hpp"
#include "style.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/timeline_session.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor::uiwork {

namespace {

constexpr int kNoMatch = -1;

ImU32 success() { return ImGui::ColorConvertFloat4ToU32(tone(Tone::success)); }

int specificity(const std::string& selector) {  // of the strongest one in the list
    int most = 0;
    try {
        for (const ui::Selector& s : ui::parse_selectors(selector, {})) most = std::max(most, s.specificity);
    } catch (const std::invalid_argument&) {
        return 0;
    }
    return most;
}

void indent() {
    ImGui::Dummy({points(12), 0});
    ImGui::SameLine();
}

void arrow_up(ImDrawList* dl, float x, float y, float s, ImU32 color) { glyphs::arrow(dl, x + s / 2, y + s * 0.85f, x + s / 2, y + s * 0.15f, color, 1.5f, s); }
void arrow_down(ImDrawList* dl, float x, float y, float s, ImU32 color) { glyphs::arrow(dl, x + s / 2, y + s * 0.15f, x + s / 2, y + s * 0.85f, color, 1.5f, s); }

std::string timing(const ui::Transition& t) {
    const auto n = [](double v) { return v == std::rint(v) ? std::to_string(static_cast<long long>(v)) : ui::java_text(v); };
    std::string curve(ui::word(t.easing.curve));
    if (const auto& b = t.easing.bezier) curve = "cubic-bezier(" + n((*b)[0]) + ", " + n((*b)[1]) + ", " + n((*b)[2]) + ", " + n((*b)[3]) + ")";
    return ui::java_text(t.duration) + " s " + curve;
}

double rounded(float seconds) { return static_cast<double>(std::floor(seconds * 1000 + 0.5f)) / 1000; }

const std::vector<std::string>& eased_properties() {
    static const std::vector<std::string> all = [] {
        std::vector<std::string> out{"all"};
        for (const std::string_view p : ui::property_names()) {
            if (blends({"", std::string("style:").append(p)}, nullptr)) out.emplace_back(p);
        }
        return out;
    }();
    return all;
}

}  // namespace

void StylesPanel::rule_card(const Shown& s, int index) {
    int match = kNoMatch;  // in the trace
    for (std::size_t i = 0; i < s.trace.rules.size(); i++) {
        if (s.trace.rules[i].index == index && sheet_of(s.trace.rules[i]) == s.id) match = static_cast<int>(i);
    }
    if (only_matching_ && match == kNoMatch) return;
    ImGui::PushID((s.id + "#" + std::to_string(index)).c_str());
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos({at.x + points(8), at.y + points(6)});
    ImGui::BeginGroup();
    selector_line(s, index, match, width);
    declarations(s, index, match);
    transitions(s, index);
    if (s.editable && adding_to_ == index) {
        add_declaration(s.id, index);
    } else if (s.editable) {
        indent();
        const SoftAccent soft;
        if (ImGui::SmallButton("+ declaration")) {
            adding_to_ = index;
            new_property_.clear();
            new_value_.clear();
        }
    }
    ImGui::EndGroup();
    const float bottom = ImGui::GetItemRectMax().y + points(6);
    dl->ChannelsSetCurrent(0);
    ImU32 ground = widgets::frame(0.55f);
    if (match != kNoMatch) {
        const ImVec4 &from = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), to = tone(Tone::success);
        ground = ImGui::ColorConvertFloat4ToU32({std::lerp(from.x, to.x, 0.06f), std::lerp(from.y, to.y, 0.06f), std::lerp(from.z, to.z, 0.06f), 1});
    }
    dl->AddRectFilled(at, {at.x + width, bottom}, ground, points(5));
    if (match != kNoMatch) dl->AddRectFilled(at, {at.x + points(3), bottom}, success(), points(2));
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos({at.x, bottom + points(6)});
    ImGui::Dummy({width, 0});
    if (scroll_to_ == index) {
        ImGui::SetScrollHereY(0.3f);
        scroll_to_ = -1;
    }
    ImGui::PopID();
}

void StylesPanel::selector_line(const Shown& s, int index, int match, float width) {
    const std::string& selector = s.sheet.rules[static_cast<std::size_t>(index)].selector;
    const float square = ImGui::GetFrameHeight();
    if (match != kNoMatch) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled({at.x + points(4), at.y + square / 2}, points(4), success());
        ImGui::Dummy({points(10), square});
        ImGui::SameLine(0, points(4));
    }
    Typed& typed = selectors_[s.id + "#" + std::to_string(index)];
    if (typed.source != selector) typed = {selector, selector};
    ImGui::SetNextItemWidth(std::max(points(80), width - points(16) - (match != kNoMatch ? points(14) : 0) - (s.editable ? square * 3 + points(12) : 0) - points(70)));
    const std::string problem = ui::selector_problem(typed.text, {s.sheet.custom_states.begin(), s.sheet.custom_states.end()});
    if (!problem.empty()) ImGui::PushStyleColor(ImGuiCol_Text, tone(Tone::error));
    ImGui::InputText("##sel", &typed.text, s.editable ? 0 : ImGuiInputTextFlags_ReadOnly);
    if (!problem.empty()) {
        ImGui::PopStyleColor();
        widgets::tip(problem);
    }
    if (s.editable && ImGui::IsItemDeactivatedAfterEdit()) {
        if (problem.empty()) s_.run(set_rule_selector(s.id, index, fields::trimmed(typed.text)));
        else typed.text = selector;
    }
    ImGui::SameLine(0, points(6));
    ImGui::AlignTextToFramePadding();
    const int strength = match != kNoMatch ? s.trace.rules[static_cast<std::size_t>(match)].specificity : specificity(selector);
    widgets::dim_text(std::format("({},{},{})", strength >> 20, strength >> 10 & 1023, strength & 1023));
    widgets::tip("Specificity (ids, classes and states, types). Higher wins; on a tie the later rule wins.");
    if (!s.editable) return;
    ImGui::SameLine(0, points(6));
    if (widgets::icon_button("##up", square, arrow_up, "Move up (earlier)", false, index > 0)) s_.run(move_rule(s.id, index, -1));
    ImGui::SameLine(0, points(2));
    if (widgets::icon_button("##down", square, arrow_down, "Move down (later, wins ties)", false, index + 1 < static_cast<int>(s.sheet.rules.size()))) s_.run(move_rule(s.id, index, 1));
    ImGui::SameLine(0, points(2));
    if (widgets::icon_button("##del", square, glyphs::cross, "Delete rule")) s_.run(remove_rule(s.id, index));
}

bool StylesPanel::declare(const std::string& sheet, int index, const std::string& property, const std::optional<ui::Value>& value) {
    const std::string problem = value ? ui::style_problem(property, *value) : "";
    error_ = problem.empty() ? "" : property + ": " + problem;
    if (problem.empty()) s_.run(set_rule_declaration(sheet, index, property, value));
    return problem.empty();
}

void StylesPanel::declarations(const Shown& s, int index, int match) {
    const float square = ImGui::GetFrameHeight();
    for (const auto& [property, value] : s.sheet.rules[static_cast<std::size_t>(index)].style) {
        const bool overridden = match != kNoMatch && s.trace.overridden(match, property);
        ImGui::AlignTextToFramePadding();
        indent();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (!overridden) {
            ImGui::TextUnformatted(property.c_str());
        } else {
            widgets::dim_text(property);
            const float y = at.y + square / 2;
            ImGui::GetWindowDrawList()->AddLine({at.x, y}, {ImGui::GetItemRectMax().x, y}, widgets::dim(1), 1);
            const StyleTrace::Winner& by = s.trace.winners.find(property)->second;
            constexpr const char* kLayers[] = {"rule", "inline", "override", "binding", "local", "animation"};
            widgets::tip("Overridden by " + (by.rule >= 0 ? s.trace.rules[static_cast<std::size_t>(by.rule)].selector : kLayers[static_cast<std::size_t>(by.layer)]));
        }
        ImGui::SameLine(DetailRows::label_width() + points(20));
        if (!s.editable) {
            widgets::dim_text(fields::display(value));
            continue;
        }
        const float width = ImGui::GetContentRegionAvail().x - square - points(4) - points(8);
        const fields::Result r = fields::text("decl_" + s.id + "#" + std::to_string(index) + property, fields::display(value), "", width, fields::parse_loose);
        if (r.changed) declare(s.id, index, property, r.value);
        ImGui::SameLine(0, points(4));
        if (widgets::icon_button(("##rmd" + property).c_str(), square, glyphs::cross, "Remove declaration")) s_.run(set_rule_declaration(s.id, index, property, std::nullopt));
    }
}

void StylesPanel::transitions(const Shown& s, int index) {
    const std::vector<ui::Transition>& all = s.sheet.rules[static_cast<std::size_t>(index)].transitions;
    for (const ui::Transition& t : all) {
        const std::string id = s.id + "#" + std::to_string(index) + ":" + t.property;
        indent();
        ImGui::AlignTextToFramePadding();
        widgets::dim_text("transition " + t.property);
        if (!s.editable) {
            ImGui::SameLine();
            widgets::dim_text(timing(t));
            continue;
        }
        ImGui::SameLine(DetailRows::label_width() + points(20));
        float duration = static_cast<float>(t.duration), delay = static_cast<float>(t.delay);
        ImGui::SetNextItemWidth(points(70));
        bool changed = ImGui::DragFloat(("##td" + id).c_str(), &duration, 0.01f, 0, 60, "%.2f s");
        bool ended = ImGui::IsItemDeactivated();
        ImGui::SameLine(0, points(4));
        ImGui::SetNextItemWidth(points(80));
        changed |= ImGui::DragFloat(("##tl" + id).c_str(), &delay, 0.01f, 0, 60, "delay %.2f");
        ended |= ImGui::IsItemDeactivated();
        ImGui::SameLine(0, points(4));
        if (widgets::icon_button(("##trm" + id).c_str(), ImGui::GetFrameHeight(), glyphs::cross, "Remove transition")) {
            s_.run(set_rule_transition(s.id, index, t.property, std::nullopt));
            continue;
        }
        ImGui::Dummy({DetailRows::label_width() + points(8), 0});
        ImGui::SameLine();
        const fields::CurveResult curve = fields::curve(id, t.easing.curve, t.easing.bezier, points(200));
        if (changed || curve.changed) {
            ui::Transition next = t;
            next.duration = rounded(duration);
            next.delay = rounded(delay);
            if (curve.changed) next.easing = curve.easing;
            s_.run(set_rule_transition(s.id, index, t.property, next));
        }
        if (ended || curve.ended) s_.end_interaction();
    }
    if (!s.editable) return;
    indent();
    ImGui::SetNextItemWidth(points(180));
    if (!ImGui::BeginCombo("##addTr", "+ transition")) return;
    for (const std::string& p : eased_properties()) {
        const bool used = std::ranges::any_of(all, [&](const ui::Transition& t) { return t.property == p; });
        if (!ImGui::Selectable(p.c_str(), false, used ? ImGuiSelectableFlags_Disabled : 0)) continue;
        s_.run(set_rule_transition(s.id, index, p, ui::Transition{.property = p, .duration = 0.2, .easing = {ui::Easing::Curve::kOut}}));
    }
    ImGui::EndCombo();
}

void StylesPanel::add_declaration(const std::string& sheet, int index) {
    const float width = ImGui::GetContentRegionAvail().x, square = ImGui::GetFrameHeight();
    indent();
    ImGui::SetNextItemWidth(width * 0.42f);
    if (ImGui::BeginCombo("##np", new_property_.empty() ? "property" : new_property_.c_str())) {
        for (const std::string_view p : ui::property_names()) {
            if (ImGui::Selectable(std::string(p).c_str())) new_property_ = p;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, points(4));
    ImGui::SetNextItemWidth(width * 0.58f - square * 2 - points(30));
    const bool enter = ImGui::InputTextWithHint("##nv", "value", &new_value_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, points(4));
    const std::optional<ui::Value> value = fields::parse_loose(new_value_);
    const bool ok = !new_property_.empty() && value.has_value();
    const bool pressed = widgets::icon_button("##addDecl", square, glyphs::plus, "Add", false, ok);
    if ((pressed || enter) && ok && declare(sheet, index, new_property_, value)) adding_to_ = -1;
    ImGui::SameLine(0, points(2));
    if (widgets::icon_button("##cancelDecl", square, glyphs::cross, "Cancel")) adding_to_ = -1;
}

}  // namespace mason::editor::uiwork
