// The open project as UI documents see it: where they and the assets they share lie ("UI/<namespace>/<path><extension>"), what
// those are, and where an asset is looked for (the project first, then what the game ships).
#pragma once

#include "contracts.hpp"
#include "uidoc/texture_files.hpp"
#include "uidoc/ui_document.hpp"

#include <chrono>

namespace mason::editor::uidoc {

// What the active game means for documents and their assets. All of it empty: there is no game.
struct Game {
    std::string name;                          // "": there is no game
    author::Sources packaged;                  // the assets it ships
    Containers textures;                       // its own texture files
    std::shared_ptr<const author::Host> host;  // what it offers its documents; null: it runs none
    std::string content;                       // the folder of its resources with its UI documents; "": it ships none
    std::string name_space = "custom";         // of new ids
    fs::path resources;                        // the folder of its resources that may be written to; empty: there is none
};

inline constexpr std::string_view kUiFolder = "UI";

class ProjectContext {
public:
    struct Entry {
        enum class Kind { screen, component, exported, stylesheet, script, other };
        fs::path path;
        std::string relative;
        Kind kind = Kind::other;
        std::string document_id = {}, display_name = {};
        std::string label() const;  // the display name, else the file's
    };

    // `root` is the project's folder, "" without one; `game` null for none.
    explicit ProjectContext(std::function<fs::path()> root, std::function<const Game*()> game = nullptr)
        : root_(std::move(root)), game_(std::move(game)) {}

    fs::path root() const;  // empty: no project
    const Game& game() const;
    std::optional<author::ProjectFolder> folder() const;
    std::optional<author::Project> project() const;
    author::Sources sources() const;
    fs::path ui_folder() const;  // empty: no project
    // Where a document with that id is found without a hint. Empty: no project.
    fs::path convention_path(const std::string& document_id) const;
    // As the project stores it, with slashes; "" outside of it.
    std::string relative(const fs::path& file) const;

    // Its UI files by kind and name. They are looked for again when `force` or after three seconds.
    const std::vector<Entry>& entries(bool force = false);
    std::vector<Entry> components();
    ArchivePtr read(const Entry& e) { return read_cached(e.path); }  // null: not readable

    // How a table lists a file of the project. Throws std::runtime_error when it cannot be read.
    author::Dependency shared_row(const std::string& id, ui::DependencyKind kind, const fs::path& file) const;
    // Of a component of the project; none when it has no such one. Throws when that is not readable.
    std::optional<author::Dependency> component_row(const std::string& document_id);
    ArchivePtr component_archive(const std::string& document_id);  // null: none, or not readable
    // All rows a document needs to use a component of the project: its own first. Empty when there is no such component.
    std::vector<author::Dependency> component_rows(const std::string& document_id);

private:
    std::vector<Entry> scan(const fs::path& root);
    ArchivePtr read_cached(const fs::path& file);

    struct Read {
        fs::file_time_type written;
        ArchivePtr archive;
    };
    std::function<fs::path()> root_;
    std::function<const Game*()> game_;
    std::map<fs::path, Read> read_;
    std::vector<Entry> entries_;
    fs::path scanned_;
    std::chrono::steady_clock::time_point scanned_at_;
};

// "UI/<ns>/ui/themes/stone.uss.json" is "<ns>:ui/themes/stone". "" for a file that lies elsewhere or is no asset.
std::string convention_id(const fs::path& ui_folder, const fs::path& file, const author::AssetNames& names);

// The rows a document needs to use a component: that component's own, which requires all it needs, then theirs. Everything a
// component nested in it uses is resolved through the document that uses it, so its table has to list that, too.
using RowOf = std::function<std::optional<author::Dependency>(const std::string& component)>;  // with the hash of now; none: not in the project
using ArchiveOf = std::function<ArchivePtr(const std::string& component)>;
std::vector<author::Dependency> component_rows(const std::string& component, const RowOf& row_of, const ArchiveOf& archive_of);

}  // namespace mason::editor::uidoc
