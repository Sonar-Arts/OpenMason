// Cards, list rows and labels, for pages that offer things rather than edit them (the hub). Drawn on ImGui's draw list in the
// colours of the theme; every one that can be pressed is an ordinary ImGui item, for the keyboard too. They ease between states.
#pragma once

#include "app/ui.hpp"

namespace mason::editor {

// A length made for the standard font size, at the one in use.
float points(float at_standard_size);

// Moves towards `target` a little every frame, the same way at any frame rate, and ends exactly there. Kept in the window that is
// drawn, under `id`; the first time it is `first`.
float eased(ImGuiID id, float target, float first, float rate = 16);

struct CardText {
    std::string title;
    std::string text;    // dimmer, under the title
    std::string note;    // a card's last line; at the right of a row
    std::string badge;   // in a card's corner; "" for none
    bool faded = false;  // it is not there any more
};
struct CardUse {
    bool clicked = false;  // or chosen with the keyboard; not the second click of two
    bool opened = false;   // clicked twice
    bool menu = false;     // clicked with the right button
};
// Two lines of title and two of text at most.
CardUse card(const char* id, ImVec2 size, const CardText& text, bool selected);
// One line each.
CardUse list_row(const char* id, ImVec2 size, const CardText& text, bool selected);

// An entry of a sidebar, as wide as there is room. The label is its id.
bool nav_row(const char* label, bool selected, float height = 38);
// A value and what pressing it does, at the right: "~/Projects      Change".
bool value_row(const char* id, const std::string& value, const char* action);

// The head of a section that opens and shuts, as wide as there is room. True while it is open.
bool foldout(const char* title, bool& open);

// A line that begins in the accent colour.
void rule();
// Letters of a size as Java's painter counts it (16 is a title, 14 a name, 13 a button, 12 and 11 beside them), for ImGui's own
// widgets. Until ImGui::PopFont.
void push_letters(float size, bool medium);
// Small, dim and in capitals, with a line to the right.
void small_heading(const char* title);
// The head of a page about one thing: its first letter large on a panel, then its name and a badge.
void hero(const std::string& name, const std::string& badge);

}  // namespace mason::editor
