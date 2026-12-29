#include "uidoc/sheet_draft.hpp"

#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

bool same(const author::SpriteSheet& a, const author::SpriteSheet& b) { return author::write_sprites(a, ui::Form::kFull) == author::write_sprites(b, ui::Form::kFull); }

std::optional<std::string>* other_state(author::SheetSkin& s, std::string_view state) {
    return state == "hover" ? &s.hover : state == "pressed" ? &s.pressed : state == "disabled" ? &s.disabled : state == "focused" ? &s.focused : nullptr;
}

}  // namespace

const std::string* skin_region(const author::SheetSkin& skin, std::string_view state) {
    if (state == "normal") return &skin.normal;
    const auto* region = other_state(const_cast<author::SheetSkin&>(skin), state);
    return region != nullptr && *region ? &**region : nullptr;
}

void set_skin_region(author::SheetSkin& skin, std::string_view state, const std::optional<std::string>& region) {
    if (auto* other = other_state(skin, state)) *other = region;
    else if (state == "normal" && region) skin.normal = *region;
}

bool SheetDraft::dirty() const { return !same(sheet_, base_); }

void SheetDraft::reload(Sheet loaded) {
    base_ = loaded;
    sheet_ = std::move(loaded);
    undo_.clear();
    redo_.clear();
    merge_.clear();
    if (!taken(selected_)) selected_.clear();
}

void SheetDraft::edit(Sheet next, const std::string& merge) {
    std::ranges::stable_sort(next.sprites, {}, &Sprite::name);
    std::ranges::stable_sort(next.skins, {}, &Skin::name);
    if (same(next, sheet_)) return;
    if (merge.empty() || merge != merge_) {
        undo_.push_back(sheet_);
        redo_.clear();
    }
    merge_ = merge;
    sheet_ = std::move(next);
}

void SheetDraft::undo() {
    if (undo_.empty()) return;
    redo_.push_back(std::exchange(sheet_, std::move(undo_.back())));
    undo_.pop_back();
    merge_.clear();
}

void SheetDraft::redo() {
    if (redo_.empty()) return;
    undo_.push_back(std::exchange(sheet_, std::move(redo_.back())));
    redo_.pop_back();
    merge_.clear();
}

std::string SheetDraft::add_sprite(int x, int y, int w, int h, const std::string& merge) {
    Sprite s;
    s.name = fresh_name("sprite");
    s.x = x;
    s.y = y;
    s.w = std::max(1, w);
    s.h = std::max(1, h);
    selected_ = s.name;
    Sheet next = sheet_;
    next.sprites.push_back(std::move(s));
    edit(std::move(next), merge);
    return selected_;
}

void SheetDraft::set_sprite(const std::string& name, const Sprite& changed, const std::string& merge) {
    Sheet next = sheet_;
    for (Sprite& s : next.sprites) {
        if (s.name == name) s = changed;
    }
    if (name != changed.name) {
        for (Skin& k : next.skins) {
            for (const std::string_view state : kSkinStates) {
                if (const std::string* region = skin_region(k, state); region != nullptr && *region == name) set_skin_region(k, state, changed.name);
            }
        }
        if (name == selected_) selected_ = changed.name;
    }
    edit(std::move(next), merge);
}

bool SheetDraft::rename(const std::string& from, const std::string& to) {
    if (from == to) return true;
    if (!author::is_local_id(to) || taken(to)) return false;
    if (const Sprite* s = sheet_.sprite(from)) {
        Sprite renamed = *s;
        renamed.name = to;
        set_sprite(from, renamed);
        return true;
    }
    const Skin* k = sheet_.skin(from);
    if (k == nullptr) return false;
    Skin renamed = *k;
    renamed.name = to;
    set_skin(from, renamed);
    if (from == selected_) selected_ = to;
    return true;
}

void SheetDraft::duplicate(const std::string& name) {
    const std::string copy = fresh_name(name);
    Sheet next = sheet_;
    if (const Sprite* s = sheet_.sprite(name)) {
        next.sprites.push_back(*s);
        next.sprites.back().name = copy;
    } else if (const Skin* k = sheet_.skin(name)) {
        next.skins.push_back(*k);
        next.skins.back().name = copy;
    } else {
        return;
    }
    edit(std::move(next));
    selected_ = copy;
}

void SheetDraft::remove(const std::string& removed) {
    const std::string name = removed;  // it may be the one of what goes
    Sheet next = sheet_;
    if (std::erase_if(next.sprites, [&](const Sprite& s) { return s.name == name; }) != 0) {
        std::erase_if(next.skins, [&](const Skin& k) { return k.normal == name; });
        for (Skin& k : next.skins) {
            for (const std::string_view state : kSkinStates) {
                if (const std::string* region = skin_region(k, state); region != nullptr && *region == name) set_skin_region(k, state, std::nullopt);
            }
        }
    } else {
        std::erase_if(next.skins, [&](const Skin& k) { return k.name == name; });
    }
    edit(std::move(next));
    if (name == selected_) selected_.clear();
}

std::string SheetDraft::add_skin(const std::string& normal) {
    Skin k;
    k.name = fresh_name("skin");
    k.normal = normal;
    selected_ = k.name;
    Sheet next = sheet_;
    next.skins.push_back(std::move(k));
    edit(std::move(next));
    return selected_;
}

void SheetDraft::set_skin(const std::string& name, const Skin& changed, const std::string& merge) {
    Sheet next = sheet_;
    for (Skin& k : next.skins) {
        if (k.name == name) k = changed;
    }
    edit(std::move(next), merge);
}

void SheetDraft::accept_texture_size(int width, int height) {
    Sheet next = sheet_;
    next.width = width;
    next.height = height;
    edit(std::move(next));
}

std::string SheetDraft::fresh_name(const std::string& stem) const {
    std::string base = stem;
    const std::size_t digits = base.find_last_not_of("0123456789");
    if (digits != std::string::npos && digits + 1 < base.size() && base[digits] == '_') base.resize(digits);
    if (!taken(base)) return base;
    for (int i = 2;; i++) {
        std::string name = base + "_" + std::to_string(i);
        if (!taken(name)) return name;
    }
}

}  // namespace mason::editor::uidoc
