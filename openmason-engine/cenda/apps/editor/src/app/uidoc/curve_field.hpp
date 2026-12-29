// The easing of a key or of a transition: one with a name, or a curve of its own as four numbers and a picture. Java: CurveField.
#pragma once

#include "document.hpp"

#include <optional>
#include <string>

namespace mason::editor::fields {

struct CurveResult {
    bool changed = false;
    mason::ui::Easing easing = {};
    bool ended = false;  // a drag is over, and with it the step to undo
};
// curve: none when what is chosen differs. The picture stands below the numbers.
CurveResult curve(const std::string& id, std::optional<mason::ui::Easing::Curve> curve, const std::optional<std::array<double, 4>>& bezier, float width);

}  // namespace mason::editor::fields
