// The colour column of the Texture Editor: the colour somebody paints with, those used last, and the palettes.
#pragma once

#include "app/small_picture.hpp"
#include "app/ui.hpp"
#include "core/preferences.hpp"
#include "paint/painter.hpp"
#include "paint/palette.hpp"

#include <array>

namespace mason::editor {

class ColorColumn {
public:
    explicit ColorColumn(Preferences& preferences);

    void draw(paint::Painter& painter);  // into the current window; what is chosen here is painter.color
    void take(paint::Color c);  // from the canvas
    void used(paint::Color c);  // somebody painted with it: it goes to the front of "Recent"
    const paint::Palettes& palettes() const { return palettes_; }
    void set_palettes(paint::Palettes palettes) { palettes_ = std::move(palettes), keep_palettes(); }
    const std::vector<paint::Color>& recent() const { return recent_; }

private:
    enum class Row { choose, create, remove };  // what stands over the palette

    paint::Color color() const { return paint::from_hsv(hsv_, alpha_); }
    void draw_head();
    void draw_hex();
    void draw_kinds();
    void draw_square(float side);
    void draw_hue(float height);
    void draw_sliders();
    void draw_channel(int channel);
    void draw_alpha(float width);
    void draw_recent();
    void remember(paint::Color c);
    void draw_palette();
    void draw_palette_choice();
    void draw_palette_name();
    void draw_palette_question();
    void draw_colors();
    void draw_color(int i);
    void draw_add();
    void keep_palettes();

    Preferences& preferences_;
    paint::Palettes palettes_;
    std::vector<paint::Color> recent_;

    // Kept as this and not as a colour, so that gray and black still have a hue.
    paint::Hsv hsv_;
    int alpha_ = 255;
    paint::Color previous_ = paint::kBlack, last_used_ = paint::kBlack;

    bool sliders_ = false;  // red, green and blue in place of the square
    std::array<char, 17> hex_{};
    paint::Color hex_shows_ = ~paint::kBlack;
    bool typing_hex_ = false;
    SmallPicture square_, hue_bar_, alpha_bar_;

    Row row_ = Row::choose;
    std::array<char, 65> name_{};
    std::string name_error_;
    bool focus_name_ = false;
};

}  // namespace mason::editor
