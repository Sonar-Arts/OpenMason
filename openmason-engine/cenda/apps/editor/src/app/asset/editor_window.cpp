#include "app/asset/editor_window.hpp"

#include "app/asset/tab_widgets.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <utility>

namespace mason::editor::assetui {

EditorWindow::EditorWindow(const AssetContainer& c, Services& services)
    : container_(c), services_(services), picker_(services.objects, services.objects.recents, services.icons), ids_(services.objects),
      form_(c.id, picker_, ids_, services.icons), tabs_(tabs_of(c, *services.forms, false)) {}

void EditorWindow::show() { visible_ = true, raise_ = 4; }

void EditorWindow::show_tab(std::string_view title) {
    const auto it = std::ranges::find(tabs_, title, &AssetTab::title);
    if (it != tabs_.end()) selected_ = static_cast<std::size_t>(it - tabs_.begin());
}

// ---- Files

void EditorWindow::ask_for_file() {
    // Where the last one was, as long as that is among the game's.
    const GameTarget* const game = services_.targets.active();
    const fs::path tree = game ? services_.targets.place(*game).tree : fs::path();
    fs::path folder = !tree.empty() && !last_folder_.empty() && is_inside(last_folder_, tree) ? last_folder_ : services_.game_folder(container_, container_.open_in);
    if (folder.empty()) folder = services_.around.folder();
    services_.dialog.open_file("Open " + container_.name, folder, {services_.extension_of(container_)}, [this](const fs::path& p) {
        if (std::string error; !open(p, &error)) services_.around.say("Failed to open " + container_.name + ": " + error);
    });
}

bool EditorWindow::open(const fs::path& file, std::string* error) {
    // The one that is open: it only wants to be seen, with its steps to undo.
    if (document_ && document_->path() == normalized(file) && !document_->changed_on_disk()) return show(), true;
    bool good = true, now = true;
    std::string why;
    const auto go_on = [&, this] { good = load(file, &why); };
    if (!document_ || !document_->unsaved()) {
        go_on();
    } else {
        now = false;
        show();
        services_.saving.before_closing({document_}, [this, file] {
            if (std::string later; !load(file, &later)) services_.around.say("Failed to open " + container_.name + ": " + later);
        });
    }
    if (now && !good && error) *error = why;
    return good;
}

bool EditorWindow::load(const fs::path& file, std::string* error) {
    try {
        document_ = std::make_shared<asset::AssetDocument>(container_, file, *services_.forms, services_.objects);
    } catch (const std::exception& e) {
        log_error("Failed to open {}: {}", to_utf8(file), e.what());
        *error = e.what();
        return false;
    }
    last_folder_ = file.parent_path();
    message_.clear();
    ask_conflict_ = nullptr;
    picker_.forget();
    ids_.forget();
    sound_notes_.clear();
    character_ = {};
    catalog_.reset();
    show();
    services_.around.say("Opened " + container_.name + ": " + to_utf8(file.filename()));
    return true;
}

void EditorWindow::close() {
    document_.reset();
    message_.clear();
    ask_conflict_ = nullptr;
    picker_.forget();
    ids_.forget();
    visible_ = false;
    in_front_.reset();
}

std::function<void(const std::string&, const EditorWindow::Change&)> EditorWindow::later() {
    return [this, then = std::weak_ptr(document_)](const std::string& label, const Change& change) {
        if (const auto d = then.lock(); d && d == document_) edit(label, "", change);
    };
}

// ---- Saving

SaveFlow::Held EditorWindow::hold(std::function<void()> go_on) {
    if (!state().fx.empty()) catalog();
    if (auto p = document_->problem()) {
        selected_ = tab_of(tabs_, p->tab);
        message_ = std::move(p->text);
        show();
        services_.around.say("Cannot save: " + message_);
        return SaveFlow::Held::refused;
    }
    message_.clear();
    auto taken = document_->conflict();
    if (!taken) return SaveFlow::Held::no;
    show();
    ask_conflict_ = [this, holder = std::move(*taken), then = std::move(go_on)] { ids_.ask(holder, then); };
    return SaveFlow::Held::asked;
}

void EditorWindow::saved() {
    message_.clear();
    last_folder_ = document_->path().parent_path();
    const std::string& note = document_->note();
    services_.around.say("Saved " + container_.name + ": " + to_utf8(document_->path().filename()) + (note.empty() ? "" : " - " + note));
}

// ---- The window

void EditorWindow::draw() {
    if (!visible_) return in_front_.reset();
    ImGui::SetNextWindowSize({points(720), points(640)}, ImGuiCond_FirstUseEver);
    if (raise_ > 0 && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {  // that would close it
        --raise_;
        ImGui::SetNextWindowFocus();
    }
    const std::string file = document_ ? to_utf8(document_->path().filename()) : "";
    const bool unsaved = document_ && document_->unsaved();
    const std::string title = container_.name + " Editor" + (file.empty() ? "" : " - " + file) + (unsaved ? " *" : "") + "###" + container_.id + "_editor";
    if (ImGui::Begin(title.c_str(), &visible_, ImGuiWindowFlags_NoCollapse)) {
        if (in_front_.update()) raise_ = std::max(raise_, 1);
        const auto titles = document_ ? titles_of(tabs_) : std::vector<std::string>();
        std::size_t selected = document_ ? selected_ : 0;
        const BarUse use = draw_bar(EditorBar{document_ != nullptr, unsaved, file, "Open Different " + container_.name + "..."}, titles, selected);
        if (document_) selected_ = selected;
        gap(6);
        if (document_) {
            draw_tab(tabs_[std::min(selected_, tabs_.size() - 1)]);
            if (!message_.empty()) gap(8), error_line(message_);
        } else {
            dim("No " + container_.name + " loaded. Use \"Open Different " + container_.name + "...\" above, or Tools > " + container_.name + " Editor...");
        }
        if (const auto ask = std::exchange(ask_conflict_, nullptr)) ask();
        picker_.draw();
        ids_.draw();
        // Letting go of a widget ends its step.
        const bool held = ImGui::IsAnyItemActive();
        if (held_ && !held && document_) document_->seal();
        held_ = held;

        if (use == BarUse::save) services_.saving.save({document_});
        if (use == BarUse::save_as) services_.saving.save_as(document_);
        if (use == BarUse::open) ask_for_file();
    } else {
        in_front_.reset();
    }
    ImGui::End();
}

void EditorWindow::draw_tab(const AssetTab& tab) {
    const NumbersAsTyped live;
    using asset::Problem;
    if (tab.section) return draw_section_tab(*tab.section);
    if (tab.key == Problem::kMetadata) draw_metadata();
    else if (tab.key == Problem::kStates) draw_states();
    else if (tab.key == Problem::kVariants) draw_variants();
    else if (tab.key == Problem::kSounds) draw_sounds();
    else if (tab.key == Problem::kFx) draw_fx();
    else if (tab.key == Problem::kCharacter) draw_character();
}

void EditorWindow::draw_section_tab(const AssetSection& section) {
    if (!section.form.empty()) {
        asset::AssetState none;  // it draws the document's
        draw_section(*services_.forms, container_, section, document_.get(), none, form_, false);
    } else if (auto changed = draw_from_schema(section, state())) {
        edit("Edit " + section.title, "section." + section.id, [&](asset::AssetState& s) { s.forms[section.id] = std::move(*changed); });
    }
}

}  // namespace mason::editor::assetui
