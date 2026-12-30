// The scripts somebody kept: ~/.openmason/scripts, shared with the Java editor, and the examples that come with the editor and cannot be changed.
#pragma once

#include "core/files.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace mason::editor::script {

class Library {
public:
    static constexpr std::size_t kMostBytes = 512 * 1024;

    explicit Library(fs::path folder) : folder_(std::move(folder)) {}
    const fs::path& folder() const { return folder_; }

    struct Entry {
        std::string name, language;
        std::int64_t bytes = -1, changed = 0;  // changed: milliseconds since 1970
        bool example = false;
    };
    std::vector<Entry> list() const;  // somebody's own first

    // A name is a plain file name; without an ending it gets ".lua". They throw std::invalid_argument with what to do instead.
    std::string read(const std::string& name) const;  // one's own hides an example of the same name
    void save(const std::string& name, const std::string& source, bool overwrite) const;
    void remove(const std::string& name) const;

    static std::string checked(const std::string& name);
    static std::string language_of(const std::string& name);  // "lua", "json_ops", "python": these are read, but neither run nor saved any more

private:
    [[noreturn]] void unknown(const std::string& name) const;
    fs::path folder_;
};

// Why a script in Python does nothing here.
std::string python_retired(const std::string& name);

}  // namespace mason::editor::script
