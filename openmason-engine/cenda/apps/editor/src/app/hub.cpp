#include "app/hub.hpp"

#include "app/ui.hpp"

#include <imgui_stdlib.h>

#include <algorithm>

namespace mason::editor {

namespace {
std::string day_and_time(const std::string& iso) {
    std::string s = iso.substr(0, 16);
    if (s.size() > 10) s[10] = ' ';
    return s;
}
}  // namespace

void Hub::draw() {
    const float em = ImGui::GetFontSize();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {em * 1.2f, em});
    ImGui::BeginChild("##hub", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
    ImGui::TextUnformatted("Open Mason");
    ImGui::PopFont();
    if (primary_button("New Project...", {em * 10, 0})) new_project();
    ImGui::SameLine();
    if (ImGui::Button("Open Project...", {em * 10, 0})) {
        dialog_.open_file("Open Project", projects_.base(), {std::string(kProjectExtension)}, [this](const fs::path& p) { actions_.open(p); });
    }
    ImGui::SameLine();
    if (ImGui::Button("Continue Without Project")) actions_.without_project();
    if (!error_.empty()) toned_text(Tone::error, error_);
    ImGui::Spacing();
    if (ImGui::BeginTabBar("##hub-tabs")) {
        if (ImGui::BeginTabItem("Projects")) {
            draw_projects();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Templates")) {
            draw_templates();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    draw_new_dialog();
    draw_name_dialogs();
    dialog_.draw();
    ImGui::EndChild();
}

void Hub::draw_projects() {
    const float em = ImGui::GetFontSize();
    ImGui::SetNextItemWidth(em * 20);
    ImGui::InputTextWithHint("##search", "Search projects", &search_);
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) projects_.refresh();
    const std::vector<ProjectEntry> entries = projects_.search(search_);
    const auto chosen = std::ranges::find(entries, selected_, &ProjectEntry::path);
    const float details = em * 24;
    if (ImGui::BeginTable("##projects", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable,
                          {ImGui::GetContentRegionAvail().x - details - ImGui::GetStyle().ItemSpacing.x, 0})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2);
        ImGui::TableSetupColumn("Folder", ImGuiTableColumnFlags_WidthStretch, 4);
        ImGui::TableSetupColumn("Last Opened", ImGuiTableColumnFlags_WidthFixed, em * 10);
        ImGui::TableHeadersRow();
        for (const ProjectEntry& e : entries) {
            ImGui::PushID(to_utf8(e.path).c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(e.name.c_str(), e.path == selected_, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                selected_ = e.path;
                if (ImGui::IsMouseDoubleClicked(0) && !e.missing) actions_.open(e.path);
            }
            ImGui::TableNextColumn();
            if (e.missing) toned_text(Tone::warning, "Missing: " + to_utf8(e.path));
            else ImGui::TextDisabled("%s", to_utf8(e.path.parent_path()).c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", day_and_time(e.last_opened).c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::SameLine();
    if (ImGui::BeginChild("##details", {0, 0}, ImGuiChildFlags_Borders)) {
        if (chosen != entries.end()) draw_details(*chosen);
        else hint(entries.empty() ? "No projects in " + to_utf8(projects_.base()) : "Choose a project.");
    }
    ImGui::EndChild();
}

void Hub::draw_details(const ProjectEntry& e) {
    section(e.name.c_str());
    hint(to_utf8(e.path));
    if (e.external) hint("Outside the projects folder");
    if (!e.description.empty()) ImGui::TextWrapped("%s", e.description.c_str());
    ImGui::Spacing();
    ImGui::BeginDisabled(e.missing);
    if (primary_button("Open", {-1, 0})) actions_.open(e.path);
    if (ImGui::Button("Rename...", {-1, 0})) {
        name_ = e.name;
        dialog_error_.clear();
        ask_rename_ = true;
    }
    ImGui::EndDisabled();
    if (e.missing) {
        if (ImGui::Button("Remove from List", {-1, 0})) projects_.forget(e.path);
    } else if (ImGui::Button("Delete...", {-1, 0})) {
        dialog_error_.clear();
        ask_delete_ = true;
    }
}

void Hub::draw_templates() {
    if (!ImGui::BeginChild("##templates")) return ImGui::EndChild();
    std::string category;
    std::vector<const ProjectTemplate*> all = known_.templates.all();
    std::ranges::stable_sort(all, {}, &ProjectTemplate::category);
    for (const ProjectTemplate* t : all) {
        if (t->category != category) section((category = t->category).c_str());
        ImGui::PushID(t->id.c_str());
        ImGui::TextUnformatted(t->name.c_str());
        hint(t->description);
        for (const auto& [what, value] : t->facts) hint(what + ": " + value);
        if (ImGui::Button("New Project from This...")) ask_new(*t);
        ImGui::Spacing();
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void Hub::ask_new(const ProjectTemplate& t) {
    template_ = t.id;
    target_ = t.target;
    if (target_.empty()) {
        const auto targets = known_.targets.all();
        target_ = targets.empty() ? "" : targets.front()->id;
    }
    ask_new_ = true;
}

void Hub::draw_new_dialog() {
    constexpr const char* title = "New Project";
    if (ask_new_) {
        ask_new_ = false;
        if (!known_.templates.find(template_)) {
            ask_new(*known_.templates.all().front());
            ask_new_ = false;
        }
        name_.clear();
        folder_ = to_utf8(projects_.base());
        dialog_error_.clear();
        ImGui::OpenPopup(title);
    }
    if (!begin_dialog(title, 520)) return;
    const float em = ImGui::GetFontSize();
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(em * 24);
    ImGui::InputText("Name", &name_);
    ImGui::SetNextItemWidth(em * 24);
    ImGui::InputText("Folder", &folder_);
    ImGui::SameLine();
    if (ImGui::SmallButton("Browse...")) {
        dialog_.choose_folder("Project Folder", from_utf8(folder_), [this](const fs::path& p) { picked_folder_ = to_utf8(p); });
    }
    if (!picked_folder_.empty()) folder_ = std::exchange(picked_folder_, {});
    const ProjectTemplate* t = known_.templates.find(template_);
    ImGui::SetNextItemWidth(em * 24);
    if (ImGui::BeginCombo("Template", t ? t->name.c_str() : "")) {
        for (const ProjectTemplate* other : known_.templates.all()) {
            if (!ImGui::Selectable(other->name.c_str(), other == t)) continue;
            template_ = other->id;
            if (!other->target.empty()) target_ = other->target;
        }
        ImGui::EndCombo();
    }
    // A template made for a game stays with it.
    ImGui::BeginDisabled(t && !t->target.empty());
    const GameTarget* target = known_.targets.find(target_);
    ImGui::SetNextItemWidth(em * 24);
    if (ImGui::BeginCombo("Game", target ? target->name.c_str() : "None")) {
        if (ImGui::Selectable("None", target_.empty())) target_.clear();
        for (const GameTarget* g : known_.targets.all()) {
            if (ImGui::Selectable(g->name.c_str(), g == target)) target_ = g->id;
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    const std::string safe = name_.find_first_not_of(' ') == std::string::npos ? "" : safe_file_name(name_);
    const fs::path place = from_utf8(folder_) / from_utf8(safe);
    std::error_code ec;
    const bool taken = !safe.empty() && fs::exists(place / from_utf8(safe + std::string(kProjectExtension)), ec);
    if (taken) toned_text(Tone::error, "There is a project of that name.");
    else hint(safe.empty() ? "Give it a name." : to_utf8(place));
    ImGui::Spacing();
    const bool ready = !safe.empty() && !taken && !folder_.empty() && t;
    ImGui::BeginDisabled(!ready);
    if ((primary_button("Create", {em * 8, 0}) || (ready && dialog_confirmed())) && ready) {
        ImGui::CloseCurrentPopup();
        actions_.create(name_, place, *t, target_);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {em * 8, 0}) || (!dialog_.is_open() && dialog_cancelled())) ImGui::CloseCurrentPopup();
    dialog_.draw();
    end_dialog();
}

void Hub::draw_name_dialogs() {
    const float em = ImGui::GetFontSize();
    if (std::exchange(ask_rename_, false)) ImGui::OpenPopup("Rename Project");
    if (std::exchange(ask_delete_, false)) ImGui::OpenPopup("Delete Project");
    if (begin_dialog("Rename Project", 420)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(em * 22);
        ImGui::InputText("Name", &name_);
        if (!dialog_error_.empty()) toned_text(Tone::error, dialog_error_);
        const bool ready = name_.find_first_not_of(' ') != std::string::npos;
        ImGui::BeginDisabled(!ready);
        if ((primary_button("Rename", {em * 8, 0}) || dialog_confirmed()) && ready) {
            if (const auto now = projects_.rename(selected_, name_, &dialog_error_)) {
                selected_ = *now;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em * 8, 0}) || dialog_cancelled()) ImGui::CloseCurrentPopup();
        end_dialog();
    }
    if (begin_dialog("Delete Project", 460)) {
        ImGui::TextWrapped("%s", to_utf8(selected_).c_str());
        hint("Deletes the project file. Models and textures beside it stay.");
        if (!dialog_error_.empty()) toned_text(Tone::error, dialog_error_);
        if (danger_button("Delete", {em * 8, 0}) && projects_.remove(selected_, &dialog_error_)) {
            selected_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em * 8, 0}) || dialog_cancelled()) ImGui::CloseCurrentPopup();
        end_dialog();
    }
}

}  // namespace mason::editor
