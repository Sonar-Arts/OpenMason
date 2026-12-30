#include "app/uidoc/dialogs.hpp"

#include "app/cards.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "vocabulary.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

constexpr const char *kNew = "New UI Document##uiNew", *kExport = "Export SBUI##uiExport", *kRecover = "Recover UI Documents##uiRecover";

// A small drawing of what a template lays out.
void sketch(ImDrawList* dl, Template t, float x, float y, float w, float h) {
    const ImU32 ink = glyphs::rgba(0.55f, 0.58f, 0.64f, 1), stone = glyphs::rgba(0.62f, 0.56f, 0.42f, 1);
    switch (t) {
        case Template::blank_screen: {
            const float pad = points(6);
            glyphs::dashed_rect(dl, x + pad, y + pad, x + w - pad, y + h - pad, ink, points(1));
            break;
        }
        case Template::menu_screen: {
            const float pw = w * 0.46f, px = x + (w - pw) / 2;
            dl->AddRectFilled({px, y + h * 0.12f}, {px + pw, y + h * 0.88f}, glyphs::rgba(0.30f, 0.32f, 0.36f, 1), points(3));
            dl->AddLine({px + pw * 0.25f, y + h * 0.24f}, {px + pw * 0.75f, y + h * 0.24f}, ink, points(2));
            for (const float at : {0.36f, 0.53f, 0.70f}) dl->AddRectFilled({px + pw * 0.12f, y + h * at}, {px + pw * 0.88f, y + h * (at + 0.11f)}, stone, points(2));
            break;
        }
        case Template::blank_component: glyphs::component(dl, x + w / 2 - h * 0.25f, y + h * 0.25f, h * 0.5f, ink); break;
        case Template::button_component:
            dl->AddRectFilled({x + w * 0.18f, y + h * 0.38f}, {x + w * 0.82f, y + h * 0.62f}, stone, points(3));
            dl->AddLine({x + w * 0.38f, y + h * 0.5f}, {x + w * 0.62f, y + h * 0.5f}, glyphs::rgba(0.95f, 0.95f, 0.95f, 1), points(2));
            break;
    }
}

std::string joined(const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) out += (out.empty() ? "" : "; ") + l;
    return out;
}

// What the game itself says about an export: what it checks before it opens one.
void draw_check(const HostCheck& check) {
    const std::vector<std::string> lines = check.lines();
    if (check.runnable() && lines.empty()) return toned_text(Tone::success, "Game host: the game would open this screen.");
    toned_text(check.runnable() ? Tone::warning : Tone::error, check.runnable() ? "Game host: opens, with warnings:" : "Game host: the game would REFUSE this screen:");
    for (const std::string& l : lines) ImGui::BulletText("%s", l.c_str());
}

}  // namespace

void Dialogs::create(std::optional<Template> of) {
    if (of) template_ = std::ranges::find(kTemplates, *of, &TemplateInfo::id);
    name_.clear();
    id_edited_ = false;
    asks_ = kNew;
}

void Dialogs::ask_export(const UiDocumentPtr& d) {
    exported_ = d;
    path_ = to_utf8(s_.documents.default_export_target(*d));
    result_.reset();
    planned_.reset();
    deploy_message_.clear();
    asks_ = kExport;
}

void Dialogs::offer_recovered(std::vector<Recovery::Slot> slots) {
    slots_ = std::move(slots);
    if (!slots_.empty()) asks_ = kRecover;
}

void Dialogs::draw() {
    // Only after the panel that was asked for in front: what comes to the front closes what is open.
    if (asks_ != nullptr && s_.focus.empty()) ImGui::OpenPopup(std::exchange(asks_, nullptr));
    draw_new();
    draw_export();
    draw_recovered();
}

// --- New document -----------------------------------------------------------------------------------------------

void Dialogs::draw_new() {
    if (!begin_dialog(kNew, 620)) return;
    widgets::dim_text("Template");
    const float gap = points(8);
    const float w = (ImGui::GetContentRegionAvail().x - 3 * gap) / 4;
    for (const TemplateInfo& t : kTemplates) {
        if (&t != kTemplates) ImGui::SameLine(0, gap);
        card(t, w);
    }
    ImGui::Spacing();
    widgets::dim_text("Name");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint("##newName", template_->component ? "Inventory Slot" : "Main Menu", &name_);
    if (!id_edited_) id_ = suggested_id();
    widgets::dim_text("Document id (stable; screens find components by it)");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##newId", &id_)) id_edited_ = true;
    const std::string id = widgets::trimmed(id_), name = widgets::trimmed(name_);
    const bool valid = author::is_logical_id(id);
    const fs::path target = valid ? s_.project.convention_path(id) : fs::path();
    if (!valid) {
        toned_text(Tone::error, "Ids look like namespace:path, lowercase (" + s_.project.game().name_space + ":ui/screens/main_menu)");
    } else if (target.empty()) {
        widgets::dim_text("No project is open: you will choose where to save.");
    } else {
        std::error_code ec;
        const std::string relative = s_.project.relative(target);
        if (fs::exists(target, ec)) toned_text(Tone::warning, "Already exists: " + relative);
        else ImGui::TextWrapped("%s", ("Saves to " + relative).c_str());
    }
    DialogButtons buttons;
    if (buttons.primary("Create", valid && !name.empty(), DialogButtons::Enter::while_typing)) {
        const UiDocumentPtr d = s_.documents.create(template_->id, id, name);
        s_.view(*d).fit_pending = true;
        opened({d, {}, {}});
        ImGui::CloseCurrentPopup();
    }
    if (buttons.cancel()) ImGui::CloseCurrentPopup();
    end_dialog();
}

