// What an element says, to the eye and to a screen reader: its localized text and the semantic tree of a document
// (docs/ui-program/ui-input.md sections 8 and 9). The tree is metadata for a platform bridge, tests and the editor.
#pragma once

#include "instance.hpp"
#include "l10n.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

// The message named by the element's `textKey`, `tooltipKey` or `placeholderKey`, with its `textArgs`; else the plain
// property, else the key, which is then reported as MISSING_TEXT_KEY.
std::string label_text(const Element& e, const Localizer& l10n);
std::string tooltip_text(const Element& e, const Localizer& l10n);
std::string placeholder_text(const Element& e, const Localizer& l10n);

struct AccessibleNode {
    std::string key, role, name, description, value;
    // focusable, focused, disabled, checked, invalid, read-only, modal, status:<s>
    std::vector<std::string> states;
    Rect bounds;
    std::vector<std::string> hints;  // "<glyph>: <label>"
    std::vector<AccessibleNode> children;
};

// `role`, else the widget type's; "none" when neither says.
std::string accessible_role(const Element& e);
// `accessibleName`, else what the element shows: its text, its labels' for a control, its placeholder, its tooltip.
std::string accessible_name(const Element& e, const Localizer& l10n);

// What the player presses for an action ("ui.submit" -> "Enter"), empty when unbound; none for an unknown action.
using Glyph = std::function<std::optional<std::string>(std::string_view action)>;

// Collapsed and hidden elements are left out; an element without role and name gives its place to its children.
AccessibleNode accessibility_tree(const Instance& ui, const Localizer& l10n, const Element* focused, const Glyph& glyph);

}  // namespace mason::ui
