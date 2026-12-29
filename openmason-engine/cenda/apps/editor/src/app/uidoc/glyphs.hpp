// Vector glyphs for the UI editor, drawn straight into an ImDrawList.
// Each glyph draws into an s x s square at (x, y), in any theme color.
#pragma once

#include <imgui.h>

#include <string_view>

namespace mason::editor::glyphs {

// Glyph key of a game widget (an installed theme's widget or any namespaced type) and of exports.
inline constexpr std::string_view kGameWidget = "game:widget";

// The glyph for a widget type (Instance for components; unknown types get a dashed box).
void widget(ImDrawList* dl, std::string_view type, float x, float y, float s, ImU32 col);

// A filled diamond with a cut: Unreal's "user widget"/component mark.
void component(ImDrawList* dl, float x, float y, float s, ImU32 col);

// Category tint of a widget type: fixed mid-tones that read on light and dark themes.
ImU32 type_color(std::string_view type, float alpha);

void eye(ImDrawList* dl, float x, float y, float s, ImU32 col, bool open);
void lock(ImDrawList* dl, float x, float y, float s, ImU32 col, bool locked);
void link(ImDrawList* dl, float x, float y, float s, ImU32 col);
void warning(ImDrawList* dl, float x, float y, float s, ImU32 col);
void error(ImDrawList* dl, float x, float y, float s, ImU32 col);
void info(ImDrawList* dl, float x, float y, float s, ImU32 col);
void play(ImDrawList* dl, float x, float y, float s, ImU32 col);
void stop(ImDrawList* dl, float x, float y, float s, ImU32 col);
void pencil(ImDrawList* dl, float x, float y, float s, ImU32 col);
void plus(ImDrawList* dl, float x, float y, float s, ImU32 col);
void cross(ImDrawList* dl, float x, float y, float s, ImU32 col);

// Small curved arrow: "reset to default" (Unreal's yellow revert arrow).
void reset(ImDrawList* dl, float x, float y, float s, ImU32 col);
void chevron(ImDrawList* dl, float x, float y, float s, ImU32 col, bool open);

// Arrow pointing in a flex direction (row, column, row-reverse, ...).
void direction(ImDrawList* dl, std::string_view dir, float x, float y, float s, ImU32 col);

// Distribution glyph for justify-content/align-items: bars laid along the
// main axis (horizontal) placed by the keyword.
void justify(ImDrawList* dl, std::string_view keyword, bool horizontal, float x, float y, float s, ImU32 col);

// Cross-axis placement glyph for align-items/align-self.
void align(ImDrawList* dl, std::string_view keyword, bool horizontal_main, float x, float y, float s, ImU32 col);

// Align/distribute toolbar glyphs.
void align_op(ImDrawList* dl, std::string_view op, float x, float y, float s, ImU32 col);

void arrow(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float t, float s);

// Dashed outline (unknown widget types, slot hosts).
void dashed_rect(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float t);
void dashed(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float t, float dash, float gap);

// Diagonal hatching inside a rect (flex gaps).
void hatch(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float spacing);

ImU32 rgba(float r, float g, float b, float a);

// col (packed ABGR) with its alpha multiplied by alpha.
ImU32 with_alpha(ImU32 col, float alpha);

}  // namespace mason::editor::glyphs
