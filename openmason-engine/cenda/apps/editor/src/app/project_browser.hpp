// The project browser: the files of the open project and of the game it is made for, as a grid of pictures, a list or a
// compact list. A click opens a file with whatever is registered for its type. There is one, and any workspace may show it in
// a panel of its own.
#pragma once

#include "app/thumbnails.hpp"
#include "core/preferences.hpp"
#include "core/project.hpp"

#include <imgui.h>

namespace mason::editor {

class ProjectBrowser {
public:
    struct Actions {
        std::function<void(const Asset&)> open;
        std::function<bool(std::string_view type)> opens;          // something is registered for it
        std::function<bool(const fs::path&)> is_open;              // in some workspace, as a document
        std::function<void(const fs::path&)> deleted;
        std::function<void()> new_model;
    };
    ProjectBrowser(const Contributions& known, const GameTargets& targets, const ProjectSession& session, Preferences& preferences, Actions actions);

    void draw();          // into the current window
    void draw_dialogs();  // once a frame, from the outermost window
    void refresh() { project_.reset(), game_.reset(); }  // reads the folders again
    Thumbnails& thumbnails() { return thumbnails_; }

    enum class View { grid, list, compact };
    View view() const { return view_; }
    void set_view(View v);

    // The files as they are listed, project first.
    const std::vector<Asset>& project();
    const std::vector<Asset>& game();

private:
    void draw_toolbar();
    void draw_assets(const char* id, const std::vector<Asset>& assets, const char* none);
    void draw_grid(const std::vector<const Asset*>& assets);
    void draw_list(const std::vector<const Asset*>& assets);
    void draw_compact(const std::vector<const Asset*>& assets);
    void draw_picture(const Asset& a, ImVec2 at, float size);
    void item(const Asset& a, bool pressed);  // what the last widget does, being this file

    const Contributions& known_;
    const GameTargets& targets_;
    const ProjectSession& session_;
    Preferences& preferences_;
    Actions actions_;
    Thumbnails thumbnails_;
    std::optional<std::vector<Asset>> project_, game_;
    View view_ = View::grid;
    AssetOrder order_ = AssetOrder::name;
    bool descending_ = false, ask_delete_ = false;
    std::string search_, error_;
    fs::path selected_;
    std::optional<Asset> doomed_, opened_;
};

// Dragging a file out of the browser, for whatever it is dropped on.
struct DraggedAsset {
    std::string type;
    fs::path path;
};
// Inside BeginDragDropTarget: the file that was just dropped, if `takes` its type.
std::optional<DraggedAsset> accept_asset(const std::function<bool(std::string_view type)>& takes);

}  // namespace mason::editor
