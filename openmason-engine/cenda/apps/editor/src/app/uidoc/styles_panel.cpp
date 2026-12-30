#include "app/uidoc/styles_panel.hpp"

#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "app/uidoc/details_rows.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/value_fields.hpp"
#include "style.hpp"
#include "uidoc/document_commands.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

constexpr const char* kMatched = "#matched";

bool blank(const std::string& s) { return fields::trimmed(s).empty(); }
bool has(const std::vector<std::string>& all, const std::string& one) { return std::ranges::find(all, one) != all.end(); }

std::vector<std::string> sheet_ids(const author::Archive& a) {  // attached ones first, in the order of their precedence
    std::vector<std::string> out;
    for (const std::string& id : a.document.style_sheets) if (!has(out, id)) out.push_back(id);
    for (const auto& [id, sheet] : a.styles) if (!has(out, id)) out.push_back(id);
    return out;
}

const char* layer_name(StyleTrace::Layer l) {
    constexpr const char* kNames[] = {"rule", "inline", "override", "binding", "local", "animation"};
    return kNames[static_cast<std::size_t>(l)];
}

}  // namespace

void StylesPanel::draw() {
    if (!ImGui::Begin(kTitle)) {
        hold_.drop();
        return ImGui::End();
    }
    s_.note_focus();
    const bool fresh = hold_.begin(s_);
    if (s_.doc() == nullptr) widgets::empty_state("No document", "");
    else draw_content(fresh);
    hold_.end(s_);
    ImGui::End();
}

void StylesPanel::draw_content(bool fresh) {
    UiDocument* const d = s_.doc();
    if (fresh && !s_.jump_sheet.empty()) {
        sheet_ = std::exchange(s_.jump_sheet, {});
        scroll_to_ = std::exchange(s_.jump_rule, -1);
        only_matching_ = false;
    }
    const std::vector<std::string> sheets = sheet_ids(d->archive());
    if (sheet_ != kMatched && !has(sheets, sheet_)) sheet_ = sheets.empty() ? kMatched : sheets.front();
    if (ImGui::BeginChild("##sheetList", {std::min(points(230), ImGui::GetContentRegionAvail().x * 0.32f), 0}, ImGuiChildFlags_Borders)) sheet_list(*d, sheets);
    ImGui::EndChild();
    ImGui::SameLine();
    if (fresh || (body_ != kMatched && !has(sheets, body_))) body_ = sheet_;
    if (fresh) primary_ = d->primary();
    if (ImGui::BeginChild("##sheetBody")) {
        if (body_ == kMatched) matched(*d);
        else sheet_body(*d, body_);
    }
    ImGui::EndChild();
}

SheetPtr StylesPanel::shared_sheet(const std::string& id) {
    Screen* const screen = s_.screen();
    return screen != nullptr ? screen->assets().sheet(id) : nullptr;
}

StyleTrace StylesPanel::trace_of_selection() {
    const Element el = s_.element(primary_);
    return el ? s_.screen()->trace(el) : StyleTrace();
}

std::string StylesPanel::sheet_of(const StyleTrace::Rule& r) const {
    const std::string own = s_.doc()->id() + "#";
    return r.sheet.starts_with(own) ? r.sheet.substr(own.size()) : r.sheet;
}

// --- The list -----------------------------------------------------------------------------------------------

void StylesPanel::sheet_list(UiDocument& d, const std::vector<std::string>& sheets) {
    const ArchivePtr now = d.shared_archive();
    const std::vector<std::string>& attached = now->document.style_sheets;
    widgets::caption("Cascade");
    if (ImGui::Selectable((std::string("Matched rules") + (d.primary().empty() ? " (select an element)" : "") + "##matched").c_str(), sheet_ == kMatched)) sheet_ = kMatched;
    widgets::caption("Sheets (low to high)");
    for (const std::string& id : sheets) {
        const bool local = now->styles.contains(id), on = has(attached, id), missing = !local && shared_sheet(id) == nullptr;
        ImDrawList* const dl = ImGui::GetWindowDrawList();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float height = ImGui::GetTextLineHeight() + points(4);
        if (ImGui::Selectable(("##sh" + id).c_str(), id == sheet_, 0, {0, height})) sheet_ = id;
        const char* const badge = missing ? "missing" : !on ? "detached" : local ? "local" : "shared";
        const float right = at.x + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(badge).x - points(4);
        dl->PushClipRect(at, {right - points(6), at.y + height}, true);
        dl->AddText({at.x + points(4), at.y + points(2)}, missing ? ImGui::ColorConvertFloat4ToU32(tone(Tone::error)) : on ? widgets::text(1) : widgets::dim(1), id.c_str());
        dl->PopClipRect();
        dl->AddText({right, at.y + points(2)}, widgets::dim(0.8f), badge);
        widgets::tip(id);
        if (!ImGui::BeginPopupContextItem(("##shctx" + id).c_str())) continue;
        if (ImGui::MenuItem(on ? "Detach" : "Attach")) s_.run(attach_style_sheet(id, !on));
        if (on && ImGui::MenuItem("Move Up (lower precedence)")) s_.run(move_style_sheet(id, -1));
        if (on && ImGui::MenuItem("Move Down (higher precedence)")) s_.run(move_style_sheet(id, 1));
        ImGui::EndPopup();
    }
    ImGui::Spacing();
    add_sheet(d);
}

