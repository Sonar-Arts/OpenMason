// Changes to where a document's assets live, with the project files they write (docs/ui-program/ui-asset-resolution.md
// section 4). Working one out touches nothing. What cannot be done throws a FormatError; every result can be saved.
#pragma once

#include "assets.hpp"

namespace mason::ui::author {

struct ProjectWrite {
    std::string path;
    std::optional<Bytes> previous, next;  // none: no such file
};

// Writes the files, or puts back what was there before. All or nothing: a file that somebody else changed refuses the
// whole, and one that fails takes the ones before it back. Throws an IoFailure.
void apply_writes(const std::vector<ProjectWrite>& writes, const ProjectFolder& folder, bool undo = false);

struct AssetEdit {
    std::string label;  // for an undo menu
    Archive before, after;
    std::vector<ProjectWrite> writes;
    Findings findings;  // what was decided; no errors
};

// Copies of an asset, and of what it requires, into the document.
AssetEdit embed(const Archive& doc, const std::string& id, const Sources& sources, const AssetNames& names);
// The same for copies that are there already, where the original has changed.
AssetEdit refresh(const Archive& doc, const std::string& id, const Sources& sources);

// What to do when the project has the asset with other content.
enum class Collision { kFail, kKeepProject, kReplace };
// The embedded copy becomes a file of the project, which the document then shares.
AssetEdit extract(const Archive& doc, const std::string& id, const Project& project, Collision collision);

// Another file of the project for a shared asset.
AssetEdit relink(const Archive& doc, const std::string& id, const std::string& path, const Project& project);
AssetEdit rename(const Archive& doc, const std::string& from, const std::string& to);

struct ProjectImport {
    AssetEdit edit;
    std::map<std::string, std::string> renamed;  // assets the project has with other content come in under a new id
};
// An export as a document of the project; the assets that travelled with it become files of the project.
ProjectImport import_into_project(const SbuiArchive& sbui, const Project& project);

}  // namespace mason::ui::author
