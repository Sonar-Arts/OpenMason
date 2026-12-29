// What the tests of UI documents and their files share: checks, a folder that goes away, and small documents and edits.
#pragma once

#include "omui.hpp"
#include "uidoc/documents.hpp"

#include <chrono>
#include <cstdio>

namespace mason::editor::uidoc::test {

inline int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++mason::editor::uidoc::test::failures;                         \
        }                                                                   \
    } while (0)
// The same, with what it was instead.
#define CHECK_EMPTY(text)                                                                      \
    do {                                                                                       \
        if (const std::string is = (text); !is.empty()) {                                      \
            std::fprintf(stderr, "%s:%d: %s: %s\n", __FILE__, __LINE__, #text, is.c_str());    \
            ++mason::editor::uidoc::test::failures;                                            \
        }                                                                                      \
    } while (0)

struct Folder {
    fs::path path = fs::temp_directory_path() / ("mason-uidoc-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Folder() { fs::create_directories(path); }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
};

inline void put_file(const fs::path& file, const std::string& content) { CHECK(write_file(file, content)); }
inline std::string content_of(const fs::path& file) { return read_file(file).value_or("(no file)"); }
inline void written_long_ago(const fs::path& file) { fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(1)); }
inline author::Archive on_disk(const fs::path& file) { return author::read_omui(content_of(file)).archive; }

inline Command add_node(const std::string& id, const std::string& type = "Label", const std::string& parent = "root") {
    return {"Add " + type, [id, type, parent](Edit& e) {
                e.set_root(insert(e.root(), {parent, "", kLast}, make_node(id, type)));
                e.selection = {id};
            }};
}
inline Command change_node(const std::string& id, Change what) {
    return {"Change", [id, what = std::move(what)](Edit& e) { e.change(id, what); }};
}

// A project and somewhere for what a crash leaves; `now` is an editor at work on it.
struct Editor {
    explicit Editor(const Folder& f, const Game* game = nullptr)
        : project([&f] { return f.path / "project"; }, [game] { return game; }), documents(project, f.path / "recovery") {
        fs::create_directories(f.path / "project");
    }
    ProjectContext project;
    Documents documents;
};

}  // namespace mason::editor::uidoc::test
