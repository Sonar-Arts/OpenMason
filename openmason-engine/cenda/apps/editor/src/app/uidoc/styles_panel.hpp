// The sheets of the document with their rules, tokens and transitions, and why the chosen element looks as it does: rules that fit it are marked,
// declarations others win over are struck through. A shared sheet is only shown; it belongs to its own file. Java: StyleSheetPanel.
#pragma once

#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

class StylesPanel {
public:
    static constexpr const char* kTitle = "Style Sheets###uiStyles";
    explicit StylesPanel(Shared& shared) : s_(shared) {}
    void draw();

private:
    struct Shown {
        const std::string& id;
        const ui::Sheet& sheet;
        bool editable;
        const StyleTrace& trace;  // of what is chosen; empty without
    };

    void draw_content(bool fresh);  // fresh: no field is typed into
    void sheet_list(UiDocument& d, const std::vector<std::string>& sheets);
    void add_sheet(UiDocument& d);
    void attach_shared(UiDocument& d, const std::string& id);
    SheetPtr shared_sheet(const std::string& id);
    StyleTrace trace_of_selection();
    // The sheet of a rule in a trace as the document names it: "main" for its own "demo:ui/pause#main". Those of components keep their long name.
    std::string sheet_of(const StyleTrace::Rule& r) const;
    void sheet_body(const UiDocument& d, const std::string& id);
    void tokens(const Shown& s);
    void new_rule(const std::string& sheet);
    void matched(const UiDocument& d);

    // styles_rule.cpp
    void rule_card(const Shown& s, int index);
    void selector_line(const Shown& s, int index, int match, float width);  // match: in the trace, -1 when it does not fit
    void declarations(const Shown& s, int index, int match);
    void transitions(const Shown& s, int index);
    void add_declaration(const std::string& sheet, int index);
    // Checks the value first; what is wrong with it stands above the rules.
    bool declare(const std::string& sheet, int index, const std::string& property, const std::optional<ui::Value>& value);

    Shared& s_;
    std::string sheet_;  // chosen in the list; "#matched": the cascade of what is chosen
    FieldHold hold_;
    std::string body_, primary_;  // the sheet that shows, and the element its rules are marked for
    bool only_matching_ = false;
    std::string new_sheet_, new_token_, new_token_value_, new_property_, new_value_, error_;
    struct Typed {
        std::string text, source;
    };
    std::map<std::string, Typed> selectors_;  // as they are typed, by "sheet#index"
    int adding_to_ = -1, scroll_to_ = -1;     // a rule
};

}  // namespace mason::editor::uiwork
