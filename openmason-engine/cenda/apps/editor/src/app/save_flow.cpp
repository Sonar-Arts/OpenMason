#include "app/save_flow.hpp"

#include "app/ui.hpp"
#include "core/log.hpp"

#include <utility>

namespace mason::editor {

namespace {
constexpr const char* kTrouble = "Not Saved";
}

void SaveFlow::stop() {
    queue_.clear();
    then_ = nullptr;
    agreed_ = nullptr;
    left_out_.clear();
}

void SaveFlow::save(std::vector<std::shared_ptr<Savable>> what) {
    queue_ = std::move(what);
    then_ = nullptr;
    several_ = queue_.size() > 1;
    left_out_.clear();
    go_on();
}

void SaveFlow::save_as(std::shared_ptr<Savable> what) {
    queue_ = {std::move(what)};
    then_ = nullptr;
    several_ = false;
    ask_where();
}

void SaveFlow::before_closing(const std::vector<std::shared_ptr<Savable>>& what, std::function<void()> then, Leaving leaving) {
    stop();
    for (const auto& s : what) {
        if (s->unsaved()) queue_.push_back(s);
    }
    if (queue_.empty()) return then();
    then_ = std::move(then);
    ask_ = true;
    leaving_ = leaving;
    const FileType* const one = leaving == Leaving::documents && queue_.size() == 1 ? known_.file_types.find(queue_.front()->type()) : nullptr;
    unsaved_title_ = leaving == Leaving::for_the_hub ? "Return to Home Screen" : one ? "Unsaved " + (one->document.empty() || one->name.ends_with("Document") ? one->name : one->document) : "Unsaved Changes";
}

void SaveFlow::go_on() {
    if (queue_.empty()) {
        if (const auto then = std::exchange(then_, nullptr)) then();
        else if (const std::string titles = std::exchange(left_out_, {}); !titles.empty() && on_left_out) on_left_out(titles);
        return;
    }
    const auto write = [this] {
        error_.clear();
        if (settle(queue_.front()->save(false, &error_))) go_on();
    };
    if (then_ || !several_) return unless_held(write);
    if (may_write_first()) write();
    else go_on();
}

bool SaveFlow::may_write_first() {
    const std::shared_ptr<Savable> first = queue_.front();
    if (first == std::exchange(agreed_, nullptr) || !hold) return true;
    const Held held = hold(*first, [this, first] {
        const bool idle = queue_.empty();
        agreed_ = first;
        queue_.push_back(first);
        if (idle) several_ = true, go_on();
    });
    if (held == Held::no) return true;
    if (held == Held::refused) left_out_ += (left_out_.empty() ? "" : ", ") + first->title();
    queue_.erase(queue_.begin());
    return false;
}

void SaveFlow::unless_held(std::function<void()> then) {
    const std::shared_ptr<Savable> first = queue_.front();
    const auto later = [this, first, then] {
        if (!queue_.empty() && queue_.front() == first) then();
    };
    if (!hold || hold(*first, later) == Held::no) then();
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
    const std::optional<fs::path> own = starts_at ? starts_at(s) : std::nullopt;
    const fs::path start = own ? *own : s.path().empty() ? folder_(s.type()) / from_utf8(safe_file_name(s.file_name())) : s.path();
    dialog_.save_file("Save " + s.title() + " As", start, t ? t->extension : "", [this](const fs::path& p) {
        if (!queue_.empty()) unless_held([this, p] { write_as(p); });
    });
}

void SaveFlow::write_as(const fs::path& file) {
    error_.clear();
    if (settle(queue_.front()->save_as(file, &error_))) go_on();
}

void SaveFlow::draw() {
    if (std::exchange(ask_, false)) ImGui::OpenPopup(unsaved_title_.c_str());
    if (std::exchange(ask_trouble_, false)) ImGui::OpenPopup(kTrouble);
    draw_unsaved();
    draw_trouble();
}

// The Java editor's questions: one about the project, whatever in it is unsaved, and one about a document. Only here several can be
// open, so what is unsaved besides the project is listed.
void SaveFlow::draw_unsaved() {
    if (unsaved_title_.empty()) return;
    const bool documents = leaving_ == Leaving::documents;
    if (!begin_dialog(unsaved_title_.c_str(), documents ? 380 : 420)) return;
    if (queue_.empty()) {
        ImGui::CloseCurrentPopup();
        return end_dialog();
    }
    const auto type_of = [&](const Savable& s) { return known_.file_types.find(s.type()); };
    const auto list = [&] {
        for (const auto& s : queue_) {
            const FileType* t = type_of(*s);
            ImGui::BulletText("%s%s", s->title().c_str(), t ? (" (" + t->name + ")").c_str() : "");
        }
    };
    if (documents && queue_.size() == 1) {
        const FileType* t = type_of(*queue_.front());
        const std::string what = !t ? "document" : t->document.empty() ? lower(t->name) : t->document + " document";
        ImGui::TextWrapped("The %s '%s' has unsaved changes. Save them first?", what.c_str(), queue_.front()->title().c_str());
    } else if (documents) {
        ImGui::TextWrapped("These have unsaved changes. Save them first?");
        list();
    } else {
        ImGui::TextWrapped("Do you want to save your project before %s?", leaving_ == Leaving::for_the_hub ? "returning to the Home Screen" : "closing");
        if (queue_.size() > 1 || queue_.front()->type() != "omp") ImGui::Spacing(), list();
        ImGui::Spacing();
        ImGui::TextWrapped("Any unsaved changes will be lost.");
    }
    DialogButtons buttons;
    const bool save = buttons.primary("Save");
    const bool drop = documents ? buttons.danger("Don't Save", true, DialogButtons::Enter::off) : buttons.plain("Don't Save");
    const bool cancel = buttons.cancel();
    if (save || drop || cancel) ImGui::CloseCurrentPopup();
    end_dialog();
    if (save) {
        go_on();
    } else if (drop) {
        queue_.clear();
        if (const auto then = std::exchange(then_, nullptr)) then();
    } else if (cancel) {
        stop();
    }
}

// A file that could not be written, or that somebody else wrote meanwhile. The Java editor does not look.
void SaveFlow::draw_trouble() {
    if (!begin_dialog(kTrouble, 420)) return;
    if (queue_.empty()) {
        ImGui::CloseCurrentPopup();
        return end_dialog();
    }
    const bool changed = trouble_ == SaveResult::changed;
    ImGui::TextWrapped("%s", queue_.front()->title().c_str());
    toned_text(changed ? Tone::warning : Tone::error, error_);
    if (changed) hint("Overwrite puts what is open here in its place. Save As keeps both.");
    DialogButtons buttons;
    const bool again = changed ? buttons.danger("Overwrite", true, DialogButtons::Enter::off) : buttons.primary("Try Again");
    const bool elsewhere = buttons.plain("Save As...");
    const bool cancel = buttons.cancel();
    if (again || elsewhere || cancel) ImGui::CloseCurrentPopup();
    end_dialog();
    if (again) {
        error_.clear();
        if (settle(queue_.front()->save(changed, &error_))) go_on();
    } else if (elsewhere) {
        ask_where();
    } else if (cancel) {
        stop();
    }
}

}  // namespace mason::editor
