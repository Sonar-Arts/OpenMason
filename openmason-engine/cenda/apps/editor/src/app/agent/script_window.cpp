#include "app/agent/script_window.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"

#include <algorithm>
#include <misc/cpp/imgui_stdlib.h>
#include <utility>

namespace mason::editor {

namespace {

constexpr const char* kUnsaved = "Unsaved Script##scriptingUnsaved";
constexpr const char* kDelete = "Delete Script##scriptingDelete";
constexpr const char* kSaveFailed = "Save failed";

bool blank(std::string_view s) { return s.find_first_not_of(" \t\r\n") == std::string_view::npos; }

std::string stripped(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

// A bar to drag between two parts. How far it moved.
ImVec2 splitter(const char* id, ImVec2 size) {
    ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_Separator);
    color.w *= 0.6f;
    ImGui::PushStyleColor(ImGuiCol_Button, color);
    ImGui::Button(id, size);
    ImGui::PopStyleColor();
    return ImGui::IsItemActive() ? ImGui::GetIO().MouseDelta : ImVec2();
}

void open_when_closed(const char* popup) {
    if (!ImGui::IsPopupOpen(popup)) ImGui::OpenPopup(popup);
}

// In this window. ImGui would put it into the main one, behind this: in the Java editor nobody saw it, and everything stood still.
bool begin_dialog_here(const char* title) {
    ImGui::SetNextWindowViewport(ImGui::GetWindowViewport()->ID);
    return begin_dialog(title, 380);
}

}  // namespace

void ScriptWindow::draw() {
    if (!open_) {
        was_open_ = false;
        return;
    }
    if (!std::exchange(was_open_, true)) ImGui::SetNextWindowFocus();
    if (!std::exchange(placed_, true)) {
        const ImGuiViewport* const v = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize({points(1100), points(750)});
        ImGui::SetNextWindowPos({v->Pos.x + (v->Size.x - points(1100)) / 2, v->Pos.y + (v->Size.y - points(750)) / 2});
    }
    ImGui::SetNextWindowSizeConstraints({points(760), points(480)}, {FLT_MAX, FLT_MAX});
    // The desktop's title bar, not one of ImGui's.
    ImGuiWindowClass own;
    own.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    own.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    ImGui::SetNextWindowClass(&own);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::Begin("Scripting##scriptingWindow", &open_, kFlags)) {
        if (source_ != seen_) unsaved_ = true, seen_ = source_;
        run_keys();
        draw_toolbar();
        ImGui::Separator();
        const float height = ImGui::GetContentRegionAvail().y;
        draw_library(height);
        ImGui::SameLine();
        library_width_ = std::clamp(library_width_ + splitter("##vsplit", {points(6), height}).x / points(1), 140.f, 420.f);
        ImGui::SameLine();
        draw_editor(height);
        draw_dialogs();
    }
    ImGui::End();
}

void ScriptWindow::run_keys() {
    if (!ImGui::GetIO().KeyCtrl) return;
    if (ImGui::IsKeyPressed(ImGuiKey_S, false)) save();
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) run();
}

void ScriptWindow::draw_toolbar() {
    if (ImGui::Button("New")) {
        unless_unsaved([this] {
            source_.clear(), seen_.clear(), loaded_.clear();
            name_ = "untitled.lua";
            unsaved_ = false;
            const std::lock_guard lock(mutex_);
            outcome_.reset();
        });
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(220));
    ImGui::InputText("##scriptName", &name_);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Script file name (.lua or .json) - saved to %s", around_.folder.c_str());
    ImGui::SameLine();
    if (ImGui::Button(unsaved_ ? "Save*" : "Save")) save();
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    const bool is_json = json();
    ImGui::SetNextItemWidth(points(110));
    if (ImGui::BeginCombo("##language", is_json ? "JSON ops" : lower(name_).ends_with(".py") ? "Python" : "Lua")) {
        if (ImGui::Selectable("Lua", !is_json)) rename_as(".lua");
        if (ImGui::Selectable("JSON ops", is_json)) rename_as(".json");
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(120));
    ImGui::SliderInt("##timeout", &seconds_, 1, 300, "timeout %ds");
    ImGui::SameLine();
    const bool runs = now().first;
    ImGui::BeginDisabled(runs);
    if (ImGui::Button(runs ? "Running..." : "Run (Ctrl+Enter)")) run();
    ImGui::EndDisabled();
    if (is_json) {
        ImGui::SameLine();
        if (ImGui::Button("Validate")) validate();
    }
}