void StylesPanel::add_sheet(UiDocument& d) {
    const ArchivePtr now = d.shared_archive();
    const float square = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth(-square - points(4));
    const bool enter = ImGui::InputTextWithHint("##newSheet", "new sheet id", &new_sheet_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, points(4));
    const bool pressed = widgets::icon_button("##addSheet", square, glyphs::plus, "Create a local style sheet", false, !blank(new_sheet_));
    if ((pressed || enter) && !blank(new_sheet_)) {
        const std::string id = fields::trimmed(new_sheet_);
        if (s_.run(add_style_sheet(id))) {
            sheet_ = id;
            new_sheet_.clear();
        }
    }
    const std::vector<std::string>& attached = now->document.style_sheets;
    std::vector<std::string> shared;
    for (const author::Dependency& row : now->dependencies.rows) {
        if (row.kind == ui::DependencyKind::kStylesheet && !has(attached, row.id)) shared.push_back(row.id);
    }
    for (const ProjectContext::Entry& e : s_.project.entries()) {
        if (e.kind == ProjectContext::Entry::Kind::stylesheet && !e.document_id.empty() && !has(attached, e.document_id) && !has(shared, e.document_id)) shared.push_back(e.document_id);
    }
    if (shared.empty()) return;
    ImGui::SetNextItemWidth(-1);
    if (!ImGui::BeginCombo("##attachShared", "Attach shared sheet...")) return;
    for (const std::string& id : shared) {
        if (ImGui::Selectable(id.c_str())) attach_shared(d, id);
    }
    ImGui::EndCombo();
}

void StylesPanel::attach_shared(UiDocument& d, const std::string& id) {
    std::vector<Command> steps;
    if (d.archive().dependencies.find(id) == nullptr) {
        for (const ProjectContext::Entry& e : s_.project.entries()) {
            if (e.document_id != id) continue;
            try {
                steps.push_back(ensure_dependency(s_.project.shared_row(id, ui::DependencyKind::kStylesheet, e.path)));
            } catch (const std::exception& problem) {
                d.message = "Cannot read " + e.relative + ": " + problem.what();
                return;
            }
        }
    }
    steps.push_back(attach_style_sheet(id, true));
    s_.run(compound("Attach " + id, std::move(steps)));
    sheet_ = id;
}

// --- One sheet ----------------------------------------------------------------------------------------------

void StylesPanel::sheet_body(const UiDocument& d, const std::string& id) {
    const ArchivePtr now = d.shared_archive();
    const auto local = now->styles.find(id);
    const bool editable = local != now->styles.end();
    const SheetPtr shared = editable ? nullptr : shared_sheet(id);
    const ui::Sheet* const sheet = editable ? &local->second : shared.get();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(id.c_str());
    ImGui::SameLine();
    widgets::badge(editable ? "local" : "shared, read-only", editable ? widgets::accent(1) : glyphs::rgba(0.40f, 0.72f, 0.95f, 1));
    ImGui::SameLine();
    ImGui::Checkbox("Only rules matching the selection", &only_matching_);
    if (sheet == nullptr) return toned_text(Tone::error, "This sheet cannot be resolved. The reference is kept; check the UI Assets panel.");
    if (!editable) ImGui::TextDisabled("Shared sheets are edited in their own file and affect every document that attaches them.");
    if (!error_.empty()) toned_text(Tone::error, error_);
    const StyleTrace trace = trace_of_selection();
    const Shown shown{id, *sheet, editable, trace};
    tokens(shown);
    widgets::caption("Rules");
    for (int i = 0; i < static_cast<int>(sheet->rules.size()); i++) rule_card(shown, i);
    if (!editable) return;
    ImGui::Spacing();
    new_rule(id);
}

