// The sprite sheets of a document: regions of a texture that belongs to the Texture Editor, with nine-slices, frames and skins by state. What is edited is a
// draft with steps of its own; Apply writes the sheet's file as one step of the document, and every document that shows it follows. Java: SpritesPanel.
#pragma once

#include "app/uidoc/shared.hpp"
#include "app/uidoc/sprites_canvas.hpp"

namespace mason::editor::uiwork {

class SpritesPanel {
public:
    static constexpr const char* kTitle = "Sprites###uiSprites";
    explicit SpritesPanel(Shared& shared) : s_(shared) {}
    void draw();

    SheetDraft* draft() { return draft_ ? &*draft_ : nullptr; }  // null: no sheet is open
    const SpritesCanvas& canvas() const { return canvas_; }

private:
    void follow(const UiDocumentPtr& d);  // what was open for the document in front
    void open(const std::string& ref);    // a sheet, or "sheet#name" to choose a sprite or skin of it
    void header(UiDocument& d);
    void new_sheet(UiDocument& d, const std::string& texture);
    void apply(UiDocument& d);
    void load(UiDocument& d);             // the sheet and its texture, when their files or the table changed
    void remember_loaded(const UiDocument& d);
    void fail(std::string why);

    void findings();
    void list();
    void item(const std::string& name, bool wrong);
    void begin_rename(const std::string& name);

    void sprite(const author::SheetSprite& s);
    void look(const author::SheetSprite& s);
    void frames(const author::SheetSprite& s);
    void preview(const author::SheetSprite& s);
    void skin(const author::SheetSkin& s);
    void set(const author::SheetSprite& next, const char* field);  // steps of one field in a row are one; "": never

    Shared& s_;
    SpritesCanvas canvas_;
    SheetTexture texture_;
    std::string sheet_, texture_id_, problem_;  // sheet_ "": none is chosen
    std::optional<SheetDraft> draft_;
    std::string choose_;  // once it is loaded
    struct Loaded {
        ArchivePtr document;
        ui::Value table;
        std::uint64_t epoch = 0;
    };
    std::optional<Loaded> loaded_;  // what the draft was read with; none: read it again

    std::weak_ptr<UiDocument> document_;
    struct Parked {  // the sheet of another document, with what is not applied yet
        std::weak_ptr<UiDocument> document;
        std::string sheet;
        std::optional<SheetDraft> draft;
    };
    std::vector<Parked> parked_;

    std::string renaming_, rename_;
    bool rename_focus_ = false;
    int focus_frames_ = 0;
    float preview_size_[2] = {64, 40}, preview_scale_ = 2;
    bool play_ = true;
};

}  // namespace mason::editor::uiwork
