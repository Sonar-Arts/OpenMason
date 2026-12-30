#include "app/uidoc/image_field.hpp"

#include "app/uidoc/panel_widgets.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

fields::Result pick(const std::string& ref) { return {true, ui::Value(ref), true}; }

}  // namespace

fields::Result ImageField::draw(const std::string& id, const fields::Authored& authored, const fields::Maybe& effective, float width) {
    const std::string *const current = authored.value ? authored.value->string() : nullptr, *const in_effect = effective ? effective->string() : nullptr;
    const std::string shown = current != nullptr ? *current : in_effect != nullptr ? *in_effect : "";
    const float h = ImGui::GetFrameHeight();
    fields::Result out = fields::text(id, current != nullptr ? std::optional(*current) : std::nullopt, shown, width - h - 2, [](const std::string& v) -> fields::Maybe {
        const std::string t = fields::trimmed(v);
        return t.empty() ? fields::Maybe() : ui::Value(t);
    });
    ImGui::SameLine(0, 2);
    if (ImGui::Button(("...##img" + id).c_str(), {h, 0})) {
        ImGui::OpenPopup(("##imgs" + id).c_str());
        choices_of_ = nullptr;
    }
    if (ImGui::BeginPopup(("##imgs" + id).c_str())) {
        if (const std::optional<fields::Result> picked = popup(current)) out = *picked;
        ImGui::EndPopup();
    }
    if (!fields::trimmed(shown).empty() && shown != "none" && !shown.starts_with("var(")) buttons(shown);
    return out;
}

void ImageField::buttons(const std::string& ref) {
    if (ImGui::SmallButton(("Edit Texture##" + ref).c_str())) s_.edit_texture(ref);
    widgets::tip("Open the texture in the Texture Editor; saving updates every document using it");
    if (author::parse_sprite_ref(ref)) {
        ImGui::SameLine();
        if (ImGui::SmallButton(("Edit Sprites##" + ref).c_str())) s_.edit_sheet = ref;  // with this sprite or skin chosen
        return;
    }
    const UiDocument* const d = s_.doc();
    const author::Dependency* const row = d != nullptr ? d->archive().dependencies.find(ref) : nullptr;
    if (row == nullptr || (row->kind != ui::DependencyKind::kTexture && row->kind != ui::DependencyKind::kImage)) return;
    ImGui::SameLine();
    if (ImGui::SmallButton(("Slice into Sprites##" + ref).c_str())) new_sheet(ref);
    widgets::tip("Create a sprite sheet for this texture (regions, nine-slice, skins, frames)");
}

std::optional<fields::Result> ImageField::popup(const std::string* current) {
    const UiDocument* const d = s_.doc();
    if (d == nullptr) return std::nullopt;
    if (choices_of_ != d->shared_archive() || choices_epoch_ != s_.asset_epoch()) {
        choices_of_ = d->shared_archive();
        choices_epoch_ = s_.asset_epoch();
        choices_ = image_choices(d->archive(), s_.project.sources());
    }
    std::optional<fields::Result> out;
    const auto is_current = [&](std::string_view ref) { return current != nullptr && *current == ref; };
    if (ImGui::Selectable("none", is_current("none"))) out = pick("none");
    if (choices_.empty()) ImGui::TextDisabled("No textures or sprite sheets yet");
    // Those of one group follow each other: the textures first, then sheet by sheet.
    for (auto from = choices_.begin(); from != choices_.end();) {
        const auto to = std::find_if(from, choices_.end(), [&](const ImageChoice& c) { return c.group != from->group; });
        if (from->group == "Textures") {
            ImGui::SeparatorText("Textures");
            for (auto c = from; c != to; ++c) {
                if (ImGui::Selectable(c->label.c_str(), is_current(c->ref))) out = pick(c->ref);
            }
        } else if (ImGui::BeginMenu((from->group + " (sprites)").c_str())) {
            for (auto c = from; c != to; ++c) {
                if (ImGui::MenuItem((c->label + (c->skin ? "  [skin]" : "")).c_str(), "", is_current(c->ref))) out = pick(c->ref);
            }
            ImGui::EndMenu();
        }
        from = to;
    }
    ImGui::Separator();
    if (!ImGui::BeginMenu("Add from Project")) return out;
    if (ImGui::GetTime() - scanned_at_ > 3) {
        scanned_at_ = ImGui::GetTime();
        files_ = project_images(s_.project);
    }
    if (files_.empty()) ImGui::TextDisabled("%s", s_.project.root().empty() ? "No project open" : "No texture, .png or .sprites.json files");
    for (const ProjectImage& f : files_) {
        const std::string kind(f.kind == ui::DependencyKind::kSprites ? "sheet" : ui::word(f.kind));
        if (ImGui::MenuItem((f.relative + "  [" + kind + "]").c_str())) out = add(f);
        widgets::tip("Adds it as shared dependency " + f.id);
    }
    ImGui::EndMenu();
    return out;
}

std::optional<fields::Result> ImageField::add(const ProjectImage& file) {
    try {
        if (file.kind != ui::DependencyKind::kSprites) return s_.run(add_image(s_.project, file)) ? std::optional(pick(file.id)) : std::nullopt;
        if (s_.run(add_sheet(s_.project, file))) {
            s_.edit_sheet = file.id;
            s_.doc()->message = "Added sprite sheet " + file.id + "; pick one of its sprites";
        }
    } catch (const std::runtime_error& e) {
        s_.doc()->message = e.what();
    }
    return std::nullopt;
}

void ImageField::new_sheet(const std::string& texture) {
    UiDocument& d = *s_.doc();
    try {
        if (s_.run(uidoc::new_sheet(d.archive(), s_.project, texture))) s_.edit_sheet = texture + "_sprites";
    } catch (const std::runtime_error& e) {
        d.message = e.what();
    }
}

}  // namespace mason::editor::uiwork
