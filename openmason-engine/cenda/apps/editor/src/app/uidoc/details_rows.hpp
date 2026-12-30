// The rows of the Details panel: a dim label, the field, and an arrow that resets what was set here. What was set has a bar at its left (violet for an
// override of a component) and a bright label; else the field shows the value in effect, dim, and the label's tooltip where that comes from. Rows that do
// not fit the search are left out. Java: DetailRows.
#pragma once

#include "app/uidoc/details_target.hpp"
#include "app/uidoc/image_field.hpp"
#include "app/uidoc/panel_widgets.hpp"

namespace mason::editor::uiwork {

class DetailRows {
public:
    DetailRows(Shared& shared, const DetailsTarget& target, ImageField& images, std::string_view search);

    const DetailsTarget& target() const { return t_; }
    bool visible(std::string_view label, std::string_view property) const;
    static float label_width();

    // A row of any kind: begin() draws the label and returns how wide the field may be, end() the arrow; true when that was pressed.
    float begin(const std::string& label, const std::string& tooltip, bool authored, bool bound);
    bool end(bool authored, const std::string& what);
    void apply(const fields::Result& r, const std::function<Command(const fields::Maybe&)>& command);

    // --- Properties of the style ---
    void length(const char* label, const char* property, bool allow_auto);
    void number(const char* label, const char* property, float speed, float min, float max, bool integer);
    void unit(const char* label, const char* property);
    void color(const char* label, const char* property);
    void keyword(const char* label, const char* property);
    void asset(const char* label, const char* property, std::initializer_list<ui::DependencyKind> kinds);
    void image(const char* label, const char* property);
    // A keyword as cells with a glyph each.
    void segmented(const char* label, const char* property, std::initializer_list<const char*> words, std::initializer_list<widgets::Glyph> glyphs,
                   std::initializer_list<const char*> tips);

    std::vector<std::string> tokens() const;  // "--accent": the variables in reach
    std::vector<std::string> asset_ids(std::initializer_list<ui::DependencyKind> kinds) const;  // of the table; no kinds: all

private:
    using Draw = std::function<fields::Result(const std::string& id, const fields::Authored& authored, const fields::Maybe& effective, float width)>;
    void style_row(const char* label, const char* property, const Draw& draw);

    Shared& s_;
    const DetailsTarget& t_;
    ImageField& images_;
    std::string search_;  // in small letters
};

}  // namespace mason::editor::uiwork
