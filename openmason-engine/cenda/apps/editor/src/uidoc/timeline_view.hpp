// How the timeline of a document was last looked at, kept in its file beside what the runtime reads (editor/timeline.json): the open
// clip, the zoom and scroll of each, and the frames to snap to.
#pragma once

#include "archive.hpp"

#include <optional>
#include <set>

namespace mason::editor::uidoc {

namespace author = mason::ui::author;

struct TimelineView {
    static constexpr std::string_view kEntry = "editor/timeline.json";
    struct Clip {
        float zoom = 1;    // 1: the clip fits
        float scroll = 0;  // seconds
    };

    std::string active_clip;  // empty: none
    float snap_fps = 60;      // 0: off
    std::map<std::string, Clip, std::less<>> clips;

    Clip& clip(const std::string& id) { return clips[id]; }
    void prune(const author::Archive& a);  // forgets clips the document does not have

    static TimelineView restore(const author::Archive& a);  // what is damaged is as new
    std::optional<author::Bytes> stamp(const author::Archive& a);  // the entry; none: there is no clip
};

}  // namespace mason::editor::uidoc
