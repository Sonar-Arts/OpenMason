// The UI workspace: screens and components of a game (.omui), designed on a canvas that shows them as the game does, with their style sheets, scripts,
// graphs, animations and sprites. Its panels are the Java editor's (uiEditor/view, uiPreview/graph), function by function.
#pragma once

#include "app/save_flow.hpp"
#include "app/uidoc/assets_panel.hpp"
#include "app/uidoc/designer_panel.hpp"
#include "app/uidoc/details_panel.hpp"
#include "app/uidoc/diagnostics_panel.hpp"
#include "app/uidoc/dialogs.hpp"
#include "app/uidoc/graph_window.hpp"
#include "app/uidoc/hierarchy_panel.hpp"
#include "app/uidoc/history_panel.hpp"
#include "app/uidoc/palette_panel.hpp"
#include "app/uidoc/script_panel.hpp"
#include "app/uidoc/sprites_panel.hpp"
#include "app/uidoc/styles_panel.hpp"
#include "app/uidoc/timeline_panel.hpp"
#include "app/uidoc/ui_header.hpp"
#include "app/workspaces.hpp"

namespace mason::editor {

class UiWorkspace final : public Workspace {
public:
    static constexpr const char* kId = "ui";
    static constexpr int kLayoutVersion = 1;

    // recovery: the folder for what a crash leaves.
    UiWorkspace(SaveFlow& saving, FileDialog& files, uidoc::StageGame brings, std::function<fs::path()> project, std::function<const uidoc::Game*()> game, fs::path recovery);
    ~UiWorkspace() override;

    uiwork::Shared& shared() { return shared_; }
    uidoc::Documents& open_documents() { return open_; }
    const uiwork::TimelinePanel& timeline() const { return timeline_; }
    uiwork::Dialogs& dialogs() { return dialogs_; }
    uiwork::GraphWindow& graphs() { return graphs_; }

    // --- Commands. Each does nothing when there is nothing for it to do.
    void reveal();  // the workspace, and the designer in it
    void create(std::optional<uidoc::Template> of = {});  // none: the one that was chosen last
    void ask_to_open();
    void ask_to_import();
    void save_active();
    void save_active_as();
    void save_all();  // the row above the panels: what cannot be saved is in the line below the canvas
    void export_active();
    void close_active();
    void open_graphs() { graphs_.open(); }
    void rename_chosen();
    void frame_chosen() { shared_.frame_selection = true; }
    void fit_frame();
    void zoom_actual();
    void toggle_preview();

    // Whether keys do something here: a panel has the focus, and what it is does not change a document whose preview is worked with.
    bool takes_keys(std::string_view category) const;
    bool previewing() const;  // the designer has the focus and a document runs in it

    // --- What is unsaved, with what is typed and not in the document yet
    bool unsaved(const uidoc::UiDocument& d) const { return d.unsaved() || shared_.has_pending(d) || (graphs_.unsaved() && graphs_.document() == &d); }
    bool any_unsaved() const;
    // Puts all of that into the documents. "" when it is there, else why the graphs are not: "graphs of Pause: ...".
    std::string flush();
    // With the project: every document that has a place, and also how clean ones are looked at. A line for each that could not be saved.
    std::vector<std::string> save_with_project();

    // What is typed and what waits in the graphs' window becomes part of the document. False when it refuses the graphs: its message then says what was
    // not done ("Not saved") and why.
    bool complete(uidoc::UiDocument& d, const char* not_done);

    void game_changed() { shared_.game_changed(); }  // or other files of it
    void opened(const uidoc::Documents::Opened& o);  // shows it, and offers what a crash left of it
    fs::path folder() const;  // where dialogs begin: the project's "UI", else the project, else what `home` says

    // --- Given by the editor
    std::function<std::string(const char*)> key_of;  // a command's key, "" for none
    std::function<void()> show;                      // brings the workspace to the front
    std::function<fs::path()> home;                  // where dialogs begin without a project
    std::function<void()> on_files;                  // files of the project were written
    std::function<void()> on_session_change;         // other documents are open, or another one is in front
    std::function<void()> reset_layout;
    struct OwnWindow {
        std::function<bool()> is, can_leave;
        std::function<void()> toggle;
    } own_window;
    std::string key(const char* command) const { return key_of ? key_of(command) : ""; }

    void build_layout(ImGuiID dock_space, ImVec2 size) override;
    std::vector<std::string> panels() const override;
    std::vector<JavaPanel> java_panels() const override;
    void draw_toolbar() override { header_.draw(); }
    void draw_panels(float seconds, bool shown) override;
    bool keeps(const KeyChord& key) const override;
    bool panels_first() const override { return true; }
    void keys_left() override;
    bool open_file(const fs::path& file, std::string* error) override;
    DocumentSet* documents() override { return &open_.set(); }
    void close_documents() override;
    void save_session(ProjectSession& project) override;
    void restore_session(const ProjectSession& project) override;

private:
    void save(const uidoc::UiDocumentPtr& d);
    void close(const std::vector<uidoc::UiDocumentPtr>& which);
    void follow_session();

    SaveFlow& saving_;
    FileDialog& files_;
    uidoc::ProjectContext project_;
    uidoc::Documents open_;
    uiwork::Shared shared_;
    uiwork::UiHeader header_{*this};
    uiwork::PalettePanel palette_{shared_};
    uiwork::AssetsPanel assets_;
    uiwork::HierarchyPanel hierarchy_{shared_};
    uiwork::DesignerPanel designer_;
    uiwork::DetailsPanel details_{shared_};
    uiwork::StylesPanel styles_{shared_};
    uiwork::ScriptPanel script_{shared_};
    uiwork::DiagnosticsPanel diagnostics_{shared_};
    uiwork::HistoryPanel history_{shared_};
    uiwork::SpritesPanel sprites_{shared_};
    uiwork::TimelinePanel timeline_{shared_};
    uiwork::GraphWindow graphs_{shared_};
    uiwork::Dialogs dialogs_;

    bool recovery_offered_ = false;
    std::vector<std::pair<const uidoc::UiDocument*, fs::path>> seen_;  // what was open in the last frame
    const uidoc::UiDocument* seen_active_ = nullptr;
};

}  // namespace mason::editor
