// How the designer shows a document that is edited: the running screen behind the canvas. In design it only shows, and follows every edit; in
// preview it runs against its fixture with its scripts, and leaving that throws it away, so that nothing of it can get into the document.
#pragma once

#include "uidoc/project.hpp"
#include "uidoc/screen.hpp"

namespace mason::editor::uidoc {

// What the active game brings (game_ui.hpp), asked for whenever a screen is made. Unset: nothing.
struct StageGame {
    struct Fixture {
        std::string json, name;  // the name is for messages
    };
    std::function<HostLook()> look = {};
    // The game's own data for a document that declares one of its contracts; none for others.
    std::function<std::optional<Fixture>(const author::Archive& document)> fixture = {};
};

class Stage {
public:
    enum class Mode { design, preview };
    Stage(const UiDocument& document, const ProjectContext& project, StageGame game = {}, Clipboard clipboard = {});
    ~Stage();

    Mode mode() const { return mode_; }
    void set_mode(Mode mode);
    Screen* screen() const { return screen_.get(); }  // null: it cannot be shown
    const std::string& error() const { return error_; }  // why not; the document itself is untouched
    Fixtures* fixtures() const { return screen_ ? screen_->fixtures() : nullptr; }
    const std::vector<std::string>& requests() const { return requests_; }  // what scripts asked for: only listed, the last 30
    const std::vector<ui::Finding>& activation() const { return activation_; }  // what a preview lacks of its host

    void sync();  // with the document
    // Files of the project were written: whatever shows them is made anew.
    void assets_changed();
    // Another game, or none: how things look, its data and assets are others. A preview starts over.
    void game_changed();
    // Once a second paint() looks whether somebody else wrote files this uses; it calls this with them.
    std::function<void(const std::vector<fs::path>&)> on_files_changed;

    // --- Only in the designer ---
    Names forced_states(std::string_view key) const;
    const std::map<std::string, Names, std::less<>>& all_forced_states() const { return forced_; }
    void force_state(const std::string& key, const std::string& state, bool on);
    void clear_forced_states();
    void hide(Names keys);  // these, and no others

    // A preview that an agent drives stands still but for step(): what it sees must not depend on when it looks. Until somebody takes it over, or
    // it is another mode.
    void hold(bool held) { held_ = held; }
    bool held() const { return held_; }

    // --- Frames ---
    void step(double seconds);  // time passes, without painting
    // Paints a frame when anything is new; `target` gives draw() a surface of that size. False: there is nothing to show.
    using Target = std::function<void(int width, int height, const std::function<void(mp_surface&)>& draw)>;
    bool paint(int width, int height, float ui_scale, float pixel_ratio, double seconds, bool force, const Target& target);

private:
    void rebuild(ArchivePtr now);
    void dispose();
    void apply_forced();
    void request(const std::string& what);
    std::shared_ptr<Fixtures> make_fixtures(const author::Archive& a) const;
    void watch_files(double seconds);
    void watch(const fs::path& file, std::vector<fs::path>& changed);

    const UiDocument& doc_;
    const ProjectContext& project_;
    const StageGame game_;
    const Clipboard clipboard_;
    Mode mode_ = Mode::design;
    std::unique_ptr<Screen> screen_;
    std::string error_;
    std::optional<std::uint64_t> built_revision_;
    ArchivePtr built_from_;
    std::vector<std::string> requests_;
    std::vector<ui::Finding> activation_;
    std::map<std::string, Names, std::less<>> forced_;
    Names hidden_;

    struct Painted {
        std::uint64_t revision;
        int width, height;
        float ui_scale, pixel_ratio;
        friend bool operator==(const Painted&, const Painted&) = default;
    };
    std::optional<Painted> painted_;  // none: something else is new
    double since_paint_ = 0, since_watch_ = 0;
    bool held_ = false;
    bool assets_stale_ = false;
    std::map<fs::path, std::string> watched_;
    std::set<fs::path> unresolved_;  // where assets would be that are nowhere
};

// The pointer and keys of a preview: from the screen of the computer to the document. Outside its picture a document only sees the pointer
// while it holds on to it.
struct PreviewInput {
    Screen& screen;
    float x = 0, y = 0, zoom = 1;  // where the picture is

    float to_x(float screen_x) const { return (screen_x - x) / zoom; }
    float to_y(float screen_y) const { return (screen_y - y) / zoom; }
    bool pointer_move(float at_x, float at_y, bool over) const;
    bool pointer_button(float at_x, float at_y, bool over, int button, bool down, int mods) const;
    bool wheel(float at_x, float at_y, bool over, float dx, float dy, int mods) const;
    bool wants_keyboard() const;  // something has the focus, or a modal is open
};
// The key as its label says: `name` is what GLFW calls it in the keyboard's layout, null for keys that print nothing.
int layout_key(int glfw_key, const char* name);

}  // namespace mason::editor::uidoc
