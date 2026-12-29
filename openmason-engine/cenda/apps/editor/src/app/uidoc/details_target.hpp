// What the Details panel edits: elements of the document (an edit goes to all of them; values that differ show as mixed), or one element inside a
// component, where an edit becomes an override of the instance. What is in effect, and why, is that of the element chosen last. Java: InspectorTarget.
#pragma once

#include "app/uidoc/shared.hpp"
#include "app/uidoc/value_fields.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/override_commands.hpp"

namespace mason::editor::uiwork {

struct DetailsTarget {
    UiDocument& doc;
    ArchivePtr archive;                    // as it was when the panel began to draw: `nodes` and `overridden` are in it
    Keys keys;
    std::vector<const ui::Node*> nodes;    // empty inside a component
    std::optional<OverrideTarget> inside;  // of a component: which element of which instance
    const ui::Override* overridden = nullptr;
    Element element;                       // none: it is not on the running screen
    ui::ComputedStyle shown;               // its style
    StyleTrace trace;

    // Of the document in front. None: nothing of `chosen` is there.
    static std::optional<DetailsTarget> of(Shared& s, const Keys& chosen);

    bool internal() const { return inside.has_value(); }
    bool multi() const { return nodes.size() > 1; }
    const ui::Node* node() const { return nodes.empty() ? nullptr : nodes.front(); }
    std::string type() const;  // "": different ones
    const Widget* widget() const;

    fields::Authored style(std::string_view property) const;
    fields::Maybe effective(std::string_view property) const;
    std::string origin(std::string_view property) const;  // "rule .panel  (pause)", "inline style"
    std::string keyword(std::string_view property, const char* fallback) const;  // the one that is set, else in effect
    Command set_style(const std::string& property, const fields::Maybe& value) const;  // none: resets it
    Command set_style(const Declarations& declarations, std::string label) const;

    fields::Authored prop(std::string_view name) const;
    fields::Maybe effective_prop(const std::string& name) const;
    Command set_prop(const std::string& name, const fields::Maybe& value) const;
    bool bound(const std::string& target) const;  // "style:color"
};

}  // namespace mason::editor::uiwork
