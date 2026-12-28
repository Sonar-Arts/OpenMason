#include "app/file_dialog.hpp"

#include "app/ui.hpp"

#include <imgui_stdlib.h>

#include <algorithm>

namespace mason::editor {

void FileDialog::open_file(std::string title, fs::path start, std::vector<std::string> extensions, Chosen chosen) {
    extensions_ = std::move(extensions);
    folders_only_ = false;
    ask(std::move(title), std::move(start), std::move(chosen));
}

void FileDialog::choose_folder(std::string title, fs::path start, Chosen chosen) {
    extensions_.clear();
    folders_only_ = true;
    ask(std::move(title), std::move(start), std::move(chosen));
}

void FileDialog::ask(std::string title, fs::path start, Chosen chosen) {
    title_ = std::move(title);
    chosen_ = std::move(chosen);
    std::error_code ec;
    if (fs::is_regular_file(start, ec)) start = start.parent_path();
    while (!fs::is_directory(start, ec) && start.has_relative_path()) start = start.parent_path();
    enter(fs::is_directory(start, ec) ? start : fs::current_path(ec));
    open_ = appear_ = true;
}

void FileDialog::enter(const fs::path& folder) {
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    if (ec) {
        error_ = "Cannot open " + to_utf8(folder) + ": " + ec.message();
        return;
    }
    error_.clear();
    folder_ = normalized(folder);
    typed_ = to_utf8(folder_);
    selected_.clear();
    filter_.clear();
    entries_.clear();
    for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
        const std::string name = to_utf8(it->path().filename());
        std::error_code unreadable;
        const bool is_folder = it->is_directory(unreadable);
        if (name.starts_with('.')) continue;
        if (!is_folder && (folders_only_ || (!extensions_.empty() &&
                                             std::ranges::find(extensions_, lower(to_utf8(it->path().extension()))) == extensions_.end()))) {
            continue;
        }
        entries_.push_back({name, is_folder});
    }
    std::ranges::sort(entries_, [](const Entry& a, const Entry& b) {
        return a.folder != b.folder ? a.folder : lower(a.name) < lower(b.name);
    });
}

void FileDialog::finish(const fs::path& p) {
    open_ = false;
    ImGui::CloseCurrentPopup();
    if (const Chosen chosen = std::exchange(chosen_, nullptr)) chosen(p);
}

void FileDialog::draw() {
    if (!open_) return;
    const std::string id = title_ + "###file-dialog";
    if (appear_) ImGui::OpenPopup(id.c_str());
    appear_ = false;
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({em * 44, em * 30}, ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(id.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) return;

    if (ImGui::Button("Up")) enter(folder_.parent_path());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-em * 13);
    if (ImGui::InputText("##path", &typed_, ImGuiInputTextFlags_EnterReturnsTrue)) {
        const fs::path p = from_utf8(typed_);
        std::error_code ec;
        if (!folders_only_ && fs::is_regular_file(p, ec)) finish(p);
        else enter(p);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Filter", &filter_);
    if (!error_.empty()) toned_text(Tone::error, error_);

    fs::path go, take;
    if (ImGui::BeginChild("##entries", {0, -ImGui::GetFrameHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y}, ImGuiChildFlags_Borders)) {
        const std::string wanted = lower(filter_);
        for (const Entry& e : entries_) {
            if (!lower(e.name).contains(wanted)) continue;
            const std::string text = e.folder ? e.name + "/" : e.name;
            if (ImGui::Selectable(text.c_str(), selected_ == e.name, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_NoAutoClosePopups)) {
                selected_ = e.name;
                if (ImGui::IsMouseDoubleClicked(0)) (e.folder ? go : take) = folder_ / from_utf8(e.name);
            }
        }
    }
    ImGui::EndChild();

    const auto chosen = std::ranges::find(entries_, selected_, &Entry::name);
    const bool picked = chosen != entries_.end();
    const bool ready = folders_only_ || (picked && !chosen->folder);
    ImGui::BeginDisabled(!ready);
    if (primary_button(folders_only_ ? "Use This Folder" : "Open", {em * 10, 0}) || (ready && dialog_confirmed() && !ImGui::IsAnyItemActive())) {
        take = picked ? folder_ / from_utf8(selected_) : folder_;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {em * 7, 0}) || dialog_cancelled()) {
        open_ = false;
        chosen_ = nullptr;
        ImGui::CloseCurrentPopup();
    }
    if (!go.empty()) enter(go);
    if (!take.empty()) finish(take);
    ImGui::EndPopup();
}

}  // namespace mason::editor
