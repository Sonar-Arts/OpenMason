// Preferences, as in the Java editor: pages at the left, and what is changed on them counts once OK or Apply is pressed. Only keys
// change at once; Cancel, the cross and Escape take those back too.
#pragma once

#include "app/file_dialog.hpp"
#include "app/schema_editor.hpp"
#include "app/workspaces.hpp"
#include "plugin/host.hpp"

namespace mason::editor {

class PreferencesWindow {
public:
    struct Editor {
        Preferences& preferences;
        const Contributions& known;
        PluginHost& plugins;
        const GameTargets& targets;
        const Registry<WorkspaceInfo>& workspaces;
        Keybinds& keys;
        FileDialog& dialog;
        fs::path standard_projects;             // where projects are when nobody chose a folder
        std::vector<fs::path> plugin_folders;
        std::function<void()> look_changed;     // theme or density
        std::function<void()> general_changed;  // everything else of the editor's own
    };
    // A page that another part of the editor brings. read: the window opens; apply: OK or Apply.
    class OwnPage {
    public:
        virtual ~OwnPage() = default;
        virtual std::string id() const = 0;
        virtual std::string title() const = 0;
        virtual int order() const = 0;
        virtual void read() = 0;
        virtual void draw() = 0;
        virtual void apply() = 0;
    };

    explicit PreferencesWindow(Editor editor);
    void add(OwnPage* page) { own_pages_.push_back(page); }  // which has to stay
    // Below a page: true when its values are to be those of the beginning.
    static bool reset_button(const char* tip = nullptr);

    void open(std::string page = {});
    void draw();
    bool in_front() const { return open_ && in_front_; }  // then its keys are no workspace's

private:
    struct Page {
        std::string id, title;
        int order;
        std::function<void()> draw;
    };
    // What the pages show until it is applied.
    struct Values {
        float orbit = 3, pan = 1, vertex_size = 5;
        int snap = 0, gizmo = 0;  // places in their lists
        float grid_opacity = 0.5f, net_opacity = 0.5f, turn_speed = 0.5f;
        bool skip_transparent = true;
        std::string folder;
        int theme = 0, density = 0;
        bool display_scale = false, vsync = true;
    };

    std::vector<Page> pages();
    void read();
    void apply();
    void cancel();
    void close();
    bool draw_title();  // false once the cross was pressed
    void draw_content();
    void draw_buttons();

    void model_editor();
    void texture_editor();
    void folders();
    void keybinds();
    void common();
    void plugins();
    void contributed(const PreferencePage& page);
    void draw_place(const GameTarget& target);

    void draw_key(const Command& command);
    void draw_capture();
    void draw_conflict();
    std::map<std::string, std::string> own_keys() const;  // as the preferences have them
    std::string adds(std::string_view owner) const;       // "2 commands, 3 file types"
    const GameTarget* target_of(const PreferencePage& page, std::string_view key) const;

    Editor e_;
    std::vector<OwnPage*> own_pages_;
    bool open_ = false, appearing_ = false, placed_ = false, in_front_ = false;
    bool escape_taken_ = false;  // by something in it, when the last frame ended
    std::string page_ = "model_editor";
    Values values_;
    std::map<std::string, std::string> keys_before_;  // since it was opened or applied
    std::map<std::string, Value> drafts_;             // of the plugins' pages
    std::map<std::string, std::string> refused_;      // why a page of theirs was not applied

    std::string search_;  // among the keybinds
    bool dragging_ = false;
    ImVec2 grab_{}, at_{};

    struct Capture {
        std::string command, title, status;
        KeyChord key;
        int frame = 0;  // it was pressed in
    };
    std::optional<Capture> capture_;
    struct Conflict {
        std::string command, text;
        KeyChord key;
    };
    std::optional<Conflict> conflict_;
};

}  // namespace mason::editor
