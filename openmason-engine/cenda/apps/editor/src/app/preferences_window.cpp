#include "app/preferences_window.hpp"

#include "app/ui.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace mason::editor {

PreferencesWindow::PreferencesWindow(Editor editor) : e_(std::move(editor)) {}

void PreferencesWindow::open(std::string page) {
    open_ = true;
    if (!page.empty()) page_ = std::move(page);
    drafts_.clear();
    message_.clear();
    folder_ = e_.preferences.text(pref::kProjectsFolder);
}

void PreferencesWindow::draw() {
    if (!open_) return;
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowSize({em * 52, em * 34}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    if (ImGui::Begin("Preferences", &open_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        std::vector<const PreferencePage*> pages = std::as_const(e_.known.preference_pages).all();
        std::ranges::stable_sort(pages, {}, &PreferencePage::order);
        if (ImGui::BeginChild("##pages", {em * 11, 0}, ImGuiChildFlags_Borders)) {
            const auto entry = [&](const std::string& id, const std::string& title) {
                if (!ImGui::Selectable(title.c_str(), page_ == id)) return;
                page_ = id;
                message_.clear();
            };
            entry("general", "General");
            entry("appearance", "Appearance");
            entry("keyboard", "Keyboard");
            for (const PreferencePage* p : pages) entry("page:" + p->id, p->title);
            entry("plugins", "Plugins");
        }
        ImGui::EndChild();
        ImGui::SameLine();
        if (ImGui::BeginChild("##page")) {
            if (page_ == "general") general();
            else if (page_ == "appearance") appearance();
            else if (page_ == "keyboard") keyboard();
            else if (page_ == "plugins") plugins();
            for (const PreferencePage* p : pages) {
                if (page_ == "page:" + p->id) contributed(*p);
            }
        }
        ImGui::EndChild();
        e_.dialog.draw();
    }
    ImGui::End();
    if (!open_) e_.preferences.save();
}

void PreferencesWindow::general() {
    Preferences& p = e_.preferences;
    const float em = ImGui::GetFontSize();
    section("Projects");
    if (!picked_.empty()) folder_ = std::exchange(picked_, {}), p.set(pref::kProjectsFolder, folder_), e_.general_changed();
    ImGui::SetNextItemWidth(em * 26);
    ImGui::InputTextWithHint("##folder", "The standard folder", &folder_);
    if (ImGui::IsItemDeactivatedAfterEdit()) p.set(pref::kProjectsFolder, folder_), e_.general_changed();
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        e_.dialog.choose_folder("Projects Folder", from_utf8(folder_), [this](const fs::path& f) { picked_ = to_utf8(f); });
    }
    hint("Where the hub looks for projects and new ones are made.");
    section("Viewer");
    const auto slider = [&](const char* label, std::string_view key, float fallback) {
        float v = static_cast<float>(p.number(key, static_cast<double>(fallback)));
        ImGui::SetNextItemWidth(em * 16);
        if (ImGui::SliderFloat(label, &v, 0.1f, 5, "%.1f")) p.set_number(key, std::round(static_cast<double>(v) * 10) / 10);
    };
    slider("Turning", pref::kMouseSensitivity, 3);
    slider("Panning", pref::kPanSensitivity, 1);
    section("Model Editor");
    constexpr std::array<std::pair<const char*, const char*>, 5> steps{{{"1 Block (1.0)", "1.0"}, {"1/2 Block (0.5)", "0.5"}, {"1/4 Block (0.25)", "0.25"},
                                                                        {"1/8 Block (0.125)", "0.125"}, {"1/16 Block (0.0625)", "0.0625"}}};
    const double step = p.number(pref::kSnapStep, 0.5);
    const auto now = std::ranges::find_if(steps, [&](const auto& s) { return std::abs(std::stod(s.second) - step) < 1e-6; });
    ImGui::SetNextItemWidth(em * 16);
    if (ImGui::BeginCombo("Grid Snapping Increment", now == steps.end() ? "" : now->first)) {
        for (const auto& [name, value] : steps) {
            if (ImGui::Selectable(name, now != steps.end() && now->first == name)) p.set(pref::kSnapStep, value);
        }
        ImGui::EndCombo();
    }
    constexpr std::array<std::pair<const char*, const char*>, 2> displays{{{"Manual Toggle", "MANUAL_TOGGLE"}, {"Auto-Show on Selection", "AUTO_SHOW_ON_SELECT"}}};
    const bool manual = p.text(pref::kGizmoDisplay) == "MANUAL_TOGGLE";
    ImGui::SetNextItemWidth(em * 16);
    if (ImGui::BeginCombo("Gizmo Display Mode", displays[manual ? 0 : 1].first)) {
        for (const auto& [name, value] : displays) {
            if (ImGui::Selectable(name, manual == (std::string_view(value) == "MANUAL_TOGGLE"))) p.set(pref::kGizmoDisplay, value);
        }
        ImGui::EndCombo();
    }
    section("Performance");
    bool vsync = p.flag(pref::kVsync, true);
    if (ImGui::Checkbox("Wait for the screen (VSync)", &vsync)) p.set(pref::kVsync, vsync), e_.general_changed();
}

void PreferencesWindow::appearance() {
    Preferences& p = e_.preferences;
    section("Theme");
    const std::string now = p.text(pref::kTheme, "mason-spectrum-dark");
    for (const Theme* t : std::as_const(e_.known.themes).all()) {
        if (ImGui::RadioButton(t->name.c_str(), t->id == now)) p.set(pref::kTheme, t->id), e_.look_changed();
        hint(t->description);
    }
    section("Density");
    const Density density = density_from(p.text(pref::kDensity));
    for (const DensityInfo& d : kDensities) {
        if (ImGui::RadioButton(std::string(d.name).c_str(), &d - kDensities == static_cast<int>(density))) {
            p.set(pref::kDensity, d.id);
            e_.look_changed();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", std::string(d.description).c_str());
    }
    section("Size");
    bool follow = p.flag(pref::kDisplayScale, false);
    if (ImGui::Checkbox("Follow the display's scaling", &follow)) p.set(pref::kDisplayScale, follow), e_.look_changed();
}

void PreferencesWindow::keyboard() {
    const float em = ImGui::GetFontSize();
    ImGui::SetNextItemWidth(em * 16);
    ImGui::InputTextWithHint("##search", "Search commands", &search_);
    ImGui::SameLine();
    if (ImGui::Button("Reset All")) e_.keys.reset_all();
    if (!capturing_.empty()) {
        const KeyChord key = pressed_key();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            capturing_.clear();
        } else if (key) {
            if (const Command* other = e_.keys.conflict(capturing_, key)) message_ = "\"" + other->title + "\" had " + key.text() + " and has no key now.";
            else message_.clear();
            e_.keys.bind(capturing_, key);
            capturing_.clear();
        }
    }
    if (!message_.empty()) toned_text(Tone::warning, message_);
    if (!ImGui::BeginTable("##keys", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) return;
    ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, em * 12);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, em * 5);
    std::vector<const Command*> commands = std::as_const(e_.known.commands).all();
    std::ranges::stable_sort(commands, {}, &Command::category);
    std::string category;
    for (const Command* c : commands) {
        if (!lower(c->title).contains(lower(search_))) continue;
        if (c->category != category) {
            category = c->category;
            ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(category.c_str());
        }
        ImGui::PushID(c->id.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(c->title.c_str());
        ImGui::TableNextColumn();
        const std::string key = e_.keys.label_of(c->id);
        const std::string label = (capturing_ == c->id ? "Press a key..." : key.empty() ? "None" : key) + "##key";
        if (ImGui::Button(label.c_str(), {-1, 0})) capturing_ = c->id;
        ImGui::TableNextColumn();
        if (e_.keys.is_custom(c->id) && ImGui::Button("Reset")) e_.keys.reset(c->id);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void PreferencesWindow::plugins() {
    section("Plugins");
    if (e_.plugins.statuses().empty()) hint("No plugins are installed.");
    for (const PluginHost::Status& s : e_.plugins.statuses()) {
        ImGui::PushID(&s);
        ImGui::Text("%s %s", s.name.c_str(), s.version == "?" ? "" : s.version.c_str());
        ImGui::SameLine();
        if (s.state == PluginHost::State::active) toned_text(Tone::success, "Active");
        else toned_text(Tone::warning, "Not loaded: " + s.detail);
        hint(to_utf8(s.location));
        ImGui::Spacing();
        ImGui::PopID();
    }
    hint("Plugin API " + kPluginApi.text() + ". Plugins are read when Open Mason starts.");
}

void PreferencesWindow::contributed(const PreferencePage& page) {
    auto draft = drafts_.find(page.id);
    if (draft == drafts_.end()) draft = drafts_.emplace(page.id, e_.plugins.settings(page)).first;
    section(page.title.c_str());
    for (const auto& [name, property] : page.schema.properties) {
        if (!property.description.empty()) hint(property.description);
    }
    SchemaEditor editor;
    editor.pick = [this](bool folder, std::function<void(std::string)> done) {
        const auto chosen = [done](const fs::path& p) { done(to_utf8(p)); };
        if (folder) e_.dialog.choose_folder("Choose a Folder", {}, chosen);
        else e_.dialog.open_file("Choose a File", {}, {}, chosen);
    };
    if (editor.draw(page.schema, draft->second)) message_.clear();
    ImGui::Spacing();
    const bool changed = draft->second != e_.plugins.settings(page);
    ImGui::BeginDisabled(!changed);
    if (primary_button("Apply", {ImGui::GetFontSize() * 7, 0})) {
        std::string error;
        saved_ = e_.plugins.save_settings(page, draft->second, &error);
        message_ = saved_ ? "Saved." : "Not saved: " + error;
        if (saved_) drafts_.erase(page.id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Revert", {ImGui::GetFontSize() * 7, 0})) drafts_.erase(page.id), message_.clear();
    ImGui::EndDisabled();
    if (!message_.empty()) toned_text(saved_ ? Tone::success : Tone::error, message_);
}

}  // namespace mason::editor
