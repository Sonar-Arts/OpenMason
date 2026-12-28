// The project hub: what the editor shows while no project is open.
#pragma once

#include "app/file_dialog.hpp"
#include "core/project.hpp"
#include "plugin/contributions.hpp"

namespace mason::editor {

class Hub {
public:
    struct Actions {
        std::function<void(const fs::path& project)> open;
        std::function<void(const std::string& name, const fs::path& folder, const ProjectTemplate& t, const std::string& target)> create;
        std::function<void()> without_project;
    };
    Hub(ProjectList& projects, const Contributions& known, FileDialog& dialog, Actions actions)
        : projects_(projects), known_(known), dialog_(dialog), actions_(std::move(actions)) {}

    void draw();  // into the current window
    void new_project() { ask_new_ = true; }
    void set_error(std::string text) { error_ = std::move(text); }

private:
    void draw_projects();
    void draw_templates();
    void draw_details(const ProjectEntry& e);
    void draw_new_dialog();
    void draw_name_dialogs();
    void ask_new(const ProjectTemplate& t);

    ProjectList& projects_;
    const Contributions& known_;
    FileDialog& dialog_;
    Actions actions_;
    std::string search_, error_, dialog_error_;
    fs::path selected_;
    bool ask_new_ = false, ask_rename_ = false, ask_delete_ = false;
    std::string name_, folder_, template_, target_, picked_folder_;
};

}  // namespace mason::editor
