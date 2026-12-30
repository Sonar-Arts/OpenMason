// The rows of the preferences: one column of labels, one of controls, one way to head them. The Java editor's PreferencesRows.
#pragma once

#include "app/ui.hpp"

#include <span>

namespace mason::editor::rows {

inline constexpr float kLabels = 260;    // the column of labels, with the "(?)" at its right end
inline constexpr float kControls = 240;  // every slider, list and field

void section(const std::string& title);  // dim capitals over a line
void group(const std::string& title);    // a dim name inside a section

// Writes the label, and `tip` behind a "(?)" when there is one. What comes next is the control.
void begin(const std::string& label, const std::string& tip);
bool slider(const char* label, const char* tip, float& value, float low, float high, const char* format);
bool whole_slider(const char* label, const char* tip, int& value, int low, int high);
bool whole(const char* label, const char* tip, int& value, int step);  // with "-" and "+"
bool text(const char* label, const char* tip, std::string& value, ImGuiInputTextFlags flags = 0);
bool combo(const char* label, const char* tip, std::span<const char* const> items, int& chosen);
bool checkbox(const char* label, const char* tip, bool& value);

// A value that is only read, as a key looks.
void keycap(const std::string& text, ImVec2 size);

}  // namespace mason::editor::rows
