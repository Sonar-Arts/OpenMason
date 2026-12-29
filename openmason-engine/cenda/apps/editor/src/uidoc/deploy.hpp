// What a game would say about an export, and putting a document with the assets it needs into the game's resources. Games ship their
// UI as source: a deploy copies the document and shared files, and from a project that is the game's own UI folder only the check is left.
#pragma once

#include "document_source.hpp"
#include "export_plan.hpp"
#include "uidoc/project.hpp"

namespace mason::editor::uidoc {

// What the game checks before it opens a document: its contracts, versions and features, and that every absolute data path names a
// root the host has and the document declares. Components count too.
ui::Findings check_activation(const author::Archive& doc, const author::Requirements& needed, const author::DocumentSource& components, const author::Host& host);

struct HostCheck {
    std::vector<ui::Finding> host, assets;

    bool runnable() const;                     // the game would open it
    std::vector<std::string> lines() const;    // "warning: ...", without the notes
};
// `pending`: the files of the project that a deploy would bring.
HostCheck check_export(const author::SbuiArchive& sbui, const author::Sources& pending, const Game& game);

std::string screen_id(const author::Archive& doc);  // what the game opens it by: the end of its id

struct Deploy {
    struct File {
        fs::path target;
        author::Bytes bytes;
        bool conflict = false;  // a file with other content is there
    };
    std::string screen;
    std::vector<File> files;
    std::vector<std::string> notes;
    HostCheck check;

    std::vector<File> conflicts() const;
};
// Writes nothing. `file`: the document's own, empty for none. Throws an ui::FormatError when the export is blocked, else a std::runtime_error.
Deploy plan_deploy(const author::Archive& doc, const fs::path& file, const author::Sources& sources, bool collect_all, const Game& game, const fs::path& resources);
// The files that were written; those that are the same already are left alone. Throws std::runtime_error, with nothing written, when the
// game would refuse the document, or when files would be replaced without `overwrite`.
std::vector<fs::path> write_deploy(const Deploy& plan, bool overwrite);

}  // namespace mason::editor::uidoc
