// Elements between documents. What is copied is a small document itself: the elements, and the dependencies they need with the bytes
// of the embedded ones. As text it goes over the clipboard of the desktop, also to the Java editor.
#pragma once

#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

std::optional<author::Archive> copy_elements(const author::Archive& doc, const Keys& keys);  // none: there is nothing to copy
std::string to_text(const author::Archive& payload);  // "OPENMASON-UI-ELEMENTS/1:<base64>"; "" when it cannot be written
std::optional<author::Archive> elements_from_text(std::string_view text);  // none: it is something else
Command paste(author::Archive payload, const Place& at);  // with ids and names of their own; they are chosen then

}  // namespace mason::editor::uidoc
