// Aligning and distributing elements with a position of their own; the others are placed by their container. One alone aligns to its
// parent, several to the box around them.
#pragma once

#include "uidoc/box.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mason::editor::uidoc {

enum class Align { left, center_x, right, top, center_y, bottom, distribute_x, distribute_y };

struct AlignItem {
    std::string key;
    Box box;                  // in device pixels
    float left = 0, top = 0;  // its style, logical
};
struct Placement {
    std::string key;
    float left = 0, top = 0;
    friend bool operator==(const Placement&, const Placement&) = default;
};
// Where those that move go. `scale`: device pixels a logical one. Distributing takes three; the outermost two stay.
std::vector<Placement> aligned(Align how, const std::vector<AlignItem>& items, const std::optional<Box>& parent, float scale);

}  // namespace mason::editor::uidoc
