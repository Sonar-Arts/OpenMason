// The UI workspace, as tools see it: its documents, and how each is shown.
#pragma once

#include "omformat/image.hpp"
#include "uidoc/documents.hpp"
#include "uidoc/stage.hpp"
#include "uidoc/view_state.hpp"

namespace mason::editor::agent {

class UiDesk {
public:
    virtual ~UiDesk() = default;

    virtual uidoc::Documents& documents() = 0;
    virtual uidoc::Stage& stage(uidoc::UiDocument& d) = 0;
    virtual uidoc::DocumentView& view(uidoc::UiDocument& d) = 0;
    virtual uidoc::HostLook look() = 0;  // of the game, for a screen of one's own

    // What somebody typed and the document does not have yet.
    virtual bool unsaved(const uidoc::UiDocument& d) { return d.unsaved(); }
    virtual void settle(uidoc::UiDocument&) {}  // puts typed text there, before another edit of it
    virtual bool complete(uidoc::UiDocument&) { return true; }  // and all else, before it is saved. False: its message says why it cannot

    virtual void show() {}  // the workspace comes to the front
    virtual uidoc::Documents::Opened open(const fs::path& file) { return documents().open(file); }
    // The next frame of a running preview, as the designer paints it.
    virtual cenda::omformat::RgbaImage picture(uidoc::UiDocument& d, const mason::ui::Metrics& frame) = 0;
    virtual void files_written() {}  // some of the project are new
};

}  // namespace mason::editor::agent
