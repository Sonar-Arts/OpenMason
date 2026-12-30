// The fields of the chosen sprite or skin.
#include "app/cards.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/sprites_panel.hpp"
#include "app/uidoc/value_fields.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uiwork {

namespace {

double rounded(float v, float steps) { return std::floor(static_cast<double>(v * steps) + 0.5) / static_cast<double>(steps); }

// One of the first `count` words of an enumeration.
template <typename E>
E word_of(const char* label, E now, std::size_t count = std::size(ui::Words<E>::names)) {
    if (!ImGui::BeginCombo(label, std::string(ui::word(now)).c_str())) return now;
    E out = now;
    for (std::size_t i = 0; i < count; i++) {
        const E e = static_cast<E>(i);
        if (ImGui::Selectable(std::string(ui::word(e)).c_str(), e == now)) out = e;
    }
    ImGui::EndCombo();
    return out;
}

// The same with `none` before them.
template <typename E>
std::optional<E> maybe_word_of(const char* label, std::optional<E> now, const char* none) {
    if (!ImGui::BeginCombo(label, now ? std::string(ui::word(*now)).c_str() : none)) return now;
    std::optional<E> out = now;
    if (ImGui::Selectable(none, !now)) out.reset();
    for (std::size_t i = 0; i < std::size(ui::Words<E>::names); i++) {
        const E e = static_cast<E>(i);
        if (ImGui::Selectable(std::string(ui::word(e)).c_str(), now == e)) out = e;
    }
    ImGui::EndCombo();
    return out;
}

void reference(const std::string& ref) {
    ImGui::TextDisabled("Reference");
    ImGui::TextWrapped("%s", ref.c_str());
}

}  // namespace

void SpritesPanel::set(const author::SheetSprite& next, const char* field) {
    draft_->set_sprite(next.name, next, *field == '\0' ? "" : "field:" + next.name + ":" + field);
}

void SpritesPanel::sprite(const author::SheetSprite& s) {
    author::SheetSprite next = s;
    reference(sheet_ + "#" + s.name);
    widgets::caption("Region (texels)");
    int rect[] = {s.x, s.y, s.w, s.h};
    if (ImGui::DragInt4("##rect", rect, 0.2f, 0, std::max(texture_.width(), texture_.height()))) {
        next.x = rect[0], next.y = rect[1], next.w = std::max(1, rect[2]), next.h = std::max(1, rect[3]);
        set(next, "rect");
    }
    widgets::tip("x, y, width, height");

    widgets::caption("Layout");
    float logical[] = {static_cast<float>(s.logical_width), static_cast<float>(s.logical_height)};
    if (ImGui::DragFloat2("Logical size", logical, 0.25f, 0, 4096, "%.1f")) {
        next = s;
        next.logical_width = std::max(0.0, rounded(logical[0], 4));
        next.logical_height = std::max(0.0, rounded(logical[1], 4));
        set(next, "logical");
    }
    widgets::tip("Intrinsic size in logical px; 0 = the region's texel size");
    float pivot[] = {static_cast<float>(s.pivot_x), static_cast<float>(s.pivot_y)};
    if (ImGui::SliderFloat2("Pivot", pivot, 0, 1, "%.2f")) {
        next = s;
        next.pivot_x = rounded(pivot[0], 100);
        next.pivot_y = rounded(pivot[1], 100);
        set(next, "pivot");
    }
    widgets::tip("Anchor for natural-size (integer) placement and transforms; 0.5 = centre");

    widgets::caption("Nine-slice");
    int slice[] = {s.slice.left, s.slice.top, s.slice.right, s.slice.bottom};
    if (ImGui::DragInt4("##slice", slice, 0.1f, 0, std::max(s.w, s.h))) {
        next = s;
        next.slice = {std::max(0, slice[0]), std::max(0, slice[1]), std::max(0, slice[2]), std::max(0, slice[3])};
        set(next, "slice");
    }
    widgets::tip("left, top, right, bottom insets in texels; corners never stretch");
    if (const std::string problem = author::slice_problem(s); !problem.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kSpriteError);
        ImGui::TextWrapped("%s", problem.c_str());
        ImGui::PopStyleColor();
    }
    next = s;
    next.edges = word_of("Edges", s.edges, 2);
    next.center = word_of("Centre", s.center);
    if (next.edges != s.edges || next.center != s.center) set(next, "");
    look(s);
    frames(s);
    preview(s);
}

void SpritesPanel::look(const author::SheetSprite& s) {
    widgets::caption("Look");
    author::SheetSprite next = s;
    next.scale = maybe_word_of("Fill", s.scale, "(auto)");
    next.sampling = maybe_word_of("Sampling", s.sampling, "(element)");
    bool changed = next.scale != s.scale || next.sampling != s.sampling, tinted = s.tint.has_value();
    fields::Rgba tint = fields::parse_hex(s.tint.value_or("#FFFFFFFF"));
    changed |= ImGui::Checkbox("##tintOn", &tinted);
    ImGui::SameLine();
    ImGui::BeginDisabled(!tinted);
    changed |= ImGui::ColorEdit4("Tint", &tint.r, ImGuiColorEditFlags_AlphaBar);
    ImGui::EndDisabled();
    auto opacity = static_cast<float>(s.opacity);
    changed |= ImGui::SliderFloat("Opacity", &opacity, 0, 1, "%.2f");
    if (!changed) return;
    next.tint = tinted ? std::optional(fields::to_hex(tint)) : std::nullopt;
    next.opacity = rounded(opacity, 100);
    set(next, "look");
}