void Dialogs::card(const TemplateInfo& t, float w) {
    const float line = ImGui::GetTextLineHeight(), picture = w * 0.78f, h = picture + line * 2 + points(12), pad = points(8);
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + w, at.y + h};
    const bool was = &t == template_;
    if (ImGui::InvisibleButton(("##card" + std::string(t.title)).c_str(), {w, h})) template_ = &t;
    const bool hovered = ImGui::IsItemHovered();
    dl->AddRectFilled(at, end, was ? widgets::accent(0.18f) : widgets::frame(hovered ? 1 : 0.7f), points(6));
    dl->AddRect(at, end, was ? widgets::accent(1) : widgets::border(0.8f), points(6), 0, points(was ? 2 : 1));
    dl->AddRectFilled({at.x + pad, at.y + pad}, {end.x - pad, at.y + picture - pad}, glyphs::rgba(0.11f, 0.12f, 0.14f, 1), points(4));
    sketch(dl, t.id, at.x + pad, at.y + pad, w - pad * 2, picture - pad * 2);
    dl->AddText({at.x + pad, at.y + picture}, widgets::text(1), t.title.data(), t.title.data() + t.title.size());
    dl->AddText({at.x + pad, at.y + picture + line + points(2)}, widgets::dim(1), t.component ? "component" : "screen");
    widgets::tip(std::string(t.description));
}

// "Main Menu" -> "demo:ui/screens/main_menu"
std::string Dialogs::suggested_id() const {
    std::string stem;
    for (const char c : lower(name_)) {
        const bool kept = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (kept) stem += c;
        else if (!stem.empty() && stem.back() != '_') stem += '_';
    }
    if (stem.ends_with('_')) stem.pop_back();
    if (stem.empty()) stem = template_->component ? "component" : "screen";
    return s_.project.game().name_space + (template_->component ? ":ui/components/" : ":ui/screens/") + stem;
}

// --- Export -----------------------------------------------------------------------------------------------------

void Dialogs::draw_export() {
    if (!begin_dialog(kExport, 560)) return;
    ImGui::TextUnformatted(("Export \"" + exported_->title() + "\" for the game").c_str());
    widgets::dim_text("Target (.sbui; a .report.json is written beside it)");
    ImGui::SetNextItemWidth(-points(90));
    ImGui::InputText("##exportPath", &path_);
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        files_.save_file("Export SBUI", s_.documents.default_export_target(*exported_), ".sbui", [this](const fs::path& p) { path_ = to_utf8(p); });
    }
    if (ImGui::RadioButton("Shared: dependencies ship with the game or packs", !collect_all_)) collect_all_ = false;
    if (ImGui::RadioButton("Collect all: one self-contained package", collect_all_)) collect_all_ = true;
    if (result_) draw_exported();
    draw_deploy();
    DialogButtons buttons;
    const std::string typed = widgets::trimmed(path_);
    if (buttons.primary("Export", !typed.empty())) {
        result_ = s_.documents.export_to(*exported_, from_utf8(typed.ends_with(".sbui") ? typed : typed + ".sbui"), collect_all_);
        s_.project.entries(true);
    }
    if (buttons.cancel(result_ && result_->error.empty() ? "Close" : "Cancel")) ImGui::CloseCurrentPopup();
    files_.draw();
    end_dialog();
}

void Dialogs::draw_exported() const {
    using Severity = ui::Finding::Severity;
    ImGui::Spacing();
    if (result_->error.empty()) toned_text(Tone::success, "Exported " + to_utf8(result_->target));
    else toned_text(Tone::error, result_->error);
    if (ImGui::BeginChild("##exportDiag", {0, std::min(points(160), points(20) + static_cast<float>(result_->findings.size()) * points(18))}, ImGuiChildFlags_Borders)) {
        for (const ui::Finding& f : result_->findings) {
            if (f.severity == Severity::kInfo) ImGui::TextWrapped("%s", f.message.c_str());
            else toned_text(f.severity == Severity::kError ? Tone::error : Tone::warning, f.message);
        }
    }
    ImGui::EndChild();
    if (result_->check) draw_check(*result_->check);
}

