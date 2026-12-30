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

    bool busy() const { return !queue_.empty(); }  // something waits to be saved, or for somebody
    void draw();  // its dialogs; once a frame, from the outermost window
    std::function<void(const Savable&)> on_saved;
    // Whoever knows a document better may hold its save back: it cannot be saved, or somebody is being asked something, and `go_on` goes on after a yes.
    enum class Held { no, refused, asked };
    std::function<Held(const Savable& s, std::function<void()> go_on)> hold;
    std::function<void(const std::string& titles)> on_left_out;  // several were to be saved, and these were held back
    // Where "Save As" begins when that is not beside the file it has.
    std::function<std::optional<fs::path>(const Savable& s)> starts_at;

private:
    void go_on();
    void write_as(const fs::path& file);
    // Runs `then` unless the first in the queue is held back; if so, when that is over and it is still the first.
    void unless_held(std::function<void()> then);
    // The same for one of several that are only to be saved: the others do not wait for it. True: it may be written now.
    bool may_write_first();
    bool settle(SaveResult r);  // of the first in the queue. True: on to the next.
    void ask_where();
    void stop();
    void draw_unsaved();
    void draw_trouble();

    FileDialog& dialog_;
    const Contributions& known_;
    std::function<fs::path(std::string_view type)> folder_;
    std::vector<std::shared_ptr<Savable>> queue_;
    std::shared_ptr<Savable> agreed_;  // somebody said yes to saving this one
    std::string left_out_;
    bool several_ = false;
    std::function<void()> then_;
    Leaving leaving_ = Leaving::documents;
    std::string error_, unsaved_title_;
    SaveResult trouble_ = SaveResult::saved;
    bool ask_ = false, ask_trouble_ = false;
};

}  // namespace mason::editor