void SpritesPanel::frames(const author::SheetSprite& s) {
    widgets::caption("Animation");
    author::SheetSprite next = s;
    std::vector<author::SheetFrame>& all = next.frames;
    next.loop = word_of("Loop", s.loop);
    bool changed = next.loop != s.loop;
    std::optional<std::size_t> gone, up;
    for (std::size_t i = 0; i < all.size(); i++) {
        author::SheetFrame& f = all[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if (int at[] = {f.x, f.y}; ImGui::DragInt2("##xy", at, 0.2f, 0, std::max(texture_.width(), texture_.height()))) {
            f.x = at[0], f.y = at[1];
            changed = true;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
        if (auto duration = static_cast<float>(f.duration); ImGui::DragFloat("##d", &duration, 0.005f, 0.01f, 60, "%.3f s")) {
            f.duration = std::max(0.01, rounded(duration, 1000));
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("^") && i > 0) up = i;
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) gone = i;
        ImGui::PopID();
    }
    if (up) std::swap(all[*up], all[*up - 1]);
    if (gone) all.erase(all.begin() + static_cast<std::ptrdiff_t>(*gone));
    changed |= up || gone;
    if (ImGui::SmallButton("+ Frame")) {
        author::SheetFrame f{s.x, s.y, 0.1};
        if (!all.empty()) {
            f = all.back();
            f.unknown.clear();
            if (f.x + s.w + s.w <= texture_.width()) f.x += s.w;
        }
        all.push_back(std::move(f));
        changed = true;
    }
    widgets::tip("The next frame is the region to the right; drag frame positions or the region");
    if (changed) set(next, "frames");
}

void SpritesPanel::preview(const author::SheetSprite& s) {
    widgets::caption("Preview");
    ImGui::DragFloat2("Size", preview_size_, 0.5f, 1, 512, "%.0f");
    if (ImGui::SliderFloat("Scale", &preview_scale_, 1, 4, "%.2fx")) preview_scale_ = std::floor(preview_scale_ * 4 + 0.5f) / 4;
    if (s.frames.size() > 1) ImGui::Checkbox("Play", &play_);
    const float width = preview_size_[0] * preview_scale_, height = preview_size_[1] * preview_scale_;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy({width, height});
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    dl->AddRect({at.x - 1, at.y - 1}, {at.x + width + 1, at.y + height + 1}, kSpriteGrid);
    dl->PushClipRect(at, {at.x + width, at.y + height}, true);
    const ImTextureID picture = texture_.begin(dl);
    const auto across = static_cast<float>(texture_.width()), down = static_cast<float>(texture_.height());
    for (const ui::Patch& p : sprite_preview(s, {at.x, at.y, width, height}, preview_scale_, play_ ? ImGui::GetTime() : 0)) {
        const auto sw = static_cast<float>(p.sw), sh = static_cast<float>(p.sh), sx = static_cast<float>(p.sx), sy = static_cast<float>(p.sy);
        const float tile_w = p.tile_x ? sw * p.tile_kx : p.to.width, tile_h = p.tile_y ? sh * p.tile_ky : p.to.height;
        if (tile_w <= 0 || tile_h <= 0) continue;
        int tiles = 0;
        for (float y = 0; y < p.to.height && tiles < 1024; y += tile_h) {
            for (float x = 0; x < p.to.width && tiles < 1024; x += tile_w, tiles++) {
                const float w = std::min(tile_w, p.to.width - x), h = std::min(tile_h, p.to.height - y);
                dl->AddImage(picture, {p.to.x + x, p.to.y + y}, {p.to.x + x + w, p.to.y + y + h}, {sx / across, sy / down},
                             {(sx + sw * (w / tile_w)) / across, (sy + sh * (h / tile_h)) / down});
            }
        }
    }
    texture_.end(dl);
    dl->PopClipRect();
}

void SpritesPanel::skin(const author::SheetSkin& s) {
    reference(sheet_ + "#" + s.name);
    widgets::caption("Regions per state");
    author::SheetSkin next = s;
    bool changed = false;
    for (const std::string_view state : kSkinStates) {
        const std::string* const now = skin_region(s, state);
        if (!ImGui::BeginCombo(std::string(state).c_str(), now == nullptr ? "(normal)" : now->c_str())) continue;
        const auto choose = [&](const std::optional<std::string>& region) {
            set_skin_region(next, state, region);
            changed = true;
        };
        if (state != "normal" && ImGui::Selectable("(normal)", now == nullptr)) choose(std::nullopt);
        for (const author::SheetSprite& r : draft_->sheet().sprites) {
            if (ImGui::Selectable(r.name.c_str(), now != nullptr && r.name == *now)) choose(r.name);
        }
        ImGui::EndCombo();
    }
    if (changed) draft_->set_skin(s.name, next);
    ImGui::TextWrapped("Disabled beats pressed beats hover beats keyboard focus; missing states use normal.");
}

}  // namespace mason::editor::uiwork
