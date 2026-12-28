// A file somebody edits: where it lies, and what was in it when it was last read or written here. A save compares, so that
// it never throws away what another program wrote meanwhile (the Java editor, an agent, git).
#pragma once

#include "core/files.hpp"

#include <cstdint>

namespace mason::editor {

enum class SaveResult {
    saved,
    changed,  // the file is not what was read, or gone: somebody has to decide
    nowhere,  // it has no file yet
    failed
};

class DiskFile {
public:
    const fs::path& path() const { return path_; }
    // Reads it and remembers it. Nothing, and the old file stays, when it cannot be read.
    std::optional<std::string> open(const fs::path& file);
    // `over`: whatever is there now.
    SaveResult write(std::string_view content, bool over, std::string* error);
    // Writes there, over what is there, and belongs there from then on.
    SaveResult write_to(const fs::path& file, std::string_view content, std::string* error);
    bool changed() const;
    void forget() { *this = {}; }

private:
    struct Print {
        std::uint64_t size = 0, hash = 0;
        friend bool operator==(const Print&, const Print&) = default;
    };
    static Print print_of(std::string_view content);

    fs::path path_;
    Print seen_;
};

}  // namespace mason::editor
