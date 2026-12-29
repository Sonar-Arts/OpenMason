// A document painted once, on the CPU: thumbnails, captures, tests.
#pragma once

#include "uidoc/screen.hpp"

namespace mason::editor::uidoc {

inline constexpr std::uint32_t kBackdrop = 0xFF1B1D21;  // behind every document in the editor

// A frame of a screen that is there: laid out at that size and painted.
cenda::omformat::RgbaImage picture_of(Screen& screen, const ui::Metrics& frame, std::uint32_t backdrop = kBackdrop);
cenda::omformat::RgbaImage picture_of(ArchivePtr document, ScreenOptions options, const ui::Metrics& frame);
// Of an .omui in the project browser: 1280 x 720 at half its size. Any thread. Throws when it cannot be shown.
cenda::omformat::RgbaImage thumbnail_of(std::string_view omui, ScreenOptions options);

}  // namespace mason::editor::uidoc