void StylesPanel::tokens(const Shown& s) {
    if (s.sheet.variables.empty() && !s.editable) return;
    widgets::caption("Design Tokens");
    const float square = ImGui::GetFrameHeight();
    for (const auto& [name, value] : s.sheet.variables) {
        ImGui::AlignTextToFramePadding();
        if (const fields::Rgba c = fields::parse_hex(value.string() != nullptr ? *value.string() : ""); c.a > 0) {
            ImGui::ColorButton(("##tokc" + name).c_str(), {c.r, c.g, c.b, c.a}, ImGuiColorEditFlags_AlphaPreviewHalf, {points(14), points(14)});
            ImGui::SameLine();
        }
        ImGui::TextUnformatted(name.c_str());
        ImGui::SameLine(DetailRows::label_width() + points(30));
        if (!s.editable) {
            widgets::dim_text(fields::display(value));
            continue;
        }
        const fields::Result r = fields::text("var_" + s.id + name, fields::display(value), "", ImGui::GetContentRegionAvail().x - square - points(4), fields::parse_loose);
        if (r.changed) s_.run(set_variable(s.id, name, r.value));
        ImGui::SameLine(0, points(4));
        if (widgets::icon_button(("##rmvar" + name).c_str(), square, glyphs::cross, "Remove token")) s_.run(set_variable(s.id, name, std::nullopt));
    }
    if (!s.editable) return;
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(width * 0.4f);
    ImGui::InputTextWithHint("##newVar", "--token", &new_token_);
    ImGui::SameLine(0, points(4));
    ImGui::SetNextItemWidth(width * 0.6f - square - points(8));
    const bool enter = ImGui::InputTextWithHint("##newVarVal", "value (#E8D9A8, 12)", &new_token_value_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, points(4));
    std::string name = fields::trimmed(new_token_);
    if (!name.empty() && !name.starts_with("--")) name = "--" + name;
    const bool ok = ui::is_custom_property(name) && !blank(new_token_value_);
    const bool pressed = widgets::icon_button("##addVar", square, glyphs::plus, "Add token", false, ok);
    if ((!pressed && !enter) || !ok) return;
    s_.run(set_variable(s.id, name, fields::parse_loose(new_token_value_)));
    new_token_.clear();
    new_token_value_.clear();
}

void StylesPanel::new_rule(const std::string& sheet) {
    {
        const SoftAccent soft;
        if (ImGui::Button("+ Rule")) ImGui::OpenPopup("##newRule");
    }
    if (!ImGui::BeginPopup("##newRule")) return;
    ImGui::TextDisabled("New rule for");
    std::vector<std::string> selectors;
    if (const Element el = s_.element(s_.doc()->primary())) {
        if (!el.name().empty()) selectors.push_back("#" + el.name());
        for (const std::string& c : el.classes()) selectors.push_back("." + c);
        selectors.push_back(el.type());
    }
    for (const std::string& selector : selectors) {
        if (ImGui::Selectable(selector.c_str())) s_.run(add_rule(sheet, selector));
    }
    if (ImGui::Selectable("Box (edit the selector after)")) s_.run(add_rule(sheet, "Box"));
    ImGui::EndPopup();
}

// --- The cascade of what is chosen --------------------------------------------------------------------------

void StylesPanel::matched(const UiDocument& d) {
    const Element el = s_.element(d.primary());
    if (!el) return widgets::empty_state("Nothing selected", "Select an element to see every rule that styles it, in cascade order, and which declarations win.");
    const StyleTrace trace = s_.screen()->trace(el);
    ImGui::TextUnformatted(("Cascade for " + (el.name().empty() ? el.key() : "#" + el.name()) + "  (" + el.type() + ")").c_str());
    ImGui::TextDisabled("Lowest precedence first. Later sheets and higher specificity win; inline style wins over rules.");
    if (trace.rules.empty()) ImGui::TextDisabled("No rule matches this element.");
    if (ImGui::BeginTable("##matched", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Selector", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("Sheet", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Declarations", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        for (std::size_t i = 0; i < trace.rules.size(); i++) {
            const StyleTrace::Rule& r = trace.rules[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable((r.selector + "##m" + r.sheet + std::to_string(r.index)).c_str(), false)) {
                sheet_ = sheet_of(r);
                scroll_to_ = r.index;
            }
            widgets::tip(std::string(d.archive().styles.contains(sheet_of(r)) ? "Open in this document's sheet" : "Shared or component sheet (read-only)") + "\nrank " +
                         std::to_string(r.rank) + ", specificity " + std::to_string(r.specificity));
            ImGui::TableNextColumn();
            widgets::dim_text(r.sheet);
            ImGui::TableNextColumn();
            for (const auto& [property, value] : r.style) {
                const std::string text = property + ": " + fields::display(value);
                const float x = ImGui::GetCursorScreenPos().x;
                if (!trace.overridden(static_cast<int>(i), property)) {
                    ImGui::TextUnformatted(text.c_str());
                    continue;
                }
                widgets::dim_text(text);
                const float y = ImGui::GetItemRectMin().y + ImGui::GetTextLineHeight() / 2;
                ImGui::GetWindowDrawList()->AddLine({x, y}, {ImGui::GetItemRectMax().x, y}, widgets::dim(1), 1);
            }
        }
        ImGui::EndTable();
    }
    bool first = true;
    for (const auto& [property, w] : trace.winners) {
        if (w.layer == StyleTrace::Layer::rule) continue;
        if (std::exchange(first, false)) widgets::caption("Above the sheets");
        ImGui::BulletText("%s: %s  (%s)", property.c_str(), fields::display(w.value).c_str(), layer_name(w.layer));
    }
}

}  // namespace mason::editor::uiwork
