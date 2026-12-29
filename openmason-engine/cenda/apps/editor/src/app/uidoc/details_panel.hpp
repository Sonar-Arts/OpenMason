// Everything that can be set of what is chosen, or of the document when nothing is: a head with the element's name and classes, a search, and sections for
// its layout, its looks, the properties of its widget, its bindings, the component it uses, and its style as it is written and as it came out. For an element
// inside a component every field makes an override. Java: DetailsPanel.
#pragma once

#include "app/uidoc/details_rows.hpp"

namespace mason::editor::uiwork {

class DetailsPanel {
public:
    static constexpr const char* kTitle = "Details###uiDetails";
    explicit DetailsPanel(Shared& shared) : s_(shared), images_(shared) {}
    void draw();

private:
    bool section(const std::string& name, bool open_at_first, const std::function<void()>& draw);

    // details_panel.cpp
    void draw_content();
    void draw_document();
    void draw_head(const DetailsTarget& t);
    void draw_name(const ui::Node& n, float width);
    void draw_classes(const DetailsTarget& t);
    void draw_looks(DetailRows& rows);
    void draw_props(DetailRows& rows, const Widget& w, bool common);  // the widget's own, or those for input and accessibility
    // details_component.cpp
    void draw_bindings(const DetailsTarget& t);
    void draw_new_binding(const DetailsTarget& t, float width);
    void draw_component(DetailRows& rows);
    void draw_overrides(const DetailsTarget& t);
    ArchivePtr component(const std::string& id);  // null: not to be found, or there is no screen
    // details_style.cpp
    void draw_declarations(const DetailsTarget& t);
    void draw_computed(const DetailsTarget& t);

    fields::Result value_field(DetailRows& rows, const std::string& id, ui::ValueType type, const fields::Authored& authored, const fields::Maybe& effective, float width,
                               const std::function<fields::Maybe(const std::string&)>& parse);

    Shared& s_;
    ImageField images_;
    std::string search_;
    std::map<std::string, bool> sections_;  // whether it is open
    bool searching_ = false;

    FieldHold hold_;
    Keys keys_;  // what it shows

    // What is typed, until it counts; `_of` says of what it is.
    std::string name_, name_of_, class_, source_, source_of_, display_name_, display_name_of_;
    bool typing_name_ = false, typing_source_ = false;
    std::string bind_target_, bind_path_, new_property_, new_value_, new_value_problem_;
};

std::string spaced(std::string_view camel);  // "maxLength": "Max Length"

}  // namespace mason::editor::uiwork
