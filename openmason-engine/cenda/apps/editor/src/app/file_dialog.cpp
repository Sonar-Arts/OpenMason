#include "app/file_dialog.hpp"

#include "app/ui.hpp"
#include "core/project.hpp"

#include <imgui_stdlib.h>

#include <algorithm>

namespace mason::editor {

void FileDialog::open_file(std::string title, fs::path start, std::vector<std::string> extensions, Chosen chosen) {
    extensions_ = std::move(extensions);
    kind_ = Kind::open;
    ask(std::move(title), std::move(start), std::move(chosen));
}

void FileDialog::save_file(std::string title, fs::path start, std::string extension, Chosen chosen) {
    extensions_ = extension.empty() ? std::vector<std::string>{} : std::vector{std::move(extension)};
    kind_ = Kind::save;
    name_ = to_utf8(start.filename());
    if (!extensions_.empty() && lower(name_).ends_with(extensions_.front())) name_.resize(name_.size() - extensions_.front().size());
    ask(std::move(title), start.parent_path(), std::move(chosen));
}

void FileDialog::choose_folder(std::string title, fs::path start, Chosen chosen) {
    extensions_.clear();
    kind_ = Kind::folder;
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
        if (!is_folder && (kind_ == Kind::folder || (!extensions_.empty() &&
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

// True when a file was decided on: `take`, or without one what is typed. A file in the way makes the button say so.
bool FileDialog::draw_name(fs::path& take) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 8);
    const bool entered = ImGui::InputText("Name", &name_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool named = name_.find_first_not_of(" .") != std::string::npos && safe_file_name(name_) == name_;
    fs::path file = folder_ / from_utf8(name_);
    if (!extensions_.empty() && lower(to_utf8(file.extension())) != extensions_.front()) file += extensions_.front();
    std::error_code ec;
    const bool taken = named && fs::exists(file, ec);
    if (taken) toned_text(Tone::warning, to_utf8(file.filename()) + " is there already.");
    else ImGui::TextDisabled("%s", named ? to_utf8(file.filename()).c_str() : "");
    // A double click on a file and Enter are too quick to replace one with.
    const bool quick = (entered || !take.empty()) && named && !taken;
    ImGui::BeginDisabled(!named);
    const ImVec2 size{ImGui::GetFontSize() * 10, 0};
    const bool pressed = taken ? danger_button("Replace###save", size) : primary_button("Save###save", size);
    ImGui::EndDisabled();
    take = file;
    return named && (pressed || quick);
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
        if (kind_ == Kind::open && fs::is_regular_file(p, ec)) finish(p);
        else enter(p);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "Filter", &filter_);
    if (!error_.empty()) toned_text(Tone::error, error_);

    fs::path go, take;
    const float rows = kind_ == Kind::save ? 3 : 1;
    if (ImGui::BeginChild("##entries", {0, -rows * ImGui::GetFrameHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y}, ImGuiChildFlags_Borders)) {
        const std::string wanted = lower(filter_);
        for (const Entry& e : entries_) {
            if (!lower(e.name).contains(wanted)) continue;
            const std::string text = e.folder ? e.name + "/" : e.name;
            if (ImGui::Selectable(text.c_str(), selected_ == e.name, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_NoAutoClosePopups)) {
                selected_ = e.name;
                if (kind_ == Kind::save && !e.folder) name_ = to_utf8(from_utf8(e.name).stem());
                if (ImGui::IsMouseDoubleClicked(0)) (e.folder ? go : take) = folder_ / from_utf8(e.name);
            }
        }
    }
    ImGui::EndChild();

    const auto chosen = std::ranges::find(entries_, selected_, &Entry::name);
    const bool picked = chosen != entries_.end();
    if (kind_ == Kind::save) {
        if (!draw_name(take)) take.clear();
    } else {
        const bool ready = kind_ == Kind::folder || (picked && !chosen->folder);
        ImGui::BeginDisabled(!ready);
        if (primary_button(kind_ == Kind::folder ? "Use This Folder" : "Open", {em * 10, 0}) || (ready && dialog_confirmed() && !ImGui::IsAnyItemActive())) {
            take = picked ? folder_ / from_utf8(selected_) : folder_;
        }
        ImGui::EndDisabled();
    }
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
