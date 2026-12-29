// What a new UI document begins with.
#pragma once

#include "uidoc/tree.hpp"

namespace mason::editor::uidoc {

enum class Template { blank_screen, menu_screen, blank_component, button_component };
struct TemplateInfo {
    Template id;
    std::string_view title, description;
    bool component;
};
inline constexpr TemplateInfo kTemplates[] = {
    {Template::blank_screen, "Blank Screen", "A full-window root, centred", false},
    {Template::menu_screen, "Menu Screen", "Stone panel with a title and three buttons", false},
    {Template::blank_component, "Blank Component", "An empty reusable component", true},
    {Template::button_component, "Button Component", "A button with a label parameter", true},
};

author::Archive make_document(Template t, const std::string& document_id, const std::string& display_name);

}  // namespace mason::editor::uidoc
