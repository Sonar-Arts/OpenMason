// What the tabs of the asset windows are put together from: the Java editor's EditorWidgets and the forms of ThemedWidgets.
#pragma once

#include "app/cards.hpp"
#include "asset/asset_state.hpp"

#include <imgui.h>

#include <optional>
#include <string>

namespace mason::editor::assetui {

// Numbers count while they are typed, as in Java. Dear ImGui only takes them on leaving the field since 1.92.9.
struct NumbersAsTyped {
    NumbersAsTyped() { ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputScalar, true); }
    ~NumbersAsTyped() { ImGui::PopItemFlag(); }
    NumbersAsTyped(const NumbersAsTyped&) = delete;
    NumbersAsTyped& operator=(const NumbersAsTyped&) = delete;
};

// Whether somebody works in a window. A menu of the main window takes the focus while it is open, but what it does ("Undo", "Save") is meant for this
// one all the same; afterwards it has the focus again, unless something else took it.
class InFront {
public:
    explicit operator bool() const { return is_; }
    // In the window, once a frame. True: give it the focus back.
    bool update();
    void reset() { is_ = lent_ = false; }

private:
    bool is_ = false, lent_ = false;
};

// Widths, at the standard font size.
inline constexpr float kNameField = 160, kRemoveButton = 70, kLoopList = 120;

inline void gap(float height) { ImGui::Dummy({0, points(height)}); }
inline void dim(const std::string& text) { ImGui::TextDisabled("%s", text.c_str()); }
inline void line(const std::string& text) { ImGui::TextUnformatted(text.c_str()); }
void tip(const std::string& text);              // on the last item, in one line however long
void group_heading(const std::string& title);   // dim capitals over a line, with room around them
void error_line(const std::string& text);       // set in, in the colour for that

// Each gives the new value when it changed. width 0: ImGui's own.
std::optional<std::string> text_field(const char* label, const std::string& hint, const std::string& now, float width = 0);
std::optional<std::string> text_area(const char* id, const std::string& now);
std::optional<asset::Loop> loop_list(const char* label, asset::Loop now);

// One line about a file in the asset: what it is called, how large it is, and its buttons.
enum class SlotUse { none, pick, clear };
SlotUse file_slot(const char* label, const std::string& name, const std::string& size, const char* when_empty, const std::string& path = {});
SlotUse file_slot(const char* label, const asset::Part& part);

}  // namespace mason::editor::assetui
