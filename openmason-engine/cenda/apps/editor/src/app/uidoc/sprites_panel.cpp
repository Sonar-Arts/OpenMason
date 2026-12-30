#include "app/uidoc/sprites_panel.hpp"

#include "app/cards.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/value_fields.hpp"
#include "vocabulary.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

constexpr ImU32 kWarning = IM_COL32(0xE0, 0xA0, 0x30, 0xFF);

void colored_text(ImU32 color, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

std::string list_text(const ui::Findings& findings) {  // "[ERROR CODE entry#pointer: message, ...]"
    constexpr const char* kSeverities[] = {"ERROR", "WARNING", "INFO"};
    std::string out;
    for (const ui::Finding& f : findings.list) {
        out += (out.empty() ? "" : ", ") + std::string(kSeverities[static_cast<int>(f.severity)]) + " " + f.code;
        if (!f.entry.empty()) out += " " + f.entry + (f.pointer.empty() ? "" : "#" + f.pointer);
        out += ": " + f.message;
    }
    return "[" + out + "]";
}

}  // namespace

void SpritesPanel::draw() {
    // For some frames: a tab behind another is drawn only once when it comes to the front, and a dock that was just made chooses its first one.
    if (!s_.edit_sheet.empty()) focus_frames_ = 3;
    if (focus_frames_ > 0) {
        focus_frames_--;
        ImGui::SetNextWindowFocus();
    }
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    s_.note_focus();
    const UiDocumentPtr d = s_.documents.active();
    follow(d);
    if (!d) {
        widgets::empty_state("No document", "Open a UI document to edit its sprite sheets.");
        return ImGui::End();
    }
    if (!s_.edit_sheet.empty()) open(std::exchange(s_.edit_sheet, {}));
    header(*d);
    if (!sheet_.empty()) load(*d);
    if (!draft_) {
        if (problem_.empty()) widgets::empty_state("No sprite sheet", "Pick a sheet above, or create one for a texture of this document.");
        else widgets::empty_state("Cannot edit this sheet", problem_);
        return ImGui::End();
    }
    if (!choose_.empty()) draft_->select(std::exchange(choose_, {}));
    findings();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float list_width = points(150), fields_width = std::min(points(300), std::max(points(220), room.x * 0.32f));
    if (ImGui::BeginChild("##spriteList", {list_width, room.y}, ImGuiChildFlags_Borders)) list();
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##spriteCanvas", {std::max(points(80), room.x - list_width - fields_width - 16), room.y}, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        canvas_.draw(*draft_, texture_);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##spriteProps", {0, room.y}, ImGuiChildFlags_Borders)) {
        // Copies: a field changes what they are from.
        if (const author::SheetSprite* const s = draft_->selected_sprite()) sprite(author::SheetSprite(*s));
        else if (const author::SheetSkin* const k = draft_->selected_skin()) skin(author::SheetSkin(*k));
        else widgets::empty_state("Nothing selected", "Select a sprite or skin, or drag a region on the canvas.");
    }
    ImGui::EndChild();
    if (!canvas_.dragging() && !ImGui::IsAnyItemActive()) draft_->end_interaction();
    ImGui::End();
}

// --- Which sheet ------------------------------------------------------------------------------------------

void SpritesPanel::follow(const UiDocumentPtr& d) {
    const UiDocumentPtr was = document_.lock();
    if (was == d && (d || sheet_.empty())) return;
    if (was && !sheet_.empty()) parked_.push_back({was, sheet_, std::move(draft_)});
    sheet_.clear();
    draft_.reset();
    std::erase_if(parked_, [](const Parked& p) { return p.document.expired(); });
    if (const auto next = std::ranges::find_if(parked_, [&](const Parked& p) { return d && p.document.lock() == d; }); next != parked_.end()) {
        sheet_ = next->sheet;
        draft_ = std::move(next->draft);
        parked_.erase(next);
    }
    document_ = d;
    loaded_.reset();
    problem_.clear();
    canvas_.fit();
}

void SpritesPanel::open(const std::string& ref) {
    const std::optional<author::SpriteRef> named = author::parse_sprite_ref(ref);
    const std::string id = named ? named->sheet : ref;
    if (draft_ && id != sheet_ && draft_->dirty()) {
        s_.doc()->message = "Sprite sheet " + sheet_ + " has unapplied edits; Apply or Revert them before opening " + id;
        return;
    }
    if (named) choose_ = named->name;
    if (id == sheet_) return;
    sheet_ = id;
    draft_.reset();
    loaded_.reset();
    canvas_.fit();
}

