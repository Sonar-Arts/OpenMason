// Saving, with all there may be to ask: where to, what to do with a file that changed meanwhile, and what becomes of unsaved
// work before a tab, a project or the editor closes. One thing at a time; whatever is cancelled leaves everything open.
#pragma once

#include "app/file_dialog.hpp"
#include "core/document.hpp"
#include "core/project.hpp"
#include "plugin/contributions.hpp"

namespace mason::editor {

class SaveFlow {
public:
    // folder: where a first "Save As" of a file type begins.
    SaveFlow(FileDialog& dialog, const Contributions& known, std::function<fs::path(std::string_view type)> folder)
        : dialog_(dialog), known_(known), folder_(std::move(folder)) {}

    void save(std::vector<std::shared_ptr<Savable>> what);
    void save_as(std::shared_ptr<Savable> what);
    // What closes: documents alone, or the project and all there is, for the hub or for something else.
    enum class Leaving { documents, project, for_the_hub };
    // Runs `then` at once when none of them is unsaved, else after somebody chose to save them or to let them go.
    void before_closing(const std::vector<std::shared_ptr<Savable>>& what, std::function<void()> then, Leaving leaving = Leaving::documents);

    void draw();  // its dialogs; once a frame, from the outermost window
    std::function<void(const Savable&)> on_saved;

private:
    void go_on();
    bool settle(SaveResult r);  // of the first in the queue. True: on to the next.
    void ask_where();
    void stop();
    void draw_unsaved();
    void draw_trouble();

    FileDialog& dialog_;
    const Contributions& known_;
    std::function<fs::path(std::string_view type)> folder_;
    std::vector<std::shared_ptr<Savable>> queue_;
    std::function<void()> then_;
    Leaving leaving_ = Leaving::documents;
    std::string error_, unsaved_title_;
    SaveResult trouble_ = SaveResult::saved;
    bool ask_ = false, ask_trouble_ = false;
};

}  // namespace mason::editor
