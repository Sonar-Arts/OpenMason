// What the panels of the model editor are put together from, as in the Java editor (ImGuiComponents, ThemedWidgets, TransformGroupWidget): heads of
// their sections, three numbers under each other, and buttons in other colours than the usual one.
#pragma once

#include "app/ui.hpp"

namespace mason::editor {

// The name of a section on a bar, with a line in the accent colour before it.
void panel_heading(const std::string& title);
// A dim name over X, Y and Z, each in its colour and with a field to drag. True when one was changed.
bool axes_group(const char* title, float* xyz, float step, const char* format);

// Around buttons: letters in the accent colour on a trace of it, for what adds something.
struct SoftAccent {
    SoftAccent();
    ~SoftAccent() { ImGui::PopStyleColor(4); }
    SoftAccent(const SoftAccent&) = delete;
    SoftAccent& operator=(const SoftAccent&) = delete;
};
bool soft_danger_button(const char* label, ImVec2 size = {});       // it takes something away, but not for good
bool toggle_button(const char* label, bool on, ImVec2 size = {});   // lit while it is on
// A tooltip on the last item, also while it is disabled: that says why.
void help_even_if_disabled(const char* text);

}  // namespace mason::editor
