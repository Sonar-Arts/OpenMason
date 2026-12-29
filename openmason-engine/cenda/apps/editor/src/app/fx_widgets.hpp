// What the panels of the Particles workspace are put together from: the Java editor's ParticleEditorWidgets. Each tells the new value.
#pragma once

#include "app/cards.hpp"
#include "fx/player.hpp"

#include <imgui.h>

#include <algorithm>
#include <optional>
#include <string>

namespace mason::editor::fx_ui {

inline constexpr ImVec4 kRefused{0.95f, 0.45f, 0.4f, 1}, kNote{0.95f, 0.8f, 0.4f, 1}, kShared{1, 0.75f, 0.3f, 1}, kWorks{0.45f, 0.85f, 0.5f, 1};

inline bool header(const char* label, bool open) { return ImGui::CollapsingHeader(label, open ? ImGuiTreeNodeFlags_DefaultOpen : 0); }
inline void tip(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

inline std::optional<float> drag(const char* label, float v, float speed, float low, float high) {
    return ImGui::DragFloat(label, &v, speed, low, high) ? std::optional(std::clamp(v, low, high)) : std::nullopt;
}
inline std::optional<float> slider(const char* label, float v, float low, float high) {
    return ImGui::SliderFloat(label, &v, low, high) ? std::optional(std::clamp(v, low, high)) : std::nullopt;
}
// Two numbers, the first never above the second: the one that is dragged takes the other along.
inline std::optional<fx::omfx::Range> range(const char* label, const fx::omfx::Range& r, float speed, float low, float high) {
    float v[]{r.min, r.max};
    if (!ImGui::DragFloat2(label, v, speed, low, high)) return std::nullopt;
    float a = std::clamp(v[0], low, high), b = std::clamp(v[1], low, high);
    if (a != r.min && a > b) b = a;
    if (b != r.max && b < a) a = b;
    return fx::omfx::Range{a, b};
}
inline std::optional<std::uint32_t> color(const char* label, std::uint32_t rgba) {
    auto c = fx::unpack_color(rgba);
    return ImGui::ColorEdit4(label, c.data(), ImGuiColorEditFlags_AlphaBar) ? std::optional(fx::pack_color(c)) : std::nullopt;
}

// One of an enumeration, by its name with spaces.
template <typename E>
std::optional<E> choice(const char* label, E now) {
    const auto names = fx::names_of<E>();
    int i = static_cast<int>(now);
    const auto name = [](void* all, int at) {
        static std::string shown;
        shown = fx::pretty((*static_cast<decltype(names)*>(all))[static_cast<std::size_t>(at)]);
        return shown.c_str();
    };
    return ImGui::Combo(label, &i, name, const_cast<void*>(static_cast<const void*>(&names)), static_cast<int>(names.size())) ? std::optional(static_cast<E>(i))
                                                                                                                              : std::nullopt;
}

std::string size_text(std::int64_t bytes);  // "12 KB", "1.5 MB"

}  // namespace mason::editor::fx_ui
