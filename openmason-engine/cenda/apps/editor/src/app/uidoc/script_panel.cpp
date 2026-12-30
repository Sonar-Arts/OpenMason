#include "app/uidoc/script_panel.hpp"

#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/value_fields.hpp"
#include "uidoc/document_commands.hpp"
#include "vocabulary.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

constexpr const char* kTemplate = R"(---@type ui.Module
local M = {}

function M.on_open(ui)
  -- runs when the screen opens; may ui.await host actions
end

function M.update(dt)
end

return M
)";

ImU32 toned(Tone t) { return ImGui::ColorConvertFloat4ToU32(tone(t)); }
bool is_error(const ScriptDiagnostic& d) { return d.severity == ui::Diagnostic::Severity::kError; }
ImU32 color_of(const ScriptDiagnostic& d) { return toned(is_error(d) ? Tone::error : Tone::warning); }

std::size_t letters(std::string_view s) {
    return static_cast<std::size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

std::string_view line_of(std::string_view text, int line) {  // from 1; there has to be one
    for (; line > 1; line--) text.remove_prefix(text.find('\n') + 1);
    return text.substr(0, text.find('\n'));
}

int line_count(std::string_view text) { return 1 + static_cast<int>(std::ranges::count(text, '\n')); }

float width_of(std::string_view s) { return ImGui::CalcTextSize(s.data(), s.data() + s.size()).x; }

float longest_line(std::string_view text) {
    std::size_t most = 0;
    for (;;) {
        const std::size_t end = text.find('\n');
        most = std::max(most, letters(text.substr(0, end)));
        if (end == std::string_view::npos) return static_cast<float>(most) * width_of("M");
        text.remove_prefix(end + 1);
    }
}

void squiggle(ImDrawList* dl, float x0, float y, float x1, ImU32 color) {
    bool down = true;
    for (float x = x0; x < x1; x += 3) {
        dl->AddLine({x, y + (down ? 0.f : 2.f)}, {std::min(x1, x + 3), y + (down ? 2.f : 0.f)}, color, 1);
        down = !down;
    }
}

std::string default_module(const UiDocument& d) {
    const std::string& id = d.id();
    std::string stem = id.substr(id.rfind('/') + 1);
    for (char& c : stem) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
    }
    return author::is_part_id(stem) ? stem : "main";
}

const std::string* module_of(const UiDocument& d, const std::string& id) {
    const auto at = d.archive().scripts.find(id);
    return at == d.archive().scripts.end() ? nullptr : &at->second;
}

}  // namespace

// --- What is typed and what the document has ----------------------------------------------------------------

bool ScriptPanel::conflicted(const UiDocument* d) const {
    if (!edited_ || module_.empty() || read_only_ || d == nullptr) return false;
    const std::string* const now = module_of(*d, module_);
    return now == nullptr ? loaded_text_.has_value() : loaded_text_ != *now;
}

void ScriptPanel::load_module(UiDocument& d) {
    edited_ = false;
    found_.clear();
    text_.clear();
    loaded_text_.reset();
    if (module_.empty()) return;
    const std::string* const own = module_of(d, module_);
    read_only_ = own == nullptr;
    if (own != nullptr) {
        loaded_text_ = *own;
    } else {
        Screen* const screen = s_.screen();
        loaded_text_ = screen != nullptr ? screen->assets().script(module_) : std::nullopt;
        if (!loaded_text_) loaded_text_ = "-- Shared module " + module_ + " could not be resolved.";
    }
    text_ = *loaded_text_;
    if (!read_only_) check();
}

void ScriptPanel::check() {
    found_.clear();
    for (const ui::ScriptDiagnostic& d : author::check_script(text_, module_ + ".lua")) found_.push_back(ScriptDiagnostic::of(d));
}

void ScriptPanel::apply() {
    if (module_.empty() || read_only_) return;
    if (conflicted(s_.doc())) {
        status_ = "Not applied: the module changed meanwhile (see above)";
        return;
    }
    s_.run(set_script(module_, text_));
    s_.end_interaction();
    loaded_text_ = text_;
    edited_ = false;
    check();
    const Stage* const stage = s_.stage();
    status_ = stage != nullptr && stage->mode() == Stage::Mode::preview ? "Applied and hot-reloaded into the preview" : "Applied";
}

void ScriptPanel::apply_pending() {
    const std::shared_ptr<UiDocument> d = loaded_.lock();
    if (!edited_ || module_.empty() || read_only_ || d.get() != s_.doc()) return;
    if (!conflicted(d.get())) return apply();
    d->message = "Unapplied Lua for " + module_ + " conflicts with a newer version of the module and was not saved: resolve it in the Script panel";
}

