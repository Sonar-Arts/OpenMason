#include "file_watcher.hpp"

#include "mason/assets.h"

#include <chrono>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace mason {

namespace {

std::string utf8(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

fs::path from_utf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

bool hidden(const fs::path& name) {
    const auto& text = name.native();
    return !text.empty() && text[0] == '.';
}

}  // namespace

FileWatcher::FileWatcher(std::function<void(const std::vector<FileChange>&)> report) : report_(std::move(report)) {}

FileWatcher::~FileWatcher() { stop(); }

bool FileWatcher::add(const std::string& folder, const std::string& prefix, int32_t interval_ms) {
    Root root;
    root.folder = from_utf8(folder);
    root.prefix = prefix;
    std::error_code error;
    if (!fs::is_directory(root.folder, error) || !scan(root.folder, root.known)) return false;
    root.latest = root.known;
    {
        const std::lock_guard lock(mutex_);
        if (stopping_) return true;
        roots_.push_back(std::move(root));
        interval_ms_ = interval_ms;
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    }
    wake_.notify_all();
    return true;
}

void FileWatcher::stop() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

int32_t FileWatcher::files() const {
    const std::lock_guard lock(mutex_);
    size_t count = 0;
    for (const Root& root : roots_) count += root.known.size();
    return static_cast<int32_t>(count);
}

// False when the folder could not be read to the end (it is being moved, a share went away): what
// was seen then says nothing about what is gone.
bool FileWatcher::scan(const fs::path& folder, Files& out) {
    std::error_code error;
    fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error);
    if (error) return false;
    for (const fs::recursive_directory_iterator end; it != end; it.increment(error)) {
        if (error) return false;
        std::error_code entry_error;
        if (hidden(it->path().filename())) {
            if (it->is_directory(entry_error)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(entry_error)) continue;
        Stamp stamp;
        stamp.size = it->file_size(entry_error);
        if (entry_error) continue;  // gone since it was listed
        const fs::file_time_type time = it->last_write_time(entry_error);
        if (entry_error) continue;
        stamp.time = static_cast<int64_t>(time.time_since_epoch().count());
        out.emplace(utf8(it->path().lexically_relative(folder)), stamp);
    }
    return !error;
}

// Reports what differs from `known` and has not moved since the look before.
void FileWatcher::compare(Root& root, Files now, std::vector<FileChange>& out) {
    for (const auto& [name, stamp] : now) {
        const auto before = root.latest.find(name);
        if (before == root.latest.end() || !(before->second == stamp)) continue;  // still changing
        const auto known = root.known.find(name);
        if (known == root.known.end()) {
            out.push_back({root.prefix + name, MAS_FILE_CREATED});
            root.known.emplace(name, stamp);
        } else if (!(known->second == stamp)) {
            out.push_back({root.prefix + name, MAS_FILE_MODIFIED});
            known->second = stamp;
        }
    }
    for (auto it = root.known.begin(); it != root.known.end();) {
        // Gone for two looks: an editor that saves by renaming leaves a gap of less than one.
        if (!now.contains(it->first) && !root.latest.contains(it->first)) {
            out.push_back({root.prefix + it->first, MAS_FILE_DELETED});
            it = root.known.erase(it);
        } else {
            ++it;
        }
    }
    root.latest = std::move(now);
}

void FileWatcher::run() {
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        wake_.wait_for(lock, std::chrono::milliseconds(interval_ms_), [this] { return stopping_; });
        for (size_t i = 0; i < roots_.size() && !stopping_; i++) {  // roots are only ever added
            const fs::path folder = roots_[i].folder;
            lock.unlock();
            Files now;
            const bool complete = scan(folder, now);
            lock.lock();
            if (!complete || stopping_) continue;
            std::vector<FileChange> changes;
            compare(roots_[i], std::move(now), changes);
            if (changes.empty()) continue;
            lock.unlock();
            report_(changes);
            lock.lock();
        }
    }
}

}  // namespace mason
