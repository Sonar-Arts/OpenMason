// Fonts, measuring and line breaking. Layout, painting and text editing all read the same lines from here, so a label
// is exactly as tall as what it paints and a click lands on the character that was drawn there.
#pragma once

#include "text_edit.hpp"
#include "ui_sprite.hpp"

#include "include/core/SkFont.h"

#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

// --- TextRows --------------------------------------------------------------------------------------------------

struct TextStyle {
    std::optional<uint32_t> color;  // none: the element's
    bool bold = false, italic = false, underline = false;
    friend bool operator==(const TextStyle&, const TextStyle&) = default;
};
struct TextSpan {
    TextStyle style;
    std::string text;
};
struct TextRun : TextSpan {
    float x = 0, width = 0;  // from the line's left edge
};
struct TextRow {
    std::vector<TextRun> runs;
    float width = 0;
};
struct TextRows {
    std::vector<TextRow> lines;
    float width = 0;  // the widest
};

// [color=#RRGGBB], [color=#RRGGBBAA], [b], [i], [u] and their closing tags; "\[" and "\\" are literal, as is any other
// bracket.
std::vector<TextSpan> parse_markup(std::string_view text);

enum class WhiteSpace {
    kNoWrap,   // one line, as given
    kNormal,   // runs of white space are one space; wraps at spaces
    kPreWrap,  // keeps spaces, breaks at \n, wraps at spaces
};
using MeasureText = std::function<float(std::string_view text, const TextStyle& style)>;
// TextRows no wider than `width`; spaces at a wrap are dropped, a word wider than a line breaks between grapheme clusters.
// max_lines 0: any number. `ellipsis` ends a cut or overfull last line with "...".
TextRows break_lines(const std::vector<TextSpan>& text, WhiteSpace white_space, float width, int max_lines, bool ellipsis, const MeasureText& measure);

bool is_blank(std::string_view text);  // nothing but white space

// --- Elements -----------------------------------------------------------------------------------------------

class Texts {
public:
    // `shown`: the text an element shows for its property "text" or "placeholder", localized. Unset: the property.
    using Shown = std::function<std::string(const Element&, std::string_view property)>;
    explicit Texts(Assets& assets, Shown shown = {}) : assets_(assets), shown_(std::move(shown)) {}

    float text_scale = 1;  // the player's; Instance::remeasure_all after a change
    void set_typeface(sk_sp<SkTypeface> face) { face_ = std::move(face); }  // for text without a font style

    // Context::measure and Context::baseline.
    Size measure(const Element& e, float width, MeasureMode width_mode, float height, MeasureMode height_mode, float scale);
    float baseline(const Element& e, float width, float height, float scale);

    std::string shown(const Element& e, std::string_view property) const { return shown_ ? shown_(e, property) : std::string(e.text(property)); }
    std::optional<SkFont> font(const Element& e, float scale) const;
    // The house typeface at a size on the half-pixel grid (canvas text, the tooltip).
    std::optional<SkFont> house_font(float px) const;
    // What editing a TextField measures with; half-em cells without a typeface.
    TextLine text_line(const Element& e, float scale) const;

    // Labels that wrap, end in an ellipsis, limit their lines or carry markup; the others are one plain string.
    static bool breaks_lines(const Element& label);
    // Kept per label until something it depends on changes.
    const TextRows& lines(const Element& label, float width, float scale);
    static SkFont styled(SkFont font, const TextStyle& style);
    static float line_pitch(const Element& label, const SkFont& font, float scale);  // from baseline to baseline

private:
    struct Key {
        std::string text;
        bool rich, ellipsis;
        WhiteSpace white_space;
        int max_lines;
        SkTypefaceID face;
        float font_size, width;
        friend bool operator==(const Key&, const Key&) = default;
    };
    struct Broken {
        std::optional<Key> key;
        TextRows lines;
    };

    Assets& assets_;
    Shown shown_;
    sk_sp<SkTypeface> face_;
    PerElement<Broken> broken_;
};

}  // namespace mason::ui
