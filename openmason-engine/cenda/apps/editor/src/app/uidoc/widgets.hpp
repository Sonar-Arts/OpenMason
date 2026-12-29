// Small controls the panels of the UI workspace share: the Java editor's EditorWidgets. Glyph buttons and toggles, segmented controls, search fields,
// chips and badges. Their colours come from ImGui's style in use, the accent is its HeaderActive.
#pragma once

#include <imgui.h>

#include <functional>
#include <initializer_list>
#include <string>

namespace mason::editor::widgets {

// Paints a glyph (glyphs.hpp) into a square of size s.
using Glyph = std::function<void(ImDrawList*, float x, float y, float s, ImU32 color)>;

ImU32 color(ImGuiCol of, float alpha);  // of the style, with this alpha
inline ImU32 accent(float alpha) { return color(ImGuiCol_HeaderActive, alpha); }
inline ImU32 text(float alpha) { return color(ImGuiCol_Text, alpha); }
inline ImU32 dim(float alpha) { return color(ImGuiCol_TextDisabled, alpha); }
inline ImU32 frame(float alpha) { return color(ImGuiCol_FrameBg, alpha); }
inline ImU32 border(float alpha) { return color(ImGuiCol_Border, alpha); }
inline ImU32 window(float alpha) { return color(ImGuiCol_WindowBg, alpha); }
ImU32 accent_text();  // the accent, for letters on a trace of it
ImU32 on_accent();    // letters on all of it

// on: lit, as a toggle. False while it is not enabled.
bool icon_button(const char* id, float size, const Glyph& glyph, const char* tooltip, bool on = false, bool enabled = true);
// Cells side by side. Returns the one that was pressed or -1; selected may be -1.
int segmented(const char* id, int selected, float cell, std::initializer_list<Glyph> glyphs, std::initializer_list<const char*> tooltips);
// The same with words, and a glyph before each where `lead` has some.
int segmented_text(const char* id, int selected, std::initializer_list<const char*> labels, float height, std::initializer_list<Glyph> lead = {});

bool search_field(const char* id, std::string& value, const char* hint);  // as wide as there is room. True when it changed
std::string trimmed(const std::string& typed);   // without blanks around it
std::string query_of(const std::string& typed);  // what a search looks for: that in lower case
bool chip(const char* id, const std::string& label, bool removable, ImU32 tint);  // true when its cross was pressed
void badge(const std::string& label, ImU32 tint);
void caption(const std::string& label);  // in capitals, with a hairline to the edge
void empty_state(const char* title, const std::string& body);
void dim_text(const std::string& text);  // as it is, without a format
void tip(const std::string& text);       // on the last item

}  // namespace mason::editor::widgets
