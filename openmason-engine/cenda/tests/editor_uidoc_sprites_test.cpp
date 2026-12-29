// The canvas of a sprite sheet without its window (apps/editor uidoc/sheet_drag; OpenMason #210): what dragging does to the regions, and the preview.
// Java: SpritesPanel, SpritesPanelClampTest.

#include "uidoc/sheet_drag.hpp"

#include <cstdio>

using namespace mason::editor::uidoc;
using What = SheetDrag::What;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

author::SheetSprite sprite(const std::string& name, int x, int y, int w, int h) {
    author::SheetSprite s;
    s.name = name;
    s.x = x, s.y = y, s.w = w, s.h = h;
    return s;
}

SheetDraft draft() {
    author::SpriteSheet sheet;
    sheet.texture = "t:ui/panel";
    sheet.width = 64, sheet.height = 32;
    sheet.sprites = {sprite("a", 0, 0, 16, 16), sprite("b", 20, 4, 24, 20)};
    sheet.sprites[1].slice = {8, 6, 8, 6};
    sheet.sprites[1].frames = {{20, 4, 0.1}, {40, 4, 0.2}};
    return {"t:ui/panel_sprites", sheet};
}

constexpr SheetPlace kPlace{100, 200, 10, 64, 32};
float px(double texel) { return 100 + static_cast<float>(texel) * 10; }
float py(double texel) { return 200 + static_cast<float>(texel) * 10; }

// From one texel to another. What it was.
What drag(SheetDraft& d, double from_x, double from_y, double to_x, double to_y, const SheetPlace& at = kPlace) {
    SheetDrag g;
    g.begin(d, at, px(from_x), py(from_y), 5);
    const What what = g.what();
    g.to(d, at, px((from_x + to_x) / 2), py((from_y + to_y) / 2));
    g.to(d, at, px(to_x), py(to_y));
    g.end(d, at, px(to_x), py(to_y));
    CHECK(g.what() == What::none);
    return what;
}

bool is_at(const SheetDraft& d, const char* name, int x, int y, int w, int h) {
    const author::SheetSprite* const s = d.sheet().sprite(name);
    return s != nullptr && s->x == x && s->y == y && s->w == w && s->h == h;
}

void bounds() {
    // A sprite at 60 of a texture that was cropped to 32; insets wider than their sprite.
    CHECK(within(70, 61, 32) == 61 && within(3, 0, -2) == 0 && within(5, 0, 10) == 5 && within(12, 0, 10) == 10);
}

void regions() {
    SheetDraft d = draft();
    CHECK(drag(d, 50.5, 10.5, 55.5, 8.5) == What::create && d.selected() == "sprite" && is_at(d, "sprite", 50, 8, 6, 3));
    d.undo();
    CHECK(d.sheet().sprites.size() == 2 && !d.can_undo());  // all of a drag is one step
    CHECK(drag(d, 50.5, 10.5, 90, 90) == What::create && is_at(d, "sprite", 50, 10, 14, 22));
    d.undo();

    // A click makes none, and chooses nothing; one outside moves the picture.
    SheetDrag click;
    click.begin(d, kPlace, px(50.5), py(10.5), 5);
    click.end(d, kPlace, px(50.5), py(10.5));
    CHECK(d.sheet().sprites.size() == 2 && d.selected().empty());
    d.select("a");
    CHECK(drag(d, 70, 40, 80, 50) == What::pan && d.selected().empty());

    CHECK(drag(d, 8.5, 8.5, 10.5, 9.5) == What::move && d.selected() == "a" && is_at(d, "a", 2, 1, 16, 16));
    drag(d, 8.5, 8.5, 200, 200);
    CHECK(is_at(d, "a", 48, 16, 16, 16));
    // Frames go along.
    CHECK(drag(d, 42.5, 5.5, 41.5, 7.5) == What::move && d.selected() == "b" && is_at(d, "b", 19, 6, 24, 20));
    CHECK(d.selected_sprite()->frames[1].x == 39 && d.selected_sprite()->frames[1].y == 6 && d.selected_sprite()->frames[0].x == 19);
}

void edges() {
    SheetDraft d = draft();
    d.select("a");
    CHECK(drag(d, 16, 8, 20.5, 8) == What::resize && is_at(d, "a", 0, 0, 20, 16));
    CHECK(drag(d, 20, 16, 10.5, 40) == What::resize && is_at(d, "a", 0, 0, 10, 32));  // a corner
    CHECK(drag(d, 0, 10, 50, 10) == What::resize && is_at(d, "a", 9, 0, 1, 32));
    // Of a sprite outside a texture that is smaller now.
    SheetDraft lost = draft();
    lost.set_sprite("a", sprite("a", 60, 0, 10, 10));
    lost.select("a");
    const SheetPlace cropped{100, 200, 10, 32, 32};
    CHECK(drag(lost, 70, 5, 75, 5, cropped) == What::resize && is_at(lost, "a", 60, 0, 1, 10));

    // The lines of the nine-slice, but not where an edge is as near.
    d.select("b");
    CHECK(drag(d, 28, 14, 31.5, 14) == What::slice && d.selected_sprite()->slice.left == 11 && d.selected_sprite()->slice.right == 8);
    CHECK(drag(d, 36, 14, 0, 14) == What::slice && d.selected_sprite()->slice.right == 13);  // up to the other one
    CHECK(drag(d, 33.5, 18, 33.5, 21.5) == What::slice && d.selected_sprite()->slice.bottom == 3);
    CHECK(drag(d, 33.5, 10, 33.5, 8.5) == What::slice && d.selected_sprite()->slice.top == 4);
    CHECK(is_at(d, "b", 20, 4, 24, 20));
}

void preview() {
    author::SheetSprite s = *draft().sheet().sprite("b");
    const ui::Rect to{10, 20, 128, 80};
    CHECK(sprite_preview(s, to, 2, 0).size() == 9);
    CHECK(sprite_preview(s, to, 2, 0).front().sx == 20 && sprite_preview(s, to, 2, 0.15).front().sx == 40 && sprite_preview(s, to, 2, 0.35).front().sx == 20);
    CHECK(sprite_preview(s, to, 2, 0).front().to == (ui::Rect{10, 20, 16, 12}));
    s.center = ui::SheetFill::kHidden;
    CHECK(sprite_preview(s, to, 2, 0).size() == 8);
    s.slice.left = 40;  // it does not fit: stretched
    CHECK(sprite_preview(s, to, 2, 0).size() == 1 && sprite_preview(s, to, 2, 0).front().to == to);
    s.scale = ui::SheetScale::kTile;
    CHECK(sprite_preview(s, to, 2, 0).front().tile_x && sprite_preview(s, to, 2, 0).front().tile_kx == 2);
    s.scale = ui::SheetScale::kInteger;
    CHECK(sprite_preview(s, to, 2, 0).front().to == (ui::Rect{26, 20, 96, 80}));
}

}  // namespace

int main() {
    bounds();
    regions();
    edges();
    preview();
    if (failures == 0) std::puts("editor_uidoc_sprites: ok");
    return failures == 0 ? 0 : 1;
}
