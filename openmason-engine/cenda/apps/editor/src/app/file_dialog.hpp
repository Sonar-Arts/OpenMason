// The editor's own dialog for a file to open or a folder to work in: one look on every desktop, and no library for it.
#pragma once

#include "core/files.hpp"

#include <functional>
#include <vector>

namespace mason::editor {

class FileDialog {
public:
    using Chosen = std::function<void(const fs::path&)>;

    // extensions: ".omp" ...; empty = every file.
    void open_file(std::string title, fs::path start, std::vector<std::string> extensions, Chosen chosen);
    void choose_folder(std::string title, fs::path start, Chosen chosen);
    // Once a frame, from the outermost window or the dialog that asked.
    void draw();
    bool is_open() const { return open_; }

private:
    struct Entry {
        std::string name;
        bool folder;
    };
    void ask(std::string title, fs::path start, Chosen chosen);
    void enter(const fs::path& folder);
    void finish(const fs::path& p);

    std::string title_, typed_, selected_, filter_;
    fs::path folder_;
    std::vector<std::string> extensions_;
    std::vector<Entry> entries_;
    std::string error_;
    Chosen chosen_;
    bool folders_only_ = false, open_ = false, appear_ = false;
};

}  // namespace mason::editor
