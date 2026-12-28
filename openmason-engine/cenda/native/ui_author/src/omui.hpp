// Reading, upgrading and writing .omui archives. Whatever is refused throws a FormatError with every reason.
#pragma once

#include "archive.hpp"

namespace mason::ui::author {

struct ReadArchive {
    Archive archive;
    Findings findings;  // warnings and notes
};
ReadArchive read_omui(std::string_view bytes, const Limits& limits = {});
ReadArchive read_omui(const Entries& entries, const Limits& limits = {});

struct Upgraded {
    Archive archive;
    Version from;
    std::vector<std::string> stages;  // "0.1->1.0"; none: it was current
    Findings findings;
};
Upgraded upgrade_omui(std::string_view bytes);

// Declares the features the document uses, validates it, and checks that the reader could open the result.
Entries omui_entries(const Archive& a, const Limits& limits = {});
std::string write_omui(const Archive& a);

// The file `bytes`, which `what` ("OMUI", "SBUI") calls an archive, unless it is too large for the reader.
std::string checked_size(std::string bytes, std::string_view what);
// The version a manifest declares, once it is one of `format`.
Version manifest_version(const Value& manifest, std::string_view format, Findings& findings, std::string_view what);
Value read_json_entry(const Entries& entries, std::string_view name, const Limits& limits, Findings& findings, std::string_view what);

}  // namespace mason::ui::author
