// What a document can be made of: the widgets by category, and the components of the project and of the document. An entry is dragged onto the
// canvas or the hierarchy, or clicked twice to be added at the selection. Java: PalettePanel.
#pragma once

#include "app/uidoc/shared.hpp"
#include "uidoc/palette.hpp"

namespace mason::editor::uiwork {

class PalettePanel {
public:
    static constexpr const char* kTitle = "Palette###uiPalette";
    explicit PalettePanel(Shared& shared) : s_(shared) {}
    void draw();

private:
    void row(const PaletteItem& item, bool enabled);

    Shared& s_;
    std::string search_;
    std::set<std::string> shut_;  // sections
};

}  // namespace mason::editor::uiwork
