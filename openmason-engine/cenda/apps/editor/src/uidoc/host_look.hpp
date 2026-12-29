// What a game lends the documents that run in the editor: its font, and how the things look that it draws itself. The engine's own
// surfaces and symbols are painted by the runtime; which widgets a game has is in widgets.hpp.
#pragma once

#include "geometry.hpp"
#include "uidoc/paint_objects.hpp"

#include <vector>

namespace mason::editor::uidoc {

class Element;

struct HostDrawing {
    enum class Kind { provider, surface, symbol, widget };
    Kind kind;
    const std::string& name;  // of the draw provider, the surface, the symbol; the widget's type
    const Element& element;
    ui::Rect rect;            // in device pixels
    float scale;              // of them to a logical one
    std::uint32_t color = 0, shadow = 0;  // of a symbol, 0xAARRGGBB; shadow 0: none, else of what is drawn 1 px down-right first
    mp_surface& surface;      // with the clip and transform of the element; whatever is changed is put back
    // Of a widget: paints the draw provider its `provider` names, at this point of its own look.
    std::function<void()> draw_provider = {};
};

struct HostLook {
    Typeface typeface = {};                       // null: the tool's
    std::vector<std::string> provider_widgets = {};  // types whose `provider` names a draw provider
    // Paints it; false: the game has nothing of that name. What it throws is reported in the document.
    std::function<bool(const HostDrawing&)> draw = {};
};

}  // namespace mason::editor::uidoc
