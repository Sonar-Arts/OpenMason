#include "app/uidoc/state_machines.hpp"

#include "app/cards.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/value_fields.hpp"
#include "uidoc/animation_commands.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

constexpr const char* kAny = "*";
constexpr std::string_view kInteraction[] = {"disabled", "pressed", "hover", "focused", "normal"};

// Another one than the current entry was picked: that; "" shows as "(none)".
std::optional<std::string> combo(const std::string& id, const std::string& current, const std::vector<std::string>& options, float width) {
    std::optional<std::string> out;
    ImGui::SetNextItemWidth(points(width));
    if (ImGui::BeginCombo(id.c_str(), current.empty() ? "(none)" : current.c_str())) {
        for (const std::string& o : options) {
            if (ImGui::Selectable(o.empty() ? "(none)" : o.c_str(), o == current) && o != current) out = o;
        }
        ImGui::EndCombo();
    }
    return out;
}

std::optional<std::string> clip_combo(const std::string& id, const std::optional<std::string>& current, const std::vector<std::string>& clips) {
    std::vector<std::string> options{""};
    options.insert(options.end(), clips.begin(), clips.end());
    return combo(id, current.value_or(""), options, 90);
}

std::optional<std::string> clip_of(const std::string& picked) { return picked.empty() ? std::nullopt : std::optional(picked); }

bool small_button(const std::string& label) { return ImGui::SmallButton(label.c_str()); }

}  // namespace

