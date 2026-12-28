#include "plugin/source.hpp"

#include <miniz.h>

#include <algorithm>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace mason::editor {

namespace {

constexpr std::uint64_t kMaxEntryBytes = 512ull * 1024 * 1024;  // as omformat::kMaxZipEntryBytes

class Folder final : public PluginSource {
public:
    explicit Folder(fs::path folder) : folder_(normalized(folder)) {}

    std::optional<std::string> read(std::string_view path) const override {
        const fs::path file = normalized(folder_ / from_utf8(path));
        return is_inside(file, folder_) ? read_file(file) : std::nullopt;
    }

    std::vector<std::string> list(std::string_view folder) const override {
        std::vector<std::string> out;
        const fs::path start = normalized(folder_ / from_utf8(folder));
        if (!is_inside(start, folder_)) return out;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(start, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            std::error_code unreadable;
            if (it->is_regular_file(unreadable)) {
                const std::u8string s = it->path().lexically_relative(folder_).generic_u8string();
                out.emplace_back(s.begin(), s.end());
            }
        }
        std::ranges::sort(out);
        return out;
    }

    const fs::path& location() const override { return folder_; }

private:
    fs::path folder_;
};

class Archive final : public PluginSource {
public:
    Archive(const fs::path& file, std::string* error) : location_(file), stream_(file, std::ios::binary) {
        std::error_code ec;
        open(stream_ ? fs::file_size(file, ec) : 0, [](void* self, mz_uint64 offset, void* out, std::size_t n) -> std::size_t {
            auto& in = static_cast<Archive*>(self)->stream_;
            in.clear();
            in.seekg(static_cast<std::streamoff>(offset));
            in.read(static_cast<char*>(out), static_cast<std::streamsize>(n));
            return static_cast<std::size_t>(in.gcount());
        }, error);
    }
    Archive(std::string bytes, const fs::path& name, std::string* error) : location_(name), bytes_(std::move(bytes)) {
        open(bytes_.size(), [](void* self, mz_uint64 offset, void* out, std::size_t n) -> std::size_t {
            const std::string& b = static_cast<Archive*>(self)->bytes_;
            if (offset >= b.size()) return 0;
            n = std::min(n, b.size() - static_cast<std::size_t>(offset));
            std::copy_n(b.data() + offset, n, static_cast<char*>(out));
            return n;
        }, error);
    }
    ~Archive() override { if (ok_) mz_zip_reader_end(&zip_); }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    bool ok() const { return ok_; }

    std::optional<std::string> read(std::string_view path) const override {
        const std::scoped_lock lock(mutex_);
        const auto it = entries_.find(std::string(path));
        if (it == entries_.end()) return std::nullopt;
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&zip_, it->second, &stat) || stat.m_uncomp_size > kMaxEntryBytes) return std::nullopt;
        std::string out(static_cast<std::size_t>(stat.m_uncomp_size), '\0');
        if (!mz_zip_reader_extract_to_mem(&zip_, it->second, out.data(), out.size(), 0)) return std::nullopt;
        return out;
    }

    std::vector<std::string> list(std::string_view folder) const override {
        std::string prefix(folder);
        if (!prefix.empty() && !prefix.ends_with('/')) prefix += '/';
        std::vector<std::string> out;
        for (const auto& [name, index] : entries_) {
            if (name.starts_with(prefix)) out.push_back(name);
        }
        std::ranges::sort(out);
        return out;
    }

    const fs::path& location() const override { return location_; }

private:
    void open(std::uint64_t size, mz_file_read_func reader, std::string* error) {
        zip_.m_pRead = reader;
        zip_.m_pIO_opaque = this;
        ok_ = size > 0 && mz_zip_reader_init(&zip_, size, 0);
        if (!ok_) {
            if (error) *error = size == 0 ? "cannot be read" : mz_zip_get_error_string(mz_zip_get_last_error(&zip_));
            return;
        }
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip_); ++i) {
            mz_zip_archive_file_stat stat;
            if (mz_zip_reader_file_stat(&zip_, i, &stat) && !stat.m_is_directory) entries_.emplace(stat.m_filename, i);
        }
    }

    fs::path location_;
    mutable std::mutex mutex_;
    mutable std::ifstream stream_;
    std::string bytes_;
    mutable mz_zip_archive zip_{};
    bool ok_ = false;
    std::unordered_map<std::string, mz_uint> entries_;
};

class Inside final : public PluginSource {
public:
    Inside(std::shared_ptr<const PluginSource> source, std::string folder)
        : source_(std::move(source)), prefix_(folder.empty() ? "" : std::move(folder) + "/") {}

    std::optional<std::string> read(std::string_view path) const override { return source_->read(prefix_ + std::string(path)); }
    std::vector<std::string> list(std::string_view folder) const override {
        std::vector<std::string> out = source_->list(prefix_ + std::string(folder));
        for (std::string& name : out) name.erase(0, prefix_.size());
        return out;
    }
    const fs::path& location() const override { return source_->location(); }

private:
    std::shared_ptr<const PluginSource> source_;
    std::string prefix_;
};

std::shared_ptr<PluginSource> checked(std::shared_ptr<Archive> archive) { return archive->ok() ? archive : nullptr; }

}  // namespace

std::shared_ptr<PluginSource> open_folder(fs::path folder) { return std::make_shared<Folder>(std::move(folder)); }

std::shared_ptr<PluginSource> open_inside(std::shared_ptr<const PluginSource> source, std::string folder) {
    return std::make_shared<Inside>(std::move(source), std::move(folder));
}

std::shared_ptr<PluginSource> open_archive(const fs::path& file, std::string* error) {
    return checked(std::make_shared<Archive>(file, error));
}

std::shared_ptr<PluginSource> open_archive(std::string bytes, const fs::path& name, std::string* error) {
    return checked(std::make_shared<Archive>(std::move(bytes), name, error));
}

}  // namespace mason::editor
