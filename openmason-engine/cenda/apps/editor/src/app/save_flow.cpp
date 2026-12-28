#include "app/save_flow.hpp"

#include "app/ui.hpp"
#include "core/log.hpp"

#include <utility>

namespace mason::editor {

namespace {
constexpr const char *kUnsaved = "Unsaved Changes", *kTrouble = "Not Saved";
}

void SaveFlow::stop() {
    queue_.clear();
    then_ = nullptr;
}

void SaveFlow::save(std::vector<std::shared_ptr<Savable>> what) {
    queue_ = std::move(what);
    then_ = nullptr;
    go_on();
}

void SaveFlow::save_as(std::shared_ptr<Savable> what) {
    queue_ = {std::move(what)};
    then_ = nullptr;
    ask_where();
}

void SaveFlow::before_closing(const std::vector<std::shared_ptr<Savable>>& what, std::function<void()> then) {
    stop();
    for (const auto& s : what) {
        if (s->unsaved()) queue_.push_back(s);
    }
    if (queue_.empty()) return then();
    then_ = std::move(then);
    ask_ = true;
}

void SaveFlow::go_on() {
    while (!queue_.empty()) {
        error_.clear();
        if (!settle(queue_.front()->save(false, &error_))) return;
    }
    if (const auto then = std::exchange(then_, nullptr)) then();
}

bool SaveFlow::settle(SaveResult r) {
    if (r == SaveResult::saved) {
        if (on_saved) on_saved(*queue_.front());
        queue_.erase(queue_.begin());
        return true;
    }
    if (r == SaveResult::nowhere) {
        ask_where();
        return false;
    }
    log_warning("{} not saved: {}", queue_.front()->title(), error_);
    trouble_ = r;
    ask_trouble_ = true;
    return false;
}

void SaveFlow::ask_where() {
    const Savable& s = *queue_.front();
    const FileType* t = known_.file_types.find(s.type());
    const fs::path start = s.path().empty() ? folder_() / from_utf8(safe_file_name(s.title())) : s.path();
    dialog_.save_file("Save " + s.title() + " As", start, t ? t->extension : "", [this](const fs::path& p) {
        if (queue_.empty()) return;
        error_.clear();
        if (settle(queue_.front()->save_as(p, &error_))) go_on();
    });
}

void SaveFlow::draw() {
    const float em = ImGui::GetFontSize();
    if (std::exchange(ask_, false)) ImGui::OpenPopup(kUnsaved);
    if (std::exchange(ask_trouble_, false)) ImGui::OpenPopup(kTrouble);
    if (begin_dialog(kUnsaved, 460)) {
        if (queue_.size() == 1) {
            ImGui::TextWrapped("%s has changes that are not saved.", queue_.front()->title().c_str());
        } else {
            ImGui::TextUnformatted("These have changes that are not saved:");
            for (const auto& s : queue_) {
                const FileType* t = known_.file_types.find(s->type());
                ImGui::BulletText("%s%s", s->title().c_str(), t ? (" (" + t->name + ")").c_str() : "");
            }
        }
        ImGui::Spacing();
        if (primary_button(queue_.size() > 1 ? "Save All###save" : "Save###save", {em * 7, 0}) || dialog_confirmed()) {
            ImGui::CloseCurrentPopup();
            go_on();
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't Save", {em * 7, 0})) {
            ImGui::CloseCurrentPopup();
            queue_.clear();
            if (const auto then = std::exchange(then_, nullptr)) then();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em * 7, 0}) || dialog_cancelled()) {
            stop();
            ImGui::CloseCurrentPopup();
        }
        end_dialog();
    }
    if (begin_dialog(kTrouble, 480)) {
        if (queue_.empty()) {
            ImGui::CloseCurrentPopup();
            return end_dialog();
        }
        const bool changed = trouble_ == SaveResult::changed;
        ImGui::TextWrapped("%s", queue_.front()->title().c_str());
        toned_text(changed ? Tone::warning : Tone::error, error_);
        if (changed) hint("Overwrite puts what is open here in its place. Save As keeps both.");
        ImGui::Spacing();
        if (changed ? danger_button("Overwrite", {em * 8, 0}) : ImGui::Button("Try Again", {em * 8, 0})) {
            ImGui::CloseCurrentPopup();
            error_.clear();
            if (settle(queue_.front()->save(changed, &error_))) go_on();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save As...", {em * 8, 0})) {
            ImGui::CloseCurrentPopup();
            ask_where();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em * 7, 0}) || dialog_cancelled()) {
            stop();
            ImGui::CloseCurrentPopup();
        }
        end_dialog();
    }
}

}  // namespace mason::editor
