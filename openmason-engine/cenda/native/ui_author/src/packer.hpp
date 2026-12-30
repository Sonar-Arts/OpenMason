// UI archives as folders of plain files, for reviews in Git: the entries of an .omui or .sbui under their own names.
#pragma once

#include "entries.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace mason::ui::author {

enum class ArchiveKind { kOmui, kSbui };
// By the "format" of the manifest. Throws a FormatError when it is neither.
ArchiveKind archive_kind(const Entries& entries);

// The archive of a folder's files, checked like any other, in the one form it is written in: hand edits are normalized, never trusted.
// Files and folders whose name begins with "." are left out, links refused. Throws a FormatError, or what the disk says.
std::string pack(const std::filesystem::path& folder);

// Checks the archive and writes its entries below `folder`, which is absent or empty unless `replace`. They appear all at once.
void unpack(std::string_view archive, const std::filesystem::path& folder, bool replace);

}  // namespace mason::ui::author