void ScriptPanel::apply_to(UiDocument* d) {
    if (d != nullptr && edited_ && !module_.empty() && !read_only_) {
        d->execute(set_script(module_, text_));
        d->end_interaction();
    }
    edited_ = false;
}

void ScriptPanel::flush(UiDocument& d) {
    if (&d == s_.doc()) apply_pending();
    else if (has_unapplied(d) && !conflicted(&d)) apply_to(&d);
}

void ScriptPanel::write_stubs(const UiDocument& d) {
    const fs::path folder = d.path().empty() ? s_.project.ui_folder() : fs::absolute(d.path()).parent_path();
    if (folder.empty()) {
        status_ = "Save the document first";
        return;
    }
    try {
        write_lua_stubs(folder);
        status_ = "Wrote " + std::string(kLuaStubs) + " in " + to_utf8(folder.filename());
    } catch (const std::exception& e) {
        status_ = std::string("Cannot write stubs: ") + e.what();
    }
}

// --- The panel ----------------------------------------------------------------------------------------------

void ScriptPanel::draw() {
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    // No note_focus(): keys pressed here are meant for the text, not for the document.
    const std::shared_ptr<UiDocument> d = s_.documents.active();
    if (!d) {
        widgets::empty_state("No document", "");
        return ImGui::End();
    }
    if (const std::shared_ptr<UiDocument> before = loaded_.lock(); before != d) {
        if (conflicted(before.get())) {
            before->message = "Unapplied Lua for " + module_ + " was dropped: the module changed in the document meanwhile (the document keeps the newer version)";
            edited_ = false;
        }
        apply_to(before.get());
        loaded_ = d;
        module_ = d->archive().document.code_behind;
        load_module(*d);
    }
    toolbar(*d);
    if (module_.empty()) {
        widgets::empty_state("No code-behind", "Lua code-behind runs on open, handles events and drives animations, in the preview and in the game alike. "
                                               "Create a module above to start.");
        return ImGui::End();
    }
    if (!edited_ && !read_only_) {
        // Undo, redo or a graph that became Lua changed it.
        if (const std::string* const now = module_of(*d, module_); now != nullptr && *now != loaded_text_) load_module(*d);
    } else if (conflicted(d.get())) {
        conflict_banner(*d);
    }
    if (check_in_ >= 0) {
        check_in_ -= static_cast<double>(ImGui::GetIO().DeltaTime);
        if (check_in_ < 0) check();
    }
    editor(*d);
    ImGui::End();
}

void ScriptPanel::pick_module(UiDocument& d, const std::string& id) {
    apply_pending();
    s_.run(set_code_behind(id));
    module_ = id;
    load_module(d);
}

