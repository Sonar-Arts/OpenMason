#include "app/agent/prompts_view.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <misc/cpp/imgui_stdlib.h>
#include <utility>

namespace mason::editor {

using agent::WriteRoot;

namespace {

constexpr const char* kApproval = "Agent Request##approvalDialog";
constexpr const char* kSheet = "Save Sheet##saveSheetDialog";
constexpr float kColumn = 90;

// On one line, as in the Java editor: a path can be read there.
void tip(const std::string& text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

// Opens it when it is not yet, but not over another dialog: that would close it.
bool begin_prompt(const char* title, float width) {
    if (!ImGui::IsPopupOpen(title)) {
        if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return false;
        ImGui::OpenPopup(title);
    }
    return begin_dialog(title, width);
}

void label(const char* text) {
    ImGui::TextUnformatted(text);
    ImGui::SameLine(points(kColumn));
}

// The names in a folder that are wanted, without hidden ones, in the order of the alphabet.
template <typename F>
std::vector<std::string> names_in(const fs::path& folder, F wanted) {
    constexpr std::size_t kMost = 200;
    std::vector<std::string> out;
    std::error_code e;
    for (fs::directory_iterator at(folder, e), end; !e && at != end; at.increment(e)) {
        std::string name = to_utf8(at->path().filename());
        if (!name.starts_with('.') && wanted(*at, name)) out.push_back(std::move(name));
    }
    std::ranges::sort(out, {}, [](const std::string& s) { return std::pair(lower(s), s); });
    if (out.size() > kMost) out.resize(kMost);
    return out;
}

bool is_folder(const fs::directory_entry& entry, const std::string&) {
    std::error_code e;
    return entry.is_directory(e);
}

std::string without(std::string name, const std::string& extension) {
    if (lower(name).ends_with(extension)) name.resize(name.size() - extension.size());
    return name;
}

}  // namespace

void PromptsView::draw() {
    draw_approval();
    draw_sheet();
}

void PromptsView::draw_approval() {
    if (saves_first_) {
        if (around_.saving()) return;  // it may ask where: this would be in the way
        saves_first_ = false;
        if (!around_.unsaved()) return approvals_.answer(agent::Decision::approved);
    }
    const auto pending = approvals_.pending();
    if (!pending) {
        if (ImGui::IsPopupOpen(kApproval) && begin_dialog(kApproval, 520)) ImGui::CloseCurrentPopup(), end_dialog();
        return;
    }
    if (!begin_prompt(kApproval, 520)) return;
    const agent::Approval& q = pending->question;
    ImGui::TextWrapped("%s", q.title.c_str());
    ImGui::Spacing();
    for (const std::string& line : q.details) ImGui::BulletText("%s", line.c_str());
    const bool unsaved = around_.unsaved();
    if (unsaved) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos();
        toned_text(Tone::warning, "The current model has unsaved changes and will be replaced.");
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Times out in %ds", pending->seconds_left);
    DialogButtons buttons;
    const bool yes = buttons.primary("Approve", true, DialogButtons::Enter::off);  // takes a click: Enter never says yes to an agent
    const bool save = unsaved && buttons.plain("Save Current First, Then Approve");
    const bool no = buttons.cancel("Deny");
    if (yes || save || no) ImGui::CloseCurrentPopup();
    end_dialog();
    if (yes) approvals_.answer(agent::Decision::approved);
    else if (no) approvals_.answer(agent::Decision::declined);
    else if (save) saves_first_ = true, around_.save();
}

void PromptsView::choose_root(WriteRoot root, const agent::SaveSheetQuestion& q) {
    root_ = root;
    folder_ = agent::name_of(root) == q.root ? q.folder : root == sandbox_.root_of(*kind_) ? sandbox_.folder_of(*kind_) : "";
}

void PromptsView::begin(const agent::SaveSheetQuestion& q) {
    error_.clear(), new_folder_.clear(), looked_.clear(), root_.reset(), folder_.clear();
    kind_ = around_.kind(q.kind);
    const auto roots = sandbox_.present();
    const auto wanted = std::ranges::find(roots, q.root, [](const auto& r) { return agent::name_of(r.first); });
    if (!roots.empty() && kind_) choose_root(wanted == roots.end() ? roots.front().first : wanted->first, q);
    name_ = without(q.name, q.extension);
}

fs::path PromptsView::folder() const {
    const auto root = root_ ? sandbox_.path(*root_) : std::nullopt;
    return root ? *root / from_utf8(folder_) : fs::path();
}

std::string PromptsView::file_name() const {
    if (name_.find_first_not_of(' ') == std::string::npos) return "";
    return without(name_, kind_->extension) + (lower(name_).ends_with(kind_->extension) ? name_.substr(name_.size() - kind_->extension.size()) : kind_->extension);
}

void PromptsView::look() {
    const fs::path here = folder();
    if (here == looked_) return;
    looked_ = here;
    files_ = names_in(here, [&](const fs::directory_entry& entry, const std::string& name) {
        std::error_code e;
        return entry.is_regular_file(e) && lower(name).ends_with(kind_->extension);
    });
    folders_ = root_ ? names_in(sandbox_.path(*root_).value_or(fs::path()), is_folder) : std::vector<std::string>();
    if (!folder_.empty()) {
        for (const std::string& below : names_in(here, is_folder)) folders_.push_back(folder_ + "/" + below);
    }
}

void PromptsView::accept(const fs::path& file, const char* outside) {
    try {
        gate_.answer({agent::SaveSheetAnswer::Status::saved, sandbox_.check(*kind_, file).path});
    } catch (const agent::Refusal& e) {
        error_ = std::string(outside) + e.what();
    }
}

void PromptsView::draw_sheet() {
    const auto pending = gate_.pending();
    if (!pending) {
        shown_ = nullptr;
        if (ImGui::IsPopupOpen(kSheet) && begin_dialog(kSheet, 560)) ImGui::CloseCurrentPopup(), end_dialog();
        return;
    }
    const agent::SaveSheetQuestion& q = pending->question;
    if (pending->id != shown_) begin(q), shown_ = pending->id;
    if (!kind_) return gate_.answer({agent::SaveSheetAnswer::Status::unavailable, {}});  // a plugin's that is gone
    if (!begin_prompt(kSheet, 560)) return;

    ImGui::TextWrapped("%s", q.title.c_str());
    for (const std::string& line : q.details) ImGui::BulletText("%s", line.c_str());
    if (q.saves_model_first) {
        ImGui::PushTextWrapPos();
        toned_text(Tone::warning, "The model is unsaved; its .omo will be written first, then this export.");
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();

    const auto roots = sandbox_.present();
    if (roots.empty()) toned_text(Tone::error, "No writable root is available in this session.");
    label("Where");
    for (std::size_t i = 0; i < roots.size(); ++i) {
        const auto& [root, path] = roots[i];
        if (i > 0) ImGui::SameLine();
        const auto game = root == WriteRoot::target ? sandbox_.game() : std::nullopt;
        const std::string text = root == WriteRoot::project ? "Project" : root == WriteRoot::exports ? "Exports" : game ? game->name + " resources" : "Game resources";
        if (ImGui::RadioButton((text + "##root_" + std::string(agent::name_of(root))).c_str(), root_ == root) && root_ != root) choose_root(root, q), error_.clear();
        tip(to_utf8(path));
    }
    if (!root_ && !roots.empty()) choose_root(roots.front().first, q);

    label("Folder");
    ImGui::SetNextItemWidth(points(300));
    ImGui::InputText("##sheetFolder", &folder_);
    ImGui::SameLine();
    look();
    ImGui::SetNextItemWidth(points(120));
    if (ImGui::BeginCombo("##sheetSubfolders", "Browse")) {
        if (ImGui::Selectable("(root)", folder_.empty())) folder_.clear();
        for (const std::string& f : folders_) {
            if (ImGui::Selectable(f.c_str(), f == folder_)) folder_ = f;
        }
        ImGui::EndCombo();
    }
    label("");
    ImGui::SetNextItemWidth(points(200));
    ImGui::InputTextWithHint("##sheetNewFolder", "new sub-folder", &new_folder_);
    ImGui::SameLine();
    if (ImGui::Button("Add folder") && new_folder_.find_first_not_of(' ') != std::string::npos) {
        try {
            const std::string plain = agent::plain_file_name(new_folder_);
            folder_ += (folder_.empty() ? "" : "/") + plain;
            new_folder_.clear(), error_.clear();
        } catch (const agent::Refusal& e) {
            error_ = e.what();
        }
    }

    label("Name");
    ImGui::SetNextItemWidth(points(300));
    ImGui::InputText("##sheetName", &name_);
    ImGui::SameLine();
    ImGui::TextDisabled("%s", q.extension.c_str());

    ImGui::TextDisabled("Existing %s files here", q.extension.c_str());
    if (ImGui::BeginChild("##sheetListing", {points(540), points(110)}, ImGuiChildFlags_Borders)) {
        if (files_.empty()) ImGui::TextDisabled("(none)");
        const std::string current = lower(file_name());
        for (const std::string& f : files_) {
            const bool same = lower(f) == current;
            if (ImGui::Selectable((f + (same ? "   (will overwrite)" : "")).c_str(), same)) name_ = without(f, kind_->extension);
        }
    }
    ImGui::EndChild();

    const fs::path here = folder(), file = here.empty() || file_name().empty() ? fs::path() : here / from_utf8(file_name());
    std::error_code e;
    if (!file.empty() && fs::exists(file, e)) toned_text(Tone::warning, "Will overwrite " + to_utf8(file.filename()));
    if (!error_.empty()) toned_text(Tone::error, error_);
    ImGui::TextDisabled("Times out in %ds", pending->seconds_left);

    DialogButtons buttons;
    if (buttons.primary("Save", true, DialogButtons::Enter::while_typing)) {
        if (here.empty()) {
            error_ = "pick a root first";
        } else {
            try {
                accept(here / from_utf8(with_extension(*kind_, agent::plain_file_name(name_))), "");
            } catch (const agent::Refusal& refused) {
                error_ = refused.what();
            }
        }
    }
    if (buttons.plain("Choose Different...")) {
        const std::string name = file_name().empty() ? kind_->fallback : without(file_name(), kind_->extension);
        elsewhere_.save_file("Save " + q.extension, here / from_utf8(name), kind_->extension, [this](const fs::path& p) { accept(p, "That location is outside the writable roots: "); });
    }
    tip("Open the file dialog. The chosen path must still be inside a writable root.");
    if (buttons.cancel()) gate_.answer({agent::SaveSheetAnswer::Status::declined, {}});
    elsewhere_.draw();
    if (!gate_.pending() && !elsewhere_.is_open()) ImGui::CloseCurrentPopup();
    end_dialog();
}

}  // namespace mason::editor