void StateMachines::draw(UiDocument& d, Screen* screen, bool design) {
    const ArchivePtr now = d.shared_archive();
    widgets::caption("UI State Machines");
    for (const auto& [id, m] : now->state_machines) machine(d, screen, design, m);
    if (ImGui::Button("New State Machine")) {
        new_id_ = "states";
        ImGui::OpenPopup("##newMachine");
    }
    if (!ImGui::BeginPopup("##newMachine")) return;
    ImGui::SetNextItemWidth(points(160));
    ImGui::InputText("id##nm", &new_id_);
    if (ImGui::Button("Manual (screen states)")) {
        d.execute(add_state_machine(fields::trimmed(new_id_), false, ""));
        ImGui::CloseCurrentPopup();
    }
    const std::string primary = d.primary();
    const bool can_interact = !primary.empty() && !is_inner(primary);
    if (ImGui::Button((can_interact ? "Interaction of " + primary : "Interaction (select an element first)").c_str()) && can_interact) {
        d.execute(add_state_machine(fields::trimmed(new_id_), true, primary));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void StateMachines::machine(UiDocument& d, Screen* screen, bool design, const ui::StateMachine& m) {
    const std::string title = m.id + (m.interaction ? "  (interaction: " + m.element.value_or("null") + ")" : "  (manual)");
    if (!ImGui::TreeNode((title + "##m" + m.id).c_str())) return;
    const ui::Value current = screen != nullptr ? screen->call("machine_state", {"", m.id}) : ui::Value();
    widgets::dim_text("now: " + (current.string() != nullptr ? *current.string() : "-"));
    if (design && screen != nullptr && !m.interaction) {
        for (const auto& s : m.states) {
            ImGui::SameLine();
            if (small_button(s.name + "##pv" + m.id)) screen->call("machine_set", {"", m.id, s.name, 0});  // only shown
        }
    } else if (m.interaction) {
        ImGui::TextDisabled("Force :hover / :active / :disabled in Details to preview.");
    }

    std::vector<std::string> clips, names;
    for (const auto& [id, clip] : d.archive().animations) clips.push_back(id);
    for (const auto& s : m.states) names.push_back(s.name);
    const auto put = [&](const std::function<void(ui::StateMachine&)>& change) {
        ui::StateMachine next = m;
        change(next);
        d.execute(put_state_machine(next, ""));
    };
    ImGui::SetNextItemWidth(points(120));
    if (ImGui::BeginCombo(("initial##" + m.id).c_str(), m.initial.c_str())) {
        for (const std::string& n : names) {
            if (ImGui::Selectable(n.c_str(), n == m.initial)) put([&](ui::StateMachine& next) { next.initial = n; });
        }
        ImGui::EndCombo();
    }
    for (std::size_t i = 0; i < m.states.size(); i++) {
        const auto& s = m.states[i];
        const std::string id = m.id + std::to_string(i);
        ImGui::TextUnformatted(s.name.c_str());
        ImGui::SameLine(points(110));
        if (const auto clip = clip_combo("##sc" + id, s.clip, clips)) put([&](ui::StateMachine& next) { next.states[i].clip = clip_of(*clip); });
        if (s.name == m.initial) continue;
        ImGui::SameLine();
        if (small_button("x##sd" + id)) {
            put([&](ui::StateMachine& next) {
                next.states.erase(next.states.begin() + static_cast<std::ptrdiff_t>(i));
                std::erase_if(next.transitions, [&](const auto& t) { return t.to == s.name || t.from == s.name; });
            });
        }
    }
    add_state(d, m, names);
    transitions(d, m, names, clips);
    if (small_button("Delete machine##" + m.id)) d.execute(remove_state_machine(m.id));
    ImGui::TreePop();
}

void StateMachines::add_state(UiDocument& d, const ui::StateMachine& m, const std::vector<std::string>& names) {
    const auto add = [&](const std::string& name) {
        ui::StateMachine next = m;
        next.states.push_back({.name = name, .clip = {}});
        d.execute(put_state_machine(next, ""));
    };
    const auto has = [&](std::string_view name) { return std::ranges::find(names, name) != names.end(); };
    if (m.interaction) {
        for (const std::string_view name : kInteraction) {
            if (has(name)) continue;
            if (small_button("+ " + std::string(name) + "##as" + m.id)) add(std::string(name));
            ImGui::SameLine();
        }
        ImGui::NewLine();
        return;
    }
    ImGui::SetNextItemWidth(points(100));
    ImGui::InputText(("##ns" + m.id).c_str(), &new_state_);
    ImGui::SameLine();
    const std::string name = fields::trimmed(new_state_);
    if (small_button("+ state##" + m.id) && !name.empty() && !has(name)) {
        add(name);
        new_state_.clear();
    }
}

void StateMachines::transitions(UiDocument& d, const ui::StateMachine& m, const std::vector<std::string>& names, const std::vector<std::string>& clips) {
    ImGui::TextDisabled("Transitions (from > to: clip, blend, reduced-motion clip)");
    std::vector<std::string> froms{kAny};
    froms.insert(froms.end(), names.begin(), names.end());
    for (std::size_t i = 0; i < m.transitions.size(); i++) {
        const auto& t = m.transitions[i];
        const std::string id = m.id + std::to_string(i);
        const auto from = combo("##tf" + id, t.from, froms, 60);
        ImGui::SameLine();
        const auto to = combo("##tt" + id, t.to, names, 70);
        ImGui::SameLine();
        const auto clip = clip_combo("##tc" + id, t.clip, clips);
        // The rest does not fit beside it: a second line, below "to".
        const float second = points(60) + ImGui::GetStyle().ItemSpacing.x;
        ImGui::Indent(second);
        float blend = static_cast<float>(t.blend);
        ImGui::SetNextItemWidth(points(50));
        const bool blended = ImGui::DragFloat(("##tb" + id).c_str(), &blend, 0.01f, 0, 10, "%.2fs"), let_go = ImGui::IsItemDeactivated();
        ImGui::SameLine();
        const auto reduced = clip_combo("##tr" + id, t.reduced, clips);
        ImGui::SameLine();
        const bool remove = small_button("x##td" + id);
        ImGui::Unindent(second);
        if (from || to || clip || blended || reduced || remove) {
            ui::StateMachine next = m;
            if (remove) {
                next.transitions.erase(next.transitions.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                auto& change = next.transitions[i];
                if (from) change.from = *from;
                if (to) change.to = *to;
                if (clip) change.clip = clip_of(*clip);
                if (reduced) change.reduced = clip_of(*reduced);
                change.blend = static_cast<double>(blend);
            }
            d.execute(put_state_machine(next, blended ? "blend" + std::to_string(i) : ""));
        }
        if (let_go) d.end_interaction();  // the next drag is another step
    }
    if (!small_button("+ transition##" + m.id) || names.empty()) return;
    for (const std::string& to : names) {
        if (std::ranges::any_of(m.transitions, [&](const auto& t) { return t.from == kAny && t.to == to; })) continue;
        ui::StateMachine next = m;
        next.transitions.push_back({.from = kAny, .to = to, .clip = {}, .reduced = {}});
        d.execute(put_state_machine(next, ""));
        break;
    }
}

}  // namespace mason::editor::uiwork
