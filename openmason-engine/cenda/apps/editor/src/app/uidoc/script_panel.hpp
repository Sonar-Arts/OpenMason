// The Lua modules of the document: one is typed here with line numbers, what the checker finds and completion, and gets into the document with
// "Apply" (or when the field is left), as one step; the running preview takes it over at once. A shared module is only shown. Java: ScriptPanel.
#pragma once

#include "app/uidoc/shared.hpp"
#include "uidoc/lua_help.hpp"

namespace mason::editor::uiwork {

class ScriptPanel {
public:
    static constexpr const char* kTitle = "Script###uiScript";
    explicit ScriptPanel(Shared& shared) : s_(shared) {}
    void draw();
    // What is typed and not applied yet (Shared::has_pending).
    bool has_unapplied(const UiDocument& d) const { return edited_ && loaded_.lock().get() == &d; }
    // As a step, before a save or a close. Text that a newer version of the module stands against stays here: somebody has to decide.
    void flush(UiDocument& d);

private:
    void toolbar(UiDocument& d);
    void pick_module(UiDocument& d, const std::string& id);
    void conflict_banner(UiDocument& d);
    void editor(UiDocument& d);
    void lines_and_marks(const std::vector<ScriptDiagnostic>& all, float gutter, float height) const;
    void complete(bool active, float x, float caret_y);

    void load_module(UiDocument& d);
    void apply();
    void apply_pending();
    void apply_to(UiDocument* d);  // and forget that something was typed
    bool conflicted(const UiDocument* d) const;
    void check();
    void write_stubs(const UiDocument& d);
    void jump_to(int line);
    static int edited(ImGuiInputTextCallbackData* data);

    Shared& s_;
    std::string text_, new_module_, status_;
    std::weak_ptr<UiDocument> loaded_;
    std::string module_;                      // "": none
    std::optional<std::string> loaded_text_;  // the module in the document when it was read; none: there was none
    bool read_only_ = false, edited_ = false;
    double check_in_ = -1;  // seconds; negative: nothing to check
    std::vector<ScriptDiagnostic> found_;

    std::string before_caret_;
    Completion completion_;
    // For the next frame of the field, which owns its text while somebody types.
    std::string insert_;
    int insert_over_ = 0;  // bytes before the caret it replaces
    int caret_ = -1;
    bool take_focus_ = false;
    float scroll_to_ = -1;
};

}  // namespace mason::editor::uiwork
