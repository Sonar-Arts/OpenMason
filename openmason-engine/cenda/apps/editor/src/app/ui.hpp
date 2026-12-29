// Dear ImGui for the editor: set-up, a frame, the theme, and the few widgets every panel shares.
//
// Text that ImGui draws is ASCII only: the font has no dashes, ellipses or arrows beyond it.
#pragma once

#include "core/keybinds.hpp"
#include "core/theme.hpp"

#include <imgui.h>

struct GLFWwindow;

namespace mason::editor {

class Ui {
public:
    // window null: no backends, for tests that only look at the layout. ini: where window places are kept, "" = nowhere.
    Ui(GLFWwindow* window, const fs::path& ini);
    ~Ui();
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    void begin_frame();
    void end_frame();  // draws it, and the panels outside the main window

private:
    GLFWwindow* window_;
    std::string ini_;
};

// Whether everything is as large as the display asks for, or always the same size.
void follow_display_scale(bool follow);
void apply_theme(const Theme& theme, Density density);

// A picture that is compiled in, as a texture to draw smaller. 0 when it cannot be read.
unsigned load_icon(std::string_view name);
ImFont* medium_font();  // a little heavier than the standard one
ImFont* bold_font();

enum class Tone { error, warning, success, danger };
ImVec4 tone(Tone t);  // of the theme in use

void section(const char* title);
void toned_text(Tone t, const std::string& text);
void hint(const std::string& text);         // dim, wrapped
void help(const std::string& text);         // a tooltip on the last item
bool primary_button(const char* label, ImVec2 size = {});
bool danger_button(const char* label, ImVec2 size = {});
bool success_button(const char* label, ImVec2 size = {});
bool filled_button(const char* label, ImVec2 size, ImVec4 rest, ImVec4 hovered, ImVec4 held);  // letters that can be read on it
// A modal in the middle of the window it belongs to, at least as wide (at the standard size) and as large as its content. Between
// begin (true) and end the content.
bool begin_dialog(const char* title, float width);
void end_dialog();
// Enter and Escape as the buttons of the dialog on top. Enter is not taken from a text field that is typed into, unless
// while_typing, nor from whatever opened the dialog.
bool dialog_confirmed(bool while_typing = false);
bool dialog_cancelled();

// The row of buttons that ends a dialog, below a line: what it is for on the left, "Cancel" last. All of one size, wider only for a long label.
class DialogButtons {
public:
    enum class Enter { off, on, while_typing };  // whether it presses the button too

    DialogButtons();
    bool primary(const char* label, bool enabled = true, Enter enter = Enter::on);
    bool danger(const char* label, bool enabled = true, Enter enter = Enter::on);  // it takes something away
    bool plain(const char* label);
    bool cancel(const char* label = "Cancel");  // Escape too
    bool close();                               // the only one: Enter and Escape too

private:
    ImVec2 next(const char* label);
    bool first_ = true;
};

// ImGui selects a tab on a right click. Around a tab bar whose tabs have menus: begin before it, menu after each tab, end
// after it.
class RightClickGuard {
public:
    RightClickGuard();
    ~RightClickGuard();
    void menu(const char* popup) const;

private:
    bool clicked_, released_, hidden_;
};

// A command key pressed in this frame, unless somebody is typing.
KeyChord pressed_key();

}  // namespace mason::editor
