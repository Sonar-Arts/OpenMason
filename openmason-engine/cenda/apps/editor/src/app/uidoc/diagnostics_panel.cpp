#include "app/uidoc/diagnostics_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/script_panel.hpp"

#include <algorithm>
#include <format>

namespace mason::editor::uiwork {

namespace {

using Severity = Trouble::Severity;

ImU32 ink(Tone t) { return ImGui::ColorConvertFloat4ToU32(tone(t)); }

void line(Tone t, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, tone(t));
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
}

const char* name_of(Trouble::Source s) {
    static constexpr const char* kNames[] = {"format", "assets", "runtime", "references", "script", "preview"};
    return kNames[static_cast<int>(s)];
}

}  // namespace

const std::vector<Trouble>& DiagnosticsPanel::troubles() {
    Screen* const screen = s_.screen();
    if (screen == nullptr) return diagnostics_.of(s_.doc()->shared_archive(), nullptr);
    const Running running{screen->serial(), screen->diagnostics(), [screen](const std::string& key) { return static_cast<bool>(screen->find(key)); }};
    return diagnostics_.of(s_.doc()->shared_archive(), &running);
}

int DiagnosticsPanel::errors() { return s_.doc() == nullptr ? 0 : static_cast<int>(std::ranges::count(troubles(), Severity::error, &Trouble::severity)); }

void DiagnosticsPanel::draw() {
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    s_.note_focus();
    if (s_.doc() == nullptr) {
        widgets::empty_state("No document", "");
        return ImGui::End();
    }
    if (ImGui::BeginTabBar("##diagTabs")) {
        const std::vector<Trouble>& all = troubles();
        if (ImGui::BeginTabItem(("Problems (" + std::to_string(all.size()) + ")###problems").c_str())) {
            problems(all);
            ImGui::EndTabItem();
        }
        if (Stage& stage = *s_.stage(); stage.mode() == Stage::Mode::preview && ImGui::BeginTabItem("Preview Console###console")) {
            console(stage);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void DiagnosticsPanel::problems(const std::vector<Trouble>& all) {
    ImGui::Checkbox("Errors", &shows_errors_);
    ImGui::SameLine();
    ImGui::Checkbox("Warnings", &shows_warnings_);
    ImGui::SameLine();
    ImGui::Checkbox("Info", &shows_infos_);
    if (all.empty()) {
        ImGui::Spacing();
        return line(Tone::success, "No problems: the document validates, resolves and runs cleanly.");
    }
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY |
                                       ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
    if (!ImGui::BeginTable("##problems", 4, kFlags)) return;
    const float s = ImGui::GetTextLineHeight();
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, s + points(4));
    ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Element", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    int i = 0;
    for (const Trouble& t : all) {
        if (!(t.severity == Severity::error ? shows_errors_ : t.severity == Severity::warning ? shows_warnings_ : shows_infos_)) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* const dl = ImGui::GetWindowDrawList();
        if (t.severity == Severity::error) glyphs::error(dl, at.x, at.y, s, ink(Tone::error));
        else if (t.severity == Severity::warning) glyphs::warning(dl, at.x, at.y, s, ink(Tone::warning));
        else glyphs::info(dl, at.x, at.y, s, widgets::dim(1));
        ImGui::Dummy({s, s});
        ImGui::TableNextColumn();
        widgets::dim_text(name_of(t.source));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t.element.c_str());
        ImGui::TableNextColumn();
        if (ImGui::Selectable((t.message + "##f" + std::to_string(i++)).c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
            if (!t.element.empty()) {
                s_.doc()->select({t.element});
                s_.frame_selection = true;
            }
            if (t.source == Trouble::Source::script && t.line > 0) {
                s_.jump_line = t.line;
                s_.focus = ScriptPanel::kTitle;
            }
        }
        if (!t.detail.empty()) widgets::tip(t.detail);
    }
    ImGui::EndTable();
}

void DiagnosticsPanel::console(Stage& stage) {
    for (const ui::Finding& f : stage.activation()) line(Tone::warning, "activation: " + f.message);
    Screen* const screen = stage.screen();
    const bool scripted = screen != nullptr && screen->scripted();
    if (scripted) {
        const Screen::ScriptState now = screen->script_state();
        widgets::dim_text(std::format("Modules {}   Lua heap {} KiB   {} calls   last frame {:.1f} us", ui::bracketed(now.modules), now.memory / 1024, now.calls,
                                      static_cast<double>(now.last_update_ns) / 1e3));
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) screen->clear_console();
        for (const ScriptDiagnostic& d : screen->script_diagnostics()) line(Tone::error, d.location() + "  " + d.headline());
    }
    for (const std::string& r : stage.requests()) widgets::dim_text("request  " + r);
    if (const Fixtures* const fixtures = stage.fixtures()) {
        for (const Fixtures::Call& c : fixtures->calls()) widgets::dim_text("action   " + c.action + " " + ui::java_text(c.args));
    }
    if (!scripted) return;
    if (ImGui::BeginChild("##console", {0, 0}, ImGuiChildFlags_Borders)) {
        const std::vector<ui::ConsoleEntry> entries = screen->console();
        for (const ui::ConsoleEntry& e : entries) {
            using Level = ui::Diagnostic::Severity;
            const std::size_t end = e.message.find('\n');
            const char* const level = e.level == Level::kError ? "ERROR" : e.level == Level::kWarning ? "WARN" : "INFO";
            const std::string shown = std::format("{:7.2f}  {:<5} {}: {}", e.time, level, e.source, e.message.substr(0, end));
            if (e.level == Level::kInfo) ImGui::TextUnformatted(shown.c_str());
            else line(e.level == Level::kError ? Tone::error : Tone::warning, shown);
            if (end != std::string::npos) widgets::tip(e.message);
        }
        if (entries.size() != console_seen_) {
            ImGui::SetScrollHereY(1);
            console_seen_ = entries.size();
        }
    }
    ImGui::EndChild();
}

}  // namespace mason::editor::uiwork
