// What tools read of a UI document, as JSON: its tree, one element with where each value of its style comes from, its style sheets and
// sprite sheets. Out of the source, and with a `screen` (else null) that has laid it out also what only shows when it runs.
#pragma once

#include "assets.hpp"
#include "core/value.hpp"
#include "uidoc/texture_files.hpp"
#include "uidoc/tree.hpp"

namespace mason::editor::uidoc {

class Screen;

// "#name" or "#name/inner" with the id of the element of that name; anything else as it is. Throws std::invalid_argument for a name nobody has.
std::string resolve_key(const ui::Node& root, const std::string& key);

// `internals`: also what is inside component instances, which only a screen knows. A component's contract is at its root.
Value inspect_tree(const author::Archive& doc, Screen* screen, bool internals);
Value inspect_contract(const ui::Component& c);
// Of an element inside a component: its node there, and what this document overrides. `computed`: also its style, and the rules that
// match. Throws std::invalid_argument when there is no such element.
Value inspect_element(const author::Archive& doc, Screen* screen, const std::string& key, bool computed);
// With a `key` also the rules that match that element, which has to be on the screen; "": none.
Value inspect_sheets(const author::Archive& doc, Screen* screen, const std::string& key);
// With the regions that do not fit the textures as they are now.
Value inspect_sprites(const author::Archive& doc, const author::Sources& sources, const Containers& containers);

}  // namespace mason::editor::uidoc
