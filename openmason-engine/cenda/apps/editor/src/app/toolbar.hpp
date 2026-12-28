// Toolbars as in the Java editor: one row of flat buttons that show only under the mouse, filled while they are on, in groups with
// a thin line between them. A group that does not fit any more begins a new row.
#pragma once

#include "app/ui.hpp"

#include <span>

namespace mason::editor {

// The row's measures, for as long as it lives. Its items follow each other by themselves.
class Toolbar {
public:
    enum class Kind { workspace, view };  // above the panels, or in one above what it shows
    explicit Toolbar(Kind kind);
    ~Toolbar();
    Toolbar(const Toolbar&) = delete;
    Toolbar& operator=(const Toolbar&) = delete;

    bool button(const char* label, const std::string& tip, bool enabled = true);
    bool toggle(const char* label, bool& on, const std::string& tip);  // true when it was pressed
    // One of several, side by side. Returns the one that is pressed, or -1.
    int choice(std::span<const char* const> labels, int now, std::span<const std::string> tips);
    // As wide as its longest item. True when `now` changed.
    bool combo(const char* id, std::span<const char* const> items, int& now, const std::string& tip);
    void divide();
    // What comes next stands at the right end, if there is room for it.
    void to_the_right(float width);
    static float width_of(std::span<const char* const> buttons);
    void text_at_the_right(const std::string& text);

private:
    void next();
    void line();
    void end_group();
    ImGuiID group_id() const;
    bool fits(float width) const;
    Kind kind_;
    float gap_;
    bool first_ = true;  // of its group
    int group_ = 0;
    float group_from_ = 0;
};

// A label over a picture, readable on any of it. Returns where it ends below.
float pill(ImVec2 at, const std::string& text, Tone tone);

}  // namespace mason::editor