void SpritesPanel::header(UiDocument& d) {
    const std::vector<author::Dependency> rows = d.archive().dependencies.rows;
    std::vector<std::string> sheets;
    for (const author::Dependency& r : rows) {
        if (r.kind == ui::DependencyKind::kSprites) sheets.push_back(r.id);
    }
    if (!sheet_.empty() && std::ranges::find(sheets, sheet_) == sheets.end()) {
        if (draft_ && draft_->dirty()) d.message = "Sprite sheet " + sheet_ + " is no longer listed by this document; its unapplied edits were discarded";
        sheet_.clear();
        draft_.reset();
    }
    ImGui::SetNextItemWidth(std::min(points(320), ImGui::GetContentRegionAvail().x * 0.45f));
    if (ImGui::BeginCombo("##sheet", sheet_.empty() ? "(choose a sprite sheet)" : sheet_.c_str())) {
        for (const std::string& s : sheets) {
            if (!ImGui::Selectable(s.c_str(), s == sheet_)) continue;
            if (draft_ && s != sheet_ && draft_->dirty()) d.message = "Sprite sheet " + sheet_ + " has unapplied edits; Apply or Revert them first";
            else open(s);
        }
        if (sheets.empty()) ImGui::TextDisabled("This document lists no sprite sheets");
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("New Sheet...")) ImGui::OpenPopup("##newSheet");
    if (ImGui::BeginPopup("##newSheet")) {
        ImGui::TextDisabled("Regions for which texture?");
        bool any = false;
        for (const author::Dependency& r : rows) {
            if (r.kind != ui::DependencyKind::kTexture && r.kind != ui::DependencyKind::kImage) continue;
            any = true;
            if (ImGui::Selectable(r.id.c_str())) new_sheet(d, r.id);
        }
        if (!any) ImGui::TextDisabled("Add a texture in Details > Background Image first");
        ImGui::EndPopup();
    }
    if (!draft_) return;
    ImGui::SameLine();
    ImGui::BeginDisabled(!draft_->dirty());
    if (ImGui::Button("Apply")) apply(d);
    ImGui::SameLine();
    const bool revert = ImGui::Button("Revert");
    ImGui::EndDisabled();
    if (revert) {
        loaded_.reset();
        draft_.reset();
        return;
    }
    const auto step = [&](const char* label, bool can, void (SheetDraft::*go)()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!can);
        if (ImGui::Button(label)) ((*draft_).*go)();
        ImGui::EndDisabled();
    };
    step("Undo##sp", draft_->can_undo(), &SheetDraft::undo);
    step("Redo##sp", draft_->can_redo(), &SheetDraft::redo);
    ImGui::SameLine();
    if (ImGui::Button("Edit Texture")) s_.edit_texture(texture_id_);
    widgets::tip("Open " + texture_id_ + " for the tex_* tools; saving it updates every document");
    if (!draft_->dirty()) return;
    ImGui::SameLine();
    widgets::badge("unapplied", widgets::accent(1));
}

void SpritesPanel::new_sheet(UiDocument& d, const std::string& texture) {
    try {
        if (s_.run(uidoc::new_sheet(d.archive(), s_.project, texture))) open(texture + "_sprites");
    } catch (const std::runtime_error& e) {
        d.message = e.what();
    }
}

void SpritesPanel::apply(UiDocument& d) {
    if (!s_.run(save_sheet(sheet_, draft_->sheet(), s_.project))) return;
    draft_->mark_applied();
    s_.files_changed({});
    remember_loaded(d);  // that was this panel: the draft keeps its steps
}

// --- Its files --------------------------------------------------------------------------------------------

void SpritesPanel::remember_loaded(const UiDocument& d) { loaded_ = {d.shared_archive(), author::write_dependencies(d.archive().dependencies, ui::Form::kFull), s_.asset_epoch()}; }

void SpritesPanel::fail(std::string why) {
    problem_ = std::move(why);
    draft_.reset();
}

