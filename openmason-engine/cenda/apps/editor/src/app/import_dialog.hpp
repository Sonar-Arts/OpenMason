// File > Import Model: file choice, native conversion options, progress, and what came in once it is open. The Java editor's dialogs.
#pragma once

#include "app/file_dialog.hpp"
#include "model/model_import.hpp"

#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace mason::editor {

class ImportDialog {
public:
    ImportDialog(FileDialog& files, std::function<fs::path()> project);
    ~ImportDialog();

    void start(fs::path folder);
    void draw();
    // Opens it. False with the reason.
    std::function<bool(const Imported&, const fs::path& source, std::string* error)> on_done;
    std::function<void(const std::string&)> say;

private:
    enum class Phase { closed, file, options, importing, summary };
    struct Pending {
        std::optional<Imported> model;
        std::string error;
        bool done = false;
    };

    void start_import();
    bool take_finished();
    void draw_options();
    void draw_importing();
    void draw_summary();
    void finish();
    void close();
    void wait();

    FileDialog& files_;
    std::function<fs::path()> project_;
    Phase phase_ = Phase::closed;
    bool popup_pending_ = false;
    fs::path source_;
    ImportOptions options_{};
    std::optional<Imported> imported_;
    std::vector<fs::path> saved_clips_;
    std::string error_;
    double began_ = 0;

    std::jthread worker_;
    std::mutex pending_mutex_;
    Pending pending_;
};

}  // namespace mason::editor
