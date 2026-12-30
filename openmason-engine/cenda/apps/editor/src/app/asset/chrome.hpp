// The painted bars of the asset windows: what can be done with the file, its tabs as pills, and the head of a card in a list. The Java
// editor's EditorChrome and RowHeaderStrip.
#pragma once

#include "app/asset/strip.hpp"

#include <span>

namespace mason::editor::assetui {

struct EditorBar {
    bool loaded = false, unsaved = false;
    std::string file;       // at the right end
    std::string open_text;  // "Open Different SBO..."
};
struct ExportBar {
    bool possible = false;
    std::string source;  // at the right end
    std::string why_not;
};
enum class BarUse { none, save, save_as, open, write, cancel };
// tabs: none, or their names. selected follows the clicks.
BarUse draw_bar(const EditorBar& bar, std::span<const std::string> tabs, std::size_t& selected);
BarUse draw_bar(const ExportBar& bar, std::span<const std::string> tabs, std::size_t& selected);

struct RowHead {
    struct Action {
        const char *id, *text;
        bool enabled = true;
    };
    std::string badge;
    bool special = false;  // the badge in the accent colour
    std::string title;     // "" = "(unnamed)"
    std::string detail;
    std::vector<Action> actions;
};
std::string head_id(std::size_t row);  // of the strip
// The ids of its parts are those of the actions, and "remove".
Strip::Use draw_head(std::size_t row, const RowHead& head);

// For heads of another shape.
inline constexpr float kHeadHeight = 34, kPillHeight = 24, kRemoveWidth = 26, kLetter = 6.8f;  // kLetter: how wide one is taken to be
void paint_card(Painter& g, float x, float y, float w, float h, const Strip::Ease& s);
void paint_remove(Painter& g, float x, float y, float w, float h, const Strip::Ease& s);
void paint_title(Painter& g, float x, float y, float w, float h, float badge_width, const std::string& title, const std::string& detail);

}  // namespace mason::editor::assetui
