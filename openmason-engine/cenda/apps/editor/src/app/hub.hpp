// The project hub: what the editor shows while no project is open. A sidebar, the templates and projects there are, and a panel
// about the one that is chosen, which slides in over them from the right.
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
        std::function<void(const fs::path& folder)> change_folder;  // where projects are looked for and made
        std::function<void()> preferences;
    };
    Hub(ProjectList& projects, const Contributions& known, FileDialog& dialog, Actions actions)
        : projects_(projects), known_(known), dialog_(dialog), actions_(std::move(actions)) {}
    ~Hub();
    Hub(const Hub&) = delete;
    Hub& operator=(const Hub&) = delete;

    void draw();  // into the current window
    void appear();  // it is shown again: nothing is chosen
    void new_project();  // the panel for one, ready to type its name
    void set_error(std::string text) { error_ = std::move(text); }

private:
    enum class Page { home, learn };
    enum class About { nothing, new_project, a_template, a_project };  // what the panel shows

    void draw_sidebar();
    void draw_home();
    void draw_templates();
    void draw_projects();
    void draw_learn();
    void draw_panel();
    void draw_new_form(const ProjectTemplate& t);
    void draw_template(const ProjectTemplate& t);
    void draw_project(const ProjectEntry& e);
    void draw_project_menu();
    void draw_name_dialogs();
    void draw_logo(float size);
    void show(About what);  // opens the panel, or closes it with About::nothing
    void show_template(const ProjectTemplate& t);
    void ask_rename(const ProjectEntry& e);
    void ask_delete(const ProjectEntry& e);
    const ProjectEntry* chosen_project();  // null once it is gone
    std::string age(const ProjectEntry& e, AgeStyle style) const;

    ProjectList& projects_;
    const Contributions& known_;
    FileDialog& dialog_;
    Actions actions_;
    Page page_ = Page::home;
    // The panel keeps what it shows while it slides out.
    About about_ = About::nothing;
    bool panel_open_ = false;
    std::string template_;  // by id
    fs::path project_;
    bool as_list_ = true;
    std::string search_, error_, dialog_error_, now_;
    bool ask_menu_ = false, ask_rename_ = false, ask_delete_ = false, focus_name_ = false;
    // Of the form for a new project; new_name_ of the dialog that renames one.
    std::string name_, folder_, target_, picked_folder_, new_name_;
    bool subfolder_ = true;
    unsigned logo_ = 0;  // 0 too when it cannot be read
    bool logo_tried_ = false;
};

}  // namespace mason::editor
