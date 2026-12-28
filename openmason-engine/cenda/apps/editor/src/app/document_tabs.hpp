// The tabs of a workspace that can have several documents open.
#pragma once

#include "app/save_flow.hpp"

namespace mason::editor {

// Into the current window: a tab for each, a dot on those that are unsaved. Closing one asks about its changes.
void draw_document_tabs(DocumentSet& documents, SaveFlow& saving);

}  // namespace mason::editor