// The document and the assets it shares into the resources of the game, when it ships its documents as source.
void Dialogs::draw_deploy() {
    if (!s_.documents.can_deploy()) return;
    ImGui::Separator();
    ImGui::PushTextWrapPos(ImGui::GetWindowViewport()->WorkSize.x - points(64));  // the dialog is as wide as this line, but never wider than its window
    widgets::dim_text("Deploy puts the screen (as source) and its shared project assets into the game's UI content; "
                      "a screen that already is the game's file is only checked.");
    ImGui::PopTextWrapPos();
    if (!deploy_message_.empty()) toned_text(deploy_failed_ ? Tone::error : Tone::success, deploy_message_);
    if (!planned_) {
        if (ImGui::Button("Deploy to Game")) plan();
        return;
    }
    toned_text(Tone::warning, "These game files exist with different content and would be replaced:");
    for (const Deploy::File& f : planned_->conflicts()) ImGui::BulletText("%s", to_utf8(f.target).c_str());
    const bool replace = ImGui::Button("Replace and Deploy");
    ImGui::SameLine();
    if (ImGui::Button("Keep the game's files")) {
        planned_.reset();
        deploy_message_ = "Not deployed";
        deploy_failed_ = false;
    } else if (replace) {
        deploy(true);
    }
}

void Dialogs::plan() {
    const auto failed = [&](std::string why) {
        deploy_message_ = std::move(why);
        deploy_failed_ = true;
    };
    const fs::path& resources = s_.project.game().resources;
    if (resources.empty()) return failed("The game's resource folder was not found next to the tool");
    try {
        planned_ = s_.documents.plan_deploy(*exported_, collect_all_, resources);
        if (!planned_->check.runnable()) {
            failed("Not deployed: the game would refuse this screen (" + joined(planned_->check.lines()) + ")");
            planned_.reset();
        } else if (planned_->conflicts().empty()) {
            deploy(false);
        }
    } catch (const ui::FormatError& e) {
        failed("Export blocked: " + first_reason(e));
    } catch (const std::exception& e) {
        failed(std::string("Deploy failed: ") + e.what());
    }
}

void Dialogs::deploy(bool overwrite) {
    const Deploy plan = *std::exchange(planned_, std::nullopt);
    try {
        const std::size_t written = write_deploy(plan, overwrite).size();
        std::string more = written > 0 ? std::to_string(written) + " file(s) written" : "";
        for (const std::string& note : plan.notes) more += (more.empty() ? "" : "; ") + note;
        deploy_message_ = (written > 0 ? "Deployed screen '" + plan.screen + "'" : "Checked screen '" + plan.screen + "': the game would open it") +
                          (more.empty() ? "" : " (" + more + ")");
        deploy_failed_ = false;
    } catch (const std::exception& e) {
        deploy_message_ = e.what();
        deploy_failed_ = true;
    }
}

// --- Left by a crash --------------------------------------------------------------------------------------------

void Dialogs::draw_recovered() {
    if (!begin_dialog(kRecover, 520)) return;
    ImGui::TextWrapped("Open Mason closed while these UI documents had unsaved changes. Restore them to keep working, or discard them.");
    ImGui::Spacing();
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    std::size_t done = slots_.size();
    for (std::size_t i = 0; i < slots_.size(); i++) {
        const Recovery::Slot& slot = slots_[i];
        ImGui::PushID(to_utf8(slot.archive).c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted((widgets::trimmed(slot.title).empty() ? slot.document_id : slot.title).c_str());
        ImGui::SameLine();
        widgets::dim_text(date_and_time(slot.saved_at) + "  " + (slot.file.empty() ? "untitled" : to_utf8(slot.file.filename())));
        ImGui::SameLine(right - points(160));
        if (ImGui::SmallButton("Restore")) {
            opened(s_.documents.open_recovered(slot));
            done = i;
            if (slots_.size() > 1) asks_ = kRecover;  // the document comes to the front; then the others are still to be asked about
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Discard")) {
            s_.documents.recovery().clear(slot);
            done = i;
        }
        ImGui::PopID();
    }
    if (done < slots_.size()) slots_.erase(slots_.begin() + static_cast<std::ptrdiff_t>(done));
    DialogButtons buttons;
    if (buttons.close() || slots_.empty()) ImGui::CloseCurrentPopup();
    end_dialog();
}

}  // namespace mason::editor::uiwork
