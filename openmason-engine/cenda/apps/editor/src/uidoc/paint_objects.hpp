// What a painted document refers to (native/ui_host, shared with libmason_paint), and the editor's own font.
#pragma once

#include "ui_host/paint_objects.hpp"
#include "uidoc/texture_files.hpp"

namespace mason::editor::uidoc {

namespace ui = mason::ui;
namespace author = mason::ui::author;

using ui::host::clear, ui::host::paint_problem, ui::host::pixels_of, ui::host::texture_from, ui::host::typeface_from, ui::host::typeface_of;
using ui::host::PaintObject, ui::host::RasterSurface, ui::host::Texture, ui::host::TexturePtr, ui::host::Typeface;

Typeface tool_typeface();  // the editor's own, for text when no game brings a font

}  // namespace mason::editor::uidoc
