// What the panels of the UI workspace share: the open documents with the screens that show them, what the canvas has switched on, what one panel asks of
// another, and every edit somebody can make. The Java editor's UiEditorContext and UiEditorActions. Panels read from here and change a document only
// through run().
#pragma once

#include "app/ui.hpp"
#include "uidoc/align.hpp"
#include "uidoc/clipboard.hpp"
#include "uidoc/documents.hpp"
#include "uidoc/images.hpp"
#include "uidoc/stage.hpp"
#include "uidoc/view_state.hpp"

#include <functional>
#include <limits>

namespace mason::editor::uiwork {

using namespace uidoc;
using uidoc::Box;  // not the one of a scene (view/scene_space.hpp)
using uidoc::Command;  // not the one with a key (core/keybinds.hpp)

struct Shared {
    Shared(Documents& open, StageGame brings) : documents(open), project(open.project()), game(std::move(brings)) {}

    Documents& documents;
    ProjectContext& project;
    StageGame game;

    // --- The document in front ---
    UiDocument* doc() const { return documents.active().get(); }  // null: none is open
    DocumentView* view();                                         // null too
    DocumentView& view(UiDocument& d);
    Stage* stage();                                               // null without a document
    Stage& stage(UiDocument& d);
    Screen* screen();                                             // null when it cannot be shown
    Element element(std::string_view key);                        // none: not there
    const ui::Node* node(std::string_view key) const;             // of the document; null for one inside a component

    // --- The canvas ---
    bool show_bounds = true, show_flex = true, show_spacing = true, show_rulers = true;
    bool snap_edges = true, snap_grid = false;
    int grid_step = 8;
    bool gpu = true;  // paints on the graphics card, else on the CPU

    // --- What one panel asks of another; whoever does it takes it back ---
    std::string hovered;                 // the element under the mouse in the last frame
    void hover(std::string key) { next_hovered_ = std::move(key); }
    std::string rename;                  // the hierarchy lets somebody rename it
    bool frame_selection = false;        // the designer brings it into view
    std::string jump_sheet;              // the style sheets show this rule
    int jump_rule = -1;
    int jump_line = -1;                  // the script shows this line, from 1
    std::string focus;                   // a panel to bring to the front
    bool save = false;                   // at the end of this frame
    std::string edit_sheet;              // the sprites open this sheet
    std::string timeline;                // the timeline shows this clip: "id" or "id@seconds"
    bool designer_focused = false;       // keys go to the canvas
    bool panel_focused = false;          // to another panel of the workspace
    void note_focus();                   // right after a panel's Begin
    bool keys_claimed = false;           // a panel took this frame's key itself

    // What is typed in a panel and not in the document yet: the script. It counts as unsaved.
    std::function<bool(const UiDocument&)> has_pending = [](const UiDocument&) { return false; };
    std::function<void(UiDocument&)> flush_pending = [](UiDocument&) {};

    // The key of a command of this workspace as menus show it: "ui.copy" -> "Ctrl+C".
    std::function<std::string(std::string_view command)> shortcut = [](std::string_view) { return std::string(); };

    void begin_frame();

    // --- Assets ---
    // Opens an .omt in the Texture Editor; a message when it cannot.
    TextureLinks::Open open_texture;
    void edit_texture(const std::string& ref);                    // behind an image field
    std::string edit_container(const fs::path& container);         // a game's texture: the .omt in it. Why not; "" = it is open
    std::string texture_saved(const fs::path& file);              // there. Why its container is not written anew; "" = it is, or it has none
    void files_changed(const std::vector<fs::path>& files);       // every open document looks at its assets again
    void game_changed();                                          // and is shown anew
    std::uint64_t asset_epoch() const { return asset_epoch_; }    // goes up with it

    // What the game's theme has for a style property that takes a name, -sb-surface or -sb-symbol (GameUi::theme_names).
    std::function<std::vector<std::string>(std::string_view property)> theme_names = [](std::string_view) { return std::vector<std::string>(); };

    // --- What somebody does, a step each ---
    bool run(const Command& command);  // false: refused, or there is no document
    void end_interaction();            // a drag or typing is over
    void undo();
    void redo();
    void select(const std::string& key, bool additive);  // "": nothing
    void select_siblings();
    void select_parent();
    Place insertion_point() const;  // in the chosen element when that holds others, else behind it
    void delete_selection();        // inside a component: its overrides
    void duplicate_selection();
    void copy_selection();
    void cut_selection();
    bool can_paste() const;
    void paste();
    void add(const std::string& type);
    void wrap_selection(const std::string& type);
    static constexpr int kToFront = std::numeric_limits<int>::max(), kToBack = std::numeric_limits<int>::min();
    void reorder_selection(int by);
    void nudge(int dx, int dy);  // those with a position of their own
    void align(Align how);
    bool can_align();
    bool is_absolute(std::string_view key);
    ImVec2 offsets(std::string_view key);  // its left and top, in logical pixels

private:
    struct Shown {
        std::weak_ptr<UiDocument> document;
        std::unique_ptr<Stage> stage;
        std::unique_ptr<DocumentView> view;
    };
    Shown& shown(UiDocument& d);

    std::map<const UiDocument*, Shown> shown_;
    std::string next_hovered_;
    TextureLinks textures_;
    std::uint64_t asset_epoch_ = 0;
    std::optional<author::Archive> copied_;  // when the clipboard of the desktop does not have it
};

// "UI/demo/ui/pause.omui", or the whole path of a file elsewhere.
std::string shown_path(const Shared& s, const fs::path& file);

// A field that loses the keyboard because somebody clicks something else applies in that frame, when the other thing is chosen already. What was typed is
// meant for what its panel showed: the panel shows that until the field is done. Between Begin and End of a panel with such fields.
class FieldHold {
public:
    // Brings the document the panel shows to the front until end(). True: the panel may show what is chosen now; false: what it showed in the last frame.
    bool begin(Shared& s);
    void end(Shared& s);
    void drop() { in_use_ = false; }  // instead of both, when the panel is not seen

private:
    std::weak_ptr<UiDocument> document_;
    UiDocumentPtr front_;
    bool in_use_ = false;
};
std::string date_and_time(std::int64_t milliseconds);  // since 1970, here: "Dec 29, 2026, 2:54 PM"

}  // namespace mason::editor::uiwork
