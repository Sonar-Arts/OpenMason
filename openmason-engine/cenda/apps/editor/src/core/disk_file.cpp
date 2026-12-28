#include "core/disk_file.hpp"

namespace mason::editor {

DiskFile::Print DiskFile::print_of(std::string_view content) {
    std::uint64_t h = 0xcbf29ce484222325;  // FNV-1a
    for (const char c : content) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3;
    return {content.size(), h};
}

std::optional<std::string> DiskFile::open(const fs::path& file) {
    auto content = read_file(file);
    if (content) {
        path_ = normalized(file);
        seen_ = print_of(*content);
    }
    return content;
}

bool DiskFile::changed() const {
    if (path_.empty()) return false;
    // The content, not the time: a file that was only touched, or written back as it was, has not changed.
    const auto now = read_file(path_);
    return !now || print_of(*now) != seen_;
}

SaveResult DiskFile::write(std::string_view content, bool over, std::string* error) {
    if (path_.empty()) return SaveResult::nowhere;
    if (!over && changed()) {
        if (error) {
            std::error_code ec;
            *error = to_utf8(path_.filename()) + (fs::exists(path_, ec) ? " was changed by another program" : " is no longer there");
        }
        return SaveResult::changed;
    }
    return write_to(path_, content, error);
}

SaveResult DiskFile::write_to(const fs::path& file, std::string_view content, std::string* error) {
    const fs::path p = normalized(file);
    if (!write_file(p, content, error)) return SaveResult::failed;
    path_ = p;
    seen_ = print_of(content);
    return SaveResult::saved;
}

}  // namespace mason::editor
