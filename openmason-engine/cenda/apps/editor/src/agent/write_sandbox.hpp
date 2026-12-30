// Where agents may write: the open project's folder, the game's resources and ~/.openmason/exports, and nowhere else. A path is absolute,
// "project:a/b.omo", "target:..", "exports:..", or a bare name, which goes where files of its kind go.
#pragma once

#include "agent/tool.hpp"
#include "core/files.hpp"

#include <array>

namespace mason::editor::agent {

enum class WriteRoot { project, target, exports };
inline constexpr std::array kWriteRoots{WriteRoot::project, WriteRoot::target, WriteRoot::exports};
std::string_view name_of(WriteRoot root);  // "project"
// By its name or an older one ("game", "game_resources"), in any case.
std::optional<WriteRoot> write_root(std::string_view name);

// A kind of file that can be written, with where a bare name goes.
struct WriteKind {
    std::string id, extension;  // "omo", ".omo"
    WriteRoot root = WriteRoot::project;
    std::string folder;         // in the root; in the game's: a key of its folders ("sbo.block"), or a folder when there is a '/' in it
    std::string fallback;       // a name for something without one
};
// Open Mason's own, in the order they are listed.
const std::vector<WriteKind>& core_write_kinds();
const WriteKind& core_write_kind(std::string_view id);  // throws std::logic_error

struct WriteTarget {
    WriteKind kind;
    fs::path path;  // whole, links resolved
    WriteRoot root = WriteRoot::project;
    bool exists = false;
    bool asks = false;  // the root wants every write confirmed
};

// The game the editor works for, as far as writing goes.
struct WriteGame {
    std::string id, name, name_space;
    std::vector<std::pair<std::string, std::string>> folders;
    fs::path tree;  // that may be written to; empty: none
    bool confirm = true;
};

class WriteSandbox {
public:
    // Asked anew for every path; on the thread of the caller, so what they read has to go through MainThread.
    struct Places {
        std::function<fs::path()> project;  // empty: none
        std::function<std::optional<WriteGame>()> game;
        std::function<fs::path()> exports;
    };
    explicit WriteSandbox(Places places) : places_(std::move(places)) {}

    // These throw Refusal.
    WriteTarget resolve(const WriteKind& kind, std::string_view spelled) const;
    WriteTarget check(const WriteKind& kind, const fs::path& absolute) const;
    // A file that is there, to read: no rule about its ending.
    fs::path existing(std::string_view spelled) const;

    std::optional<fs::path> path(WriteRoot root) const;
    std::vector<std::pair<WriteRoot, fs::path>> present() const;
    std::string described() const;  // "project: /a, exports: /b"
    std::optional<WriteGame> game() const { return places_.game ? places_.game() : std::nullopt; }
    WriteRoot root_of(const WriteKind& kind) const;   // the project's for a kind of the game's when that has no tree
    std::string folder_of(const WriteKind& kind) const;

    static fs::path canonical(const fs::path& p);  // whole, links resolved as far as it exists

private:
    fs::path need(WriteRoot root) const;
    Places places_;
};

// The name with the kind's ending; another ending is refused.
std::string with_extension(const WriteKind& kind, std::string_view name);
// A name without folders, for a new file. Throws Refusal.
std::string plain_file_name(std::string_view name);
// Something usable made of any text.
std::string clean_file_name(std::string_view name, std::string_view fallback);

}  // namespace mason::editor::agent
