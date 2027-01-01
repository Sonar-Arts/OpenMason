#include "packer.hpp"

#include "assets.hpp"
#include "omui.hpp"
#include "sbui.hpp"
#include "validate.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <random>

namespace mason::ui::author {

namespace fs = std::filesystem;

namespace {

std::string text_of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

fs::path whole_path(const fs::path& p) {
    const fs::path out = fs::absolute(p).lexically_normal();
    return out.has_filename() || out == out.root_path() ? out : out.parent_path();
}

// The files of a folder as entries.
class FolderReader {
public:
    explicit FolderReader(Findings& findings) : d_(findings) {}
    Entries entries;

    // False: something is wrong, the rest is not looked at. `name`: of the entry, empty for the folder itself.
    bool read(const fs::path& p, const std::string& name) {
        const bool hidden = text_of(p.filename()).starts_with('.');
        const fs::file_status status = fs::symlink_status(p);
        if (status.type() == fs::file_type::not_found) throw IoFailure(text_of(p));
        if (fs::is_directory(status)) {
            if (hidden && !name.empty()) return true;
            std::vector<fs::path> inside;
            for (const auto& e : fs::directory_iterator(p)) inside.push_back(e.path());
            std::ranges::sort(inside);
            return std::ranges::all_of(inside, [&](const fs::path& file) { return read(file, (name.empty() ? "" : name + "/") + text_of(file.filename())); });
        }
        if (hidden) return true;
        if (!fs::is_regular_file(status)) return refuse("UNSAFE_ENTRY_PATH", name, "Not a regular file");
        if (const std::string problem = path_problem(name); !problem.empty()) return refuse("UNSAFE_ENTRY_PATH", name, problem);
        const Limits limits;
        const auto size = static_cast<int64_t>(fs::file_size(p));
        total_ += size;
        if (static_cast<int64_t>(entries.size()) >= limits.entries || size > limits.entry_bytes || total_ > limits.total_bytes) {
            return refuse("LIMIT_EXCEEDED", name, "Directory exceeds archive limits");
        }
        std::ifstream in(p, std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(in), {}};
        if (!in) throw IoFailure("Cannot read " + text_of(p));
        entries.put(name, Bytes(std::move(bytes)));
        return true;
    }

private:
    bool refuse(std::string_view code, const std::string& name, std::string why) {
        d_.error(code, name, "", std::move(why));
        return false;
    }
    Findings& d_;
    int64_t total_ = 0;
};

Entries read_folder(const fs::path& folder) {
    const std::string what = "Cannot pack " + text_of(folder);
    Findings d;
    FolderReader reader(d);
    reader.read(whole_path(folder), "");
    d.throw_if_errors(what);
    std::vector<std::string> names;
    for (const auto& [name, bytes] : reader.entries) names.push_back(name);
    check_paths(names, d);
    d.throw_if_errors(what);
    return std::move(reader.entries);
}

// The entries as they are written to disk, once the archive is known to be a good one. An export stays as it is stored: the document and
// the caches in it are only bytes here. One with a stale cache is refused as `pack` refuses it, so what unpacks also packs again.
Entries checked_entries(std::string_view archive) {
    Findings d;
    Entries raw = read_zip(archive, {}, d, "Cannot open archive");
    if (archive_kind(raw) == ArchiveKind::kOmui) return omui_entries(read_omui(raw).archive);
    read_sbui(raw, {});
    return raw;
}

// A hidden name beside `target` that is free.
fs::path beside(const fs::path& target, std::string_view what) {
    std::random_device random;
    fs::path out;
    do {
        out = target.parent_path() / path_from("." + text_of(target.filename()) + std::string(what) + std::to_string(random()));
    } while (fs::exists(fs::symlink_status(out)));
    return out;
}

// A folder that takes its place whole, or leaves nothing.
struct Staging {
    explicit Staging(const fs::path& target) : path(beside(target, ".")) {
        fs::create_directory(path);
        fs::permissions(path, fs::perms::owner_all);
    }
    ~Staging() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    const fs::path path;
};

}  // namespace

ArchiveKind archive_kind(const Entries& entries) {
    Findings d;
    const Value manifest = read_json_entry(entries, kManifest, {}, d, "Not a UI archive");
    const Value* format = manifest.field("format");
    const std::string* word = format == nullptr ? nullptr : format->string();
    if (word != nullptr && *word == "omui") return ArchiveKind::kOmui;
    if (word != nullptr && *word == "sbui") return ArchiveKind::kSbui;
    d.error("NOT_AN_ARCHIVE", kManifest, "/format", "Expected format \"omui\" or \"sbui\"");
    throw FormatError("Not a UI archive", d);
}

std::string pack(const fs::path& folder) {
    const Entries entries = read_folder(folder);
    return archive_kind(entries) == ArchiveKind::kOmui ? write_omui(read_omui(entries).archive) : write_sbui(read_sbui(entries, {}).archive);
}

void unpack(std::string_view archive, const fs::path& folder, bool replace) {
    const Entries entries = checked_entries(archive);
    const fs::path target = whole_path(folder);
    const fs::file_status there = fs::symlink_status(target);
    if (fs::exists(there) && !replace && !(fs::is_directory(there) && fs::is_empty(target))) {
        throw IoFailure("Refusing to unpack into non-empty " + text_of(target) + " (use replace)");
    }
    const Staging staging(target);
    for (const auto& [name, bytes] : entries) {  // names that lead out of the folder are refused by the reader
        const fs::path file = staging.path / path_from(name);
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(bytes.text().data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) throw IoFailure("Cannot write " + text_of(file));
    }
    if (!fs::exists(there)) {
        fs::rename(staging.path, target);
        return;
    }
    const fs::path old = beside(target, ".old.");
    fs::rename(target, old);
    try {
        fs::rename(staging.path, target);
    } catch (...) {
        fs::rename(old, target);  // the original returns to its place
        throw;
    }
    fs::remove_all(old);
}

}  // namespace mason::ui::author
