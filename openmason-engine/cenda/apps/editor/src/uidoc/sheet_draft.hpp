// A sprite sheet while it is edited: what was loaded, what it is now, the sprite or skin that is chosen, and steps to undo. The
// document and the file change only when it is applied (save_sheet).
#pragma once

#include "sprites.hpp"
#include "uidoc/tree.hpp"

#include <array>

namespace mason::editor::uidoc {

inline constexpr std::array<std::string_view, 5> kSkinStates = {"normal", "hover", "pressed", "disabled", "focused"};
const std::string* skin_region(const author::SheetSkin& skin, std::string_view state);  // null: none
void set_skin_region(author::SheetSkin& skin, std::string_view state, const std::optional<std::string>& region);

class SheetDraft {
public:
    using Sheet = author::SpriteSheet;
    using Sprite = author::SheetSprite;
    using Skin = author::SheetSkin;

    SheetDraft(std::string id, Sheet loaded) : id_(std::move(id)), base_(loaded), sheet_(std::move(loaded)) {}

    const std::string& id() const { return id_; }
    const Sheet& sheet() const { return sheet_; }
    bool dirty() const;
    void mark_applied() { base_ = sheet_; }
    void reload(Sheet loaded);  // the file changed

    const std::string& selected() const { return selected_; }  // "": none
    void select(std::string name) { selected_ = std::move(name); }
    const Sprite* selected_sprite() const { return sheet_.sprite(selected_); }
    const Skin* selected_skin() const { return sheet_.skin(selected_); }

    // Edits with the same `merge` in a row are one step until end_interaction(); "": never.
    void edit(Sheet next, const std::string& merge = {});
    void end_interaction() { merge_.clear(); }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    void undo();
    void redo();

    std::string add_sprite(int x, int y, int w, int h, const std::string& merge = {});  // its name
    void set_sprite(const std::string& name, const Sprite& next, const std::string& merge = {});  // skins follow a new name
    bool rename(const std::string& from, const std::string& to);  // false: no name, or taken
    void duplicate(const std::string& name);
    void remove(const std::string& name);  // a skin without its normal region goes, too
    std::string add_skin(const std::string& normal);
    void set_skin(const std::string& name, const Skin& next, const std::string& merge = {});
    void accept_texture_size(int width, int height);

    author::SheetCheck check(int width, int height) const { return author::check_sprites(sheet_, width, height, id_); }
    bool taken(std::string_view name) const { return sheet_.sprite(name) != nullptr || sheet_.skin(name) != nullptr; }
    std::string fresh_name(const std::string& stem) const;  // "stem", "stem_2", ...

private:
    std::string id_;
    Sheet base_, sheet_;
    std::string selected_, merge_;
    std::vector<Sheet> undo_, redo_;
};

}  // namespace mason::editor::uidoc