void SpritesPanel::load(UiDocument& d) {
    if (loaded_ && loaded_->epoch == s_.asset_epoch()) {
        if (loaded_->document == d.shared_archive()) return;
        if (loaded_->table == author::write_dependencies(d.archive().dependencies, ui::Form::kFull)) {
            loaded_->document = d.shared_archive();
            return;
        }
    }
    remember_loaded(d);
    problem_.clear();
    const author::Sources sources = s_.project.sources();
    const author::Resolver resolver(d.archive(), sources);
    ui::Findings findings, ignored;
    const std::optional<author::Asset> asset = resolver.resolve_one(sheet_, findings);
    if (!asset) return fail("Sprite sheet " + sheet_ + " does not resolve: " + list_text(findings));
    const std::optional<author::SpriteSheet> sheet = author::read_sprites(asset->bytes.text(), sheet_, findings);
    if (!sheet || findings.has_errors()) return fail("Sprite sheet " + sheet_ + " cannot be read: " + list_text(findings));
    const author::SpriteBinding binding = author::sprite_binding(sheet_, &sheet->texture, [&](const std::string& id) { return d.archive().dependencies.find(id); });
    if (binding.texture.empty()) return fail(binding.problem);
    texture_id_ = binding.texture;
    const std::optional<author::Asset> picture = resolver.resolve_one(texture_id_, ignored);
    TexturePtr texture = picture ? texture_from(picture->bytes, s_.project.game().textures) : nullptr;
    if (!texture) return fail("Texture " + texture_id_ + " of " + sheet_ + " does not resolve to a readable texture");
    texture_.show(std::move(texture));
    if (!draft_) draft_.emplace(sheet_, *sheet);
    else if (!draft_->dirty()) draft_->reload(*sheet);
}

void SpritesPanel::findings() {
    const int width = texture_.width(), height = texture_.height();
    for (const ui::Finding& f : draft_->check(width, height).findings.list) {
        colored_text(f.is_error() ? kSpriteError : kWarning, (f.is_error() ? "[error] " : "[warning] ") + f.message);
        if (f.code != "TEXTURE_SIZE_CHANGED") continue;
        ImGui::SameLine();
        if (ImGui::SmallButton(("Use " + std::to_string(width) + "x" + std::to_string(height)).c_str())) draft_->accept_texture_size(width, height);
        widgets::tip("Record the new size once the regions are fixed");
    }
}

// --- The list ---------------------------------------------------------------------------------------------

void SpritesPanel::list() {
    const author::SpriteSheet sheet = draft_->sheet();
    widgets::caption("Sprites");
    if (ImGui::SmallButton("+ Sprite")) draft_->add_sprite(0, 0, std::min(16, texture_.width()), std::min(16, texture_.height()));
    widgets::tip("Or drag on empty texels in the canvas");
    const author::SheetCheck check = draft_->check(texture_.width(), texture_.height());
    const auto listed = [](const std::vector<std::string>& all, const std::string& name) { return std::ranges::find(all, name) != all.end(); };
    for (const author::SheetSprite& s : sheet.sprites) item(s.name, listed(check.regions, s.name) || listed(check.slices, s.name));
    ImGui::Spacing();
    widgets::caption("Skins");
    ImGui::BeginDisabled(sheet.sprites.empty());
    if (ImGui::SmallButton("+ Skin")) {
        const author::SheetSprite* const s = draft_->selected_sprite();
        draft_->add_skin(s != nullptr ? s->name : sheet.sprites.front().name);
    }
    ImGui::EndDisabled();
    for (const author::SheetSkin& k : sheet.skins) item(k.name, false);
}

void SpritesPanel::begin_rename(const std::string& name) {
    renaming_ = rename_ = name;
    rename_focus_ = true;
}

void SpritesPanel::item(const std::string& name, bool wrong) {
    if (name == renaming_) {
        ImGui::SetNextItemWidth(-1);
        if (std::exchange(rename_focus_, false)) ImGui::SetKeyboardFocusHere();
        if (ImGui::InputText("##rename", &rename_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
            const std::string to = fields::trimmed(rename_);
            if (!draft_->rename(name, to)) s_.doc()->message = "'" + to + "' is not a free sprite name";
            renaming_.clear();
        } else if (ImGui::IsItemDeactivated()) {
            renaming_.clear();
        }
        return;
    }
    if (wrong) ImGui::PushStyleColor(ImGuiCol_Text, kSpriteError);
    if (ImGui::Selectable((name + "##it" + name).c_str(), name == draft_->selected())) draft_->select(name);
    if (wrong) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) begin_rename(name);
    if (!ImGui::BeginPopupContextItem(("##ctx" + name).c_str())) return;
    if (ImGui::MenuItem("Rename")) begin_rename(name);
    if (ImGui::MenuItem("Duplicate")) draft_->duplicate(name);
    if (ImGui::MenuItem("Copy Reference")) ImGui::SetClipboardText((sheet_ + "#" + name).c_str());
    if (ImGui::MenuItem("Delete")) draft_->remove(name);
    ImGui::EndPopup();
}

}  // namespace mason::editor::uiwork
