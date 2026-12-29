// What a document can be made of, by category: the widgets of the engine and of the game, and the components of the document and of its
// project. Java: PalettePanel, without its window.
#pragma once

#include "uidoc/node_commands.hpp"
#include "uidoc/project.hpp"

namespace mason::editor::uidoc {

struct PaletteItem {
    std::string payload;  // "widget:<type>" or "component:<id>"
    std::string type;     // for its glyph
    std::string label, description;
    std::string feature;  // that a document requires with it; "": none
};
struct PaletteSection {
    std::string name;
    std::vector<PaletteItem> items;
};

// `doc` null: no document is open.
std::vector<PaletteSection> palette(const UiDocument* doc, ProjectContext& project);
bool matches(const PaletteItem& item, std::string_view query);  // lower case; "" is in all

// Places what a payload names. A component of the project brings the rows it needs.
Command place_palette_item(const std::string& payload, ProjectContext& project, const Place& at);

}  // namespace mason::editor::uidoc
