// The windows for a game's asset containers (OpenMason #211): one "SBO Editor" and one "Export SBO" for each container a plugin describes, as in the
// Java editor. They float over the workspaces; what is open in an editor is a document like any other (undo, save, questions before closing).
#pragma once

#include "app/asset/form_ui.hpp"
#include "app/save_flow.hpp"
#include "app/workspaces.hpp"
#include "asset/asset_export.hpp"
#include "fx/fx_catalog.hpp"

namespace mason::editor {

class AssetEditors {
public:
    // What they need of the rest of the editor.
    struct Around {
        std::function<fs::path()> project;                       // its folder; "" = none
        std::function<fs::path()> folder;                        // where dialogs begin that have no better place
        std::function<void(const std::string&)> say;             // the status line
        std::function<void(const std::string& omo, const std::string& name)> open_model;  // a copy, in the Model workspace
        // The clip that is open in the Animation workspace, and opening one there.
        struct Clip {
            std::string bytes, name;
        };
        std::function<std::optional<Clip>()> clip;
        std::function<bool(const std::string& bytes, const std::string& name, const fs::path& model, std::string* error)> open_clip;
        // What an export is of: saved first when it has to be. "" = there is none, or somebody is being asked where to save it.
        std::function<std::string()> model_file, texture_file;
        std::function<std::string()> model_name;  // of the open model itself, not of its file
        std::function<bool()> has_model;                         // something that can be exported
        std::function<void()> on_file;                           // one was written that is no document
    };
    AssetEditors(const Contributions& known, const GameTargets& targets, SaveFlow& saving, FileDialog& dialog, Around around);
    ~AssetEditors();

    void start();  // once the plugins are there: the scripts, a window for each container
    void game_changed();

    bool opens(std::string_view file_type) const;
    bool open(const fs::path& file, std::string* error);  // asks first when what is open there is unsaved
    void ask_for_file(std::string_view file_type);        // "SBO Editor..."
    void show_export(std::string_view file_type, bool model);

    void draw();  // after the workspaces
    // The document of the window that has the focus; null: none has it. Undo and Save go there then.
    Document* in_use() const;
    bool in_front() const;  // one of the windows has the focus, whatever is open there
    std::vector<std::shared_ptr<Savable>> documents() const;
    void close_documents();
    // SaveFlow asks before it writes one of these: true when it cannot be saved, which its window then shows, or when somebody is asked about
    // a number that is taken. go_on: after a yes.
    SaveFlow::Held hold(const Savable& s, std::function<void()> go_on);
    std::optional<fs::path> starts_at(const Savable& s) const;  // where "Save As" begins
    void saved(const Savable& s);

    // For tests and pictures.
    asset::AssetDocument* document(std::string_view file_type) const;
    void show_tab(std::string_view file_type, std::string_view title);  // of the export while that is there, else of the editor
    asset::AssetExport* exporting(std::string_view file_type) const;  // null: that window is shut
    asset::ObjectIndex& objects();

    // For agents.
    asset::Forms* forms();  // null: the scripts of the plugins do not run
    std::shared_ptr<asset::AssetDocument> open_document(std::string_view file_type) const;
    bool replace(const fs::path& file, std::string* error);  // open(), without a question: somebody gave leave to lose what is there
    void show(std::string_view file_type);
    void files_changed();  // some of the game's were written

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mason::editor
