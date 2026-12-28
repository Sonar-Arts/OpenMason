// Themes as data: colours and sizes by their Dear ImGui names, and the four status colours. No ImGui here; the app applies
// them (app/style.hpp).
#pragma once

#include "core/value.hpp"

#include <array>
#include <map>

namespace mason::editor {

struct Theme {
    std::string id;
    std::string name;
    std::string description;
    std::map<std::string, std::array<float, 4>> colors;  // "WindowBg" -> RGBA
    std::map<std::string, std::vector<float>> sizes;     // "WindowRounding" -> 1 number, "FramePadding" -> 2
    std::map<std::string, std::array<float, 3>> status;  // "error", "warning", "success", "danger"

    // Throws std::invalid_argument that says what is wrong.
    static Theme from_json(const Value& json);
};

enum class Density { compact, normal, comfortable, spacious };
struct DensityInfo {
    std::string_view id, name, description;
    float scale;
};
inline constexpr DensityInfo kDensities[] = {
    {"compact", "Compact", "Smaller controls for power users", 0.8f},
    {"normal", "Normal", "Standard interface density", 1.0f},
    {"comfortable", "Comfortable", "Larger controls for better readability", 1.2f},
    {"spacious", "Spacious", "Maximum spacing for large screens", 1.5f},
};
Density density_from(std::string_view id);

}  // namespace mason::editor
