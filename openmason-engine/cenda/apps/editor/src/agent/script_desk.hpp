// What scripts reach besides the model: the texture and the UI documents that are open, the library, and the Scripting window.
#pragma once

#include "paint/texture_document.hpp"
#include "uidoc/ui_document.hpp"

#include <memory>
#include <vector>

namespace mason::editor::agent {

class ScriptDesk {
public:
    virtual ~ScriptDesk() = default;

    // In front in the Texture Editor, with nothing half done on it; null: none is open.
    virtual std::shared_ptr<paint::TextureDocument> texture() = 0;
    virtual std::vector<std::shared_ptr<uidoc::UiDocument>> ui_documents() = 0;
    virtual fs::path library() = 0;  // ~/.openmason/scripts
    // False: there is no window. script: a name in the library to begin with, or "".
    virtual bool show_window(const std::string& script) = 0;
};

}  // namespace mason::editor::agent