void ScriptWindow::draw_library(float height) {
    ImGui::BeginChild("##scriptLibrary", {points(library_width_), height}, ImGuiChildFlags_Borders);
    ImGui::TextDisabled("Library");
    ImGui::Separator();
    const std::vector<Entry> entries = around_.list();
    if (entries.empty()) ImGui::TextWrapped("No scripts yet. Save one, or duplicate an example.");
    bool examples = false;
    for (const Entry& e : entries) {
        if (e.example && !std::exchange(examples, true)) {
            ImGui::Spacing();
            ImGui::TextDisabled("Examples (read-only)");
            ImGui::Separator();
        }
        if (ImGui::Selectable(e.name.c_str(), e.name == loaded_)) load(e.name);
        if (ImGui::BeginPopupContextItem(("##ctx_" + e.name).c_str())) {
            if (!e.example && ImGui::MenuItem("Delete")) deleting_ = e.name;
            if (ImGui::MenuItem(e.example ? "Duplicate to My Scripts" : "Duplicate")) duplicate(e.name);
            ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
}

void ScriptWindow::draw_editor(float height) {
    ImGui::BeginGroup();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::InputTextMultiline("##scriptEditor", &source_, {width, std::max(points(80), height - points(output_height_ + 10))}, ImGuiInputTextFlags_AllowTabInput);
    output_height_ = std::clamp(output_height_ - splitter("##hsplit", {width, points(6)}).y / points(1), 60.f, 500.f);
    ImGui::BeginChild("##scriptOutput", ImGui::GetContentRegionAvail(), ImGuiChildFlags_Borders);
    draw_output();
    ImGui::EndChild();
    ImGui::EndGroup();
}

void ScriptWindow::draw_output() {
    const auto [runs, outcome] = now();
    if (runs) return ImGui::TextUnformatted("Running...");
    if (!outcome) return ImGui::TextDisabled("Output appears here. Run executes against the live model - one undo entry, full rollback on failure.");
    toned_text(outcome->ok ? Tone::success : Tone::error, outcome->headline);
    if (outcome->step) ImGui::TextDisabled("1 undo entry created (Edit > Undo reverts the whole script)");
    if (!blank(outcome->body)) {
        ImGui::Separator();
        ImGui::TextWrapped("%s", outcome->body.c_str());
        if (ImGui::Button("Copy output")) ImGui::SetClipboardText((outcome->headline + "\n" + outcome->body).c_str());
        ImGui::SameLine();
    } else if (ImGui::Button("Copy output")) {
        ImGui::SetClipboardText(outcome->headline.c_str());
    }
    if (ImGui::Button("Clear")) {
        const std::lock_guard lock(mutex_);
        outcome_.reset();
    }
}

void ScriptWindow::draw_dialogs() {
    if (then_) open_when_closed(kUnsaved);
    if (begin_dialog_here(kUnsaved)) {
        ImGui::TextWrapped("The current script has unsaved changes.");
        const auto outcome = now().second;
        if (outcome && !outcome->ok && outcome->headline == kSaveFailed) toned_text(Tone::error, outcome->body);
        DialogButtons buttons;
        const bool saved = buttons.primary("Save") && save();
        const bool drop = buttons.plain("Don't Save");
        const bool cancel = buttons.cancel();
        if (drop) unsaved_ = false;
        if (saved || drop || cancel) ImGui::CloseCurrentPopup();
        end_dialog();
        if (saved || drop || cancel) {
            const auto then = std::exchange(then_, nullptr);
            if (!cancel && then) then();
        }
    }

    if (!deleting_.empty()) open_when_closed(kDelete);
    if (begin_dialog_here(kDelete)) {
        ImGui::TextWrapped("Delete '%s'? This cannot be undone.", deleting_.c_str());
        DialogButtons buttons;
        const bool yes = buttons.danger("Delete");
        const bool no = buttons.cancel();
        if (yes || no) ImGui::CloseCurrentPopup();
        end_dialog();
        if (yes) {
            try {
                around_.remove(deleting_);
                if (deleting_ == loaded_) loaded_.clear();
            } catch (const std::exception& e) {
                fail("Delete failed", e);
            }
        }
        if (yes || no) deleting_.clear();
    }
}

void ScriptWindow::unless_unsaved(std::function<void()> then) {
    if (unsaved_ && !blank(source_)) then_ = std::move(then);
    else then();
}

void ScriptWindow::load(const std::string& name) {
    unless_unsaved([this, name] {
        try {
            source_ = around_.read(name);
            seen_ = source_;
            name_ = loaded_ = name;
            unsaved_ = false;
            const std::lock_guard lock(mutex_);
            outcome_.reset();
        } catch (const std::exception& e) {
            fail("Load failed", e);
        }
    });
}

bool ScriptWindow::save() {
    try {
        name_ = loaded_ = around_.save(name_, source_, true);
        unsaved_ = false;
        return true;
    } catch (const std::exception& e) {
        fail(kSaveFailed, e);
        return false;
    }
}

void ScriptWindow::duplicate(const std::string& name) {
    try {
        const std::string source = around_.read(name);
        const std::size_t dot = std::min(name.rfind('.'), name.size());
        const std::string base = name.substr(0, dot) + "_copy", extension = name.substr(dot);
        const auto entries = around_.list();
        const auto taken = [&](const std::string& n) { return std::ranges::any_of(entries, [&](const Entry& e) { return !e.example && e.name == n; }); };
        std::string copy = base + extension;
        for (int n = 2; taken(copy); ++n) copy = base + std::to_string(n) + extension;
        around_.save(copy, source, false);
    } catch (const std::exception& e) {
        fail("Duplicate failed", e);
    }
}

void ScriptWindow::run() {
    if (blank(source_)) return say({false, "Nothing to run", "The editor is empty.", false});
    {
        const std::lock_guard lock(mutex_);
        if (std::exchange(running_, true)) return;
    }
    worker_ = std::jthread([this, name = name_, source = source_, seconds = seconds_] {
        Outcome o;
        try {
            o = outcome_of(around_.run(name, source, seconds));
        } catch (const std::exception& e) {
            o = {false, "Run failed", e.what(), false};
        }
        const std::lock_guard lock(mutex_);
        outcome_ = std::move(o);
        running_ = false;
    });
}

void ScriptWindow::validate() {
    try {
        const Value result = around_.validate(source_);
        say(result["ok"].as_bool(false) ? Outcome{true, "Valid op batch", "", false} : outcome_of(result));
    } catch (const std::exception& e) {
        fail("Validate failed", e);
    }
}

ScriptWindow::Outcome ScriptWindow::outcome_of(const Value& result) {
    const std::string printed = stripped(result["stdout"].as_string());
    std::string body;
    if (result["ok"].as_bool(false)) {
        body = printed;
        if (const Value& totals = result["summary"]["totals"]; totals.object()) {
            const auto count = [&](const char* what) { return std::to_string(totals[what].as_integer(0)) + " " + what; };
            body += (body.empty() ? "" : "\n\n") + std::string("Model: ") + count("parts") + ", " + count("vertices") + ", " + count("triangles") + ", " + count("faces") + ", " + count("materials");
        }
        if (const Array* const files = result["files"].array(); files && !files->empty()) {
            body += "\nFiles written: ";
            for (std::size_t i = 0; i < files->size(); ++i) body += (i ? ", " : "") + (*files)[i].as_string();
        }
        return {true, "OK", body, true};
    }
    const Value& error = result["error"];
    if (error["line"].is_number()) body += "line " + std::to_string(error["line"].as_integer(0)) + ": ";
    if (error["opIndex"].is_number()) body += "op " + std::to_string(error["opIndex"].as_integer(0)) + ": ";
    body += error["error"].as_string();
    if (error["hint"].string()) body += "\nHint: " + *error["hint"].string();
    if (!printed.empty()) body += "\n--- stdout ---\n" + printed;
    return {false, "Script failed (rolled back)", body, false};
}

std::pair<bool, std::optional<ScriptWindow::Outcome>> ScriptWindow::now() {
    const std::lock_guard lock(mutex_);
    return {running_, outcome_};
}

void ScriptWindow::say(Outcome o) {
    const std::lock_guard lock(mutex_);
    outcome_ = std::move(o);
}

bool ScriptWindow::json() const { return lower(name_).ends_with(".json"); }

void ScriptWindow::rename_as(const char* extension) {
    name_.resize(std::min(name_.rfind('.'), name_.size()));
    name_ += extension;
}

}  // namespace mason::editor