void ScriptPanel::toolbar(UiDocument& d) {
    const ArchivePtr now = d.shared_archive();
    const std::string& code_behind = now->document.code_behind;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Code-behind");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(200));
    if (ImGui::BeginCombo("##module", code_behind.empty() ? "(none)" : code_behind.c_str())) {
        if (ImGui::Selectable("(none)", code_behind.empty())) pick_module(d, "");
        for (const auto& [id, source] : now->scripts) {
            if (ImGui::Selectable((id + "  (embedded)").c_str(), id == code_behind)) pick_module(d, id);
        }
        for (const author::Dependency& row : now->dependencies.rows) {
            if (row.kind == ui::DependencyKind::kScript && ImGui::Selectable((row.id + "  (shared)").c_str(), row.id == code_behind)) pick_module(d, row.id);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (code_behind.empty()) {
        ImGui::SetNextItemWidth(points(140));
        if (new_module_.empty()) new_module_ = default_module(d);
        ImGui::InputText("##newModule", &new_module_);
        ImGui::SameLine();
        if (primary_button("Create Module")) {
            const std::string id = fields::trimmed(new_module_);
            if (s_.run(create_code_behind(id, kTemplate))) {
                module_ = id;
                load_module(d);
                new_module_.clear();
            }
        }
        return;
    }
    ImGui::BeginDisabled(!edited_ || read_only_);
    if (primary_button("Apply")) apply();
    ImGui::EndDisabled();
    help_even_if_disabled("Write the module into the document (one undo step) and hot-reload the preview (Ctrl+Enter)");
    ImGui::SameLine();
    if (ImGui::Button("Check")) {
        check();
        status_ = found_.empty() ? "No problems found" : std::to_string(found_.size()) + " finding(s)";
    }
    ImGui::SameLine();
    if (ImGui::Button("LuaLS Stubs")) write_stubs(d);
    widgets::tip("Write types/ui.d.lua and .luarc.json next to the document for completion in external editors");
    ImGui::SameLine();
    const auto errors = std::ranges::count_if(found_, is_error);
    if (read_only_) widgets::badge("shared module: read-only", glyphs::rgba(0.40f, 0.72f, 0.95f, 1));
    else if (edited_) widgets::badge("not applied", toned(Tone::warning));
    else if (errors > 0) widgets::badge(std::to_string(errors) + (errors == 1 ? " error" : " errors"), toned(Tone::error));
    else widgets::badge("applied", toned(Tone::success));
    if (status_.empty()) return;
    ImGui::SameLine();
    widgets::dim_text(status_);
}

void ScriptPanel::conflict_banner(UiDocument& d) {
    toned_text(Tone::warning, "The module changed in the document (undo, an agent or the graph editor) while you were typing here. Apply is paused so neither version is lost.");
    if (ImGui::Button("Reload Module (discard my text)")) load_module(d);
    ImGui::SameLine();
    if (ImGui::Button("Keep My Text")) {
        const std::string* const now = module_of(d, module_);
        loaded_text_ = now == nullptr ? std::nullopt : std::optional(*now);  // so that the next "Apply" writes over it
        status_ = "Your text will replace the newer version on Apply";
    }
}

// --- The text -----------------------------------------------------------------------------------------------

// While somebody types, the field has the text: whatever else changes it does so here.
int ScriptPanel::edited(ImGuiInputTextCallbackData* data) {
    ScriptPanel& p = *static_cast<ScriptPanel*>(data->UserData);
    const auto replace = [&](int over, std::string_view with) {
        const int at = std::max(0, data->CursorPos - over);
        data->DeleteChars(at, over);
        data->InsertChars(at, with.data(), with.data() + with.size());
    };
    if (!p.insert_.empty()) replace(std::exchange(p.insert_over_, 0), std::exchange(p.insert_, {}));
    if (p.caret_ >= 0) data->CursorPos = data->SelectionStart = data->SelectionEnd = std::min(std::exchange(p.caret_, -1), data->BufTextLen);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        const Completion& c = p.completion_;
        if (c.members.empty()) data->InsertChars(data->CursorPos, "    ");
        else replace(static_cast<int>(c.prefix), c.members.front()->name);
    }
    p.before_caret_.assign(data->Buf, static_cast<std::size_t>(data->CursorPos));
    return 0;
}

void ScriptPanel::lines_and_marks(const std::vector<ScriptDiagnostic>& all, float gutter, float height) const {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight(), top = at.y + ImGui::GetStyle().FramePadding.y;
    const float shown_from = ImGui::GetWindowPos().y, shown_to = shown_from + ImGui::GetWindowHeight();
    const int lines = line_count(text_);
    const auto y_of = [&](int number) { return top + static_cast<float>(number - 1) * line; };
    for (int i = 1; i <= lines; i++) {
        const float y = y_of(i);
        if (y + line < shown_from || y > shown_to) continue;
        const std::string number = std::to_string(i);
        dl->AddText({at.x + gutter - points(12) - width_of(number), y}, widgets::dim(0.8f), number.c_str());
    }
    const float rule = at.x + gutter - points(6);
    dl->AddLine({rule, at.y}, {rule, at.y + std::max(height, static_cast<float>(lines) * line + points(40))}, widgets::border(0.6f), 1);
    for (const ScriptDiagnostic& d : all) {
        if (d.line < 1) continue;
        const float y = y_of(d.line), width = d.line > lines ? points(60) : std::max(points(30), width_of(line_of(text_, d.line)));
        dl->AddCircleFilled({at.x + points(6), y + line / 2}, points(3.5f), color_of(d));
        squiggle(dl, at.x + gutter, y + line - 1, at.x + gutter + width, color_of(d));
        if (ImGui::IsMouseHoveringRect({at.x, y}, {at.x + gutter, y + line})) ImGui::SetTooltip("%s", d.message.c_str());
    }
}

void ScriptPanel::editor(UiDocument& d) {
    std::vector<ScriptDiagnostic> all = found_;
    if (Screen* const screen = s_.screen(); screen != nullptr && screen->scripted()) {
        for (ScriptDiagnostic& x : screen->script_diagnostics()) {
            if (x.chunk.starts_with(module_)) all.push_back(std::move(x));
        }
    }
    const std::size_t listed = std::min<std::size_t>(5, all.size());
    const float height = ImGui::GetContentRegionAvail().y - (listed == 0 ? 0 : static_cast<float>(listed) * ImGui::GetTextLineHeightWithSpacing() + points(8));
    const float line = ImGui::GetTextLineHeight(), pad = ImGui::GetStyle().FramePadding.y;
    const int lines = line_count(text_);
    const float gutter = width_of(std::to_string(std::max(99, lines))) + points(22);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    if (ImGui::BeginChild("##code", {0, std::max(points(80), height)}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        lines_and_marks(all, gutter, height);
        ImGui::SetCursorScreenPos({at.x + gutter, at.y});
        if (std::exchange(take_focus_, false)) ImGui::SetKeyboardFocusHere();
        const ImVec2 size{std::max(ImGui::GetContentRegionAvail().x, longest_line(text_) + points(40)), static_cast<float>(lines + 6) * line + pad * 2};
        const ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_NoHorizontalScroll |
                                          (read_only_ ? ImGuiInputTextFlags_ReadOnly : 0);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        const bool changed = ImGui::InputTextMultiline("##lua", &text_, size, flags, edited, this);
        ImGui::PopStyleColor();
        const bool active = ImGui::IsItemActive(), ctrl = ImGui::GetIO().KeyCtrl;
        const ImVec2 field = ImGui::GetItemRectMin();
        if (changed && !read_only_) {
            edited_ = text_ != loaded_text_;
            check_in_ = 0.35;
        }
        if (active && ctrl && ImGui::IsKeyPressed(ImGuiKey_Enter)) apply();
        if (active && ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            apply();
            s_.save = true;  // the keys are the field's: the workspace saves for it
        }
        if (ImGui::IsItemDeactivated() && edited_ && !conflicted(&d)) apply();
        const float caret = field.y + pad + static_cast<float>(line_count(before_caret_) - 1) * line;
        if (active) {
            const float top = ImGui::GetWindowPos().y, bottom = top + ImGui::GetWindowHeight() - line * 2;
            if (caret < top + line) ImGui::SetScrollY(ImGui::GetScrollY() - (top + line - caret));
            else if (caret > bottom) ImGui::SetScrollY(ImGui::GetScrollY() + (caret - bottom));
        }
        if (scroll_to_ >= 0) ImGui::SetScrollY(std::exchange(scroll_to_, -1.f));
        complete(active, field.x, caret);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (s_.jump_line > 0) jump_to(std::exchange(s_.jump_line, -1));
    for (std::size_t i = 0; i < listed; i++) {
        const ScriptDiagnostic& x = all[i];
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(x));
        if (ImGui::Selectable((x.location() + "  " + x.headline() + "##diag" + std::to_string(x.line) + x.code).c_str())) jump_to(x.line);
        ImGui::PopStyleColor();
    }
}

void ScriptPanel::jump_to(int line) {
    std::size_t at = 0;
    for (int i = 1; i < line; i++) {
        const std::size_t end = text_.find('\n', at);
        if (end == std::string::npos) {
            at = 0;
            break;
        }
        at = end + 1;
    }
    caret_ = static_cast<int>(at);
    take_focus_ = true;
    scroll_to_ = std::max(0.f, static_cast<float>(line - 4) * ImGui::GetTextLineHeight());
}

void ScriptPanel::complete(bool active, float x, float caret_y) {
    completion_ = {};
    if (!active || read_only_) return;
    const std::string_view line = std::string_view(before_caret_).substr(before_caret_.rfind('\n') + 1);
    completion_ = complete_lua(line);
    if (completion_.members.empty()) return;
    ImGui::SetNextWindowPos({x + ImGui::GetStyle().FramePadding.x + static_cast<float>(letters(line)) * width_of("M"), caret_y + ImGui::GetTextLineHeight() + points(2)});
    ImGui::SetNextWindowBgAlpha(0.97f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_Tooltip;
    if (ImGui::Begin("##luaCompletion", nullptr, kFlags)) {
        for (std::size_t i = 0; i < std::min<std::size_t>(10, completion_.members.size()); i++) {
            const author::ApiMember& m = *completion_.members[i];
            if (ImGui::Selectable((signature(m) + "##c" + std::to_string(i)).c_str(), i == 0)) {
                insert_ = m.name;
                insert_over_ = static_cast<int>(completion_.prefix);
                take_focus_ = true;
            }
            if (i != 0 && !ImGui::IsItemHovered()) continue;
            ImGui::SameLine();
            widgets::dim_text("  " + (m.doc.size() > 70 ? std::string(m.doc.substr(0, 70)) + "..." : std::string(m.doc)));
        }
        ImGui::TextDisabled("Tab to complete");
    }
    ImGui::End();
}

}  // namespace mason::editor::uiwork
