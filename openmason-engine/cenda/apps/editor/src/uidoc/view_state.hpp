// How a document is looked at in the designer: zoom, frame, what is hidden and locked there. Nothing of it is source; it is kept in
// the file (editor/workspace.json) by a save and is there again when that is opened.
#pragma once

#include "uidoc/canvas_transform.hpp"
#include "uidoc/timeline_view.hpp"
#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

struct ResolutionPreset {
    std::string_view label, note;
    int width, height;
};
inline constexpr ResolutionPreset kResolutions[] = {
    {"1280 x 720", "HD 16:9", 1280, 720},         {"1280 x 800", "Steam Deck 16:10", 1280, 800}, {"1366 x 768", "Laptop", 1366, 768},
    {"1920 x 1080", "Full HD 16:9", 1920, 1080},  {"1920 x 1200", "16:10", 1920, 1200},          {"2560 x 1440", "QHD 16:9", 2560, 1440},
    {"3440 x 1440", "Ultrawide 21:9", 3440, 1440}, {"3840 x 2160", "4K UHD", 3840, 2160},         {"Custom", "Any size", 0, 0},
};
const ResolutionPreset& resolution_of(int width, int height);  // the last one when none fits
inline constexpr float kUiScales[] = {0.5f, 0.75f, 1.f, 1.25f, 1.5f, 2.f, 2.5f, 3.f};
inline constexpr float kPixelRatios[] = {1.f, 1.25f, 1.5f, 2.f};

struct DocumentView {
    CanvasTransform transform;
    int frame_width = 1920, frame_height = 1080;
    float ui_scale = 1, pixel_ratio = 1;
    bool fit_pending = true;  // the frame is fitted into the canvas with the next picture
    bool auto_fit = true;     // and again when the canvas changes its size, until somebody pans or zooms
    Names hidden, locked, collapsed;
    Names show_internals;     // instances whose component shows in the hierarchy
    TimelineView timeline;

    float scale() const { return ui_scale * pixel_ratio; }  // device pixels per logical one
};

inline constexpr std::string_view kWorkspaceEntry = "editor/workspace.json";

// What the file has, or the defaults; also chooses what was chosen when nothing is.
DocumentView restore_view(UiDocument& d);
author::Bytes workspace_stamp(const UiDocument& d, const DocumentView& v);
// Everything a save puts into the file, the Timeline's view included (UiDocument::stamps).
UiDocument::Stamps view_stamps(const UiDocument& d, DocumentView& v);

}  // namespace mason::editor::uidoc
