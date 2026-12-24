// Watches folders by polling sizes and times (mason/assets.h mas_watch). Polling, not the systems'
// notification services: the same behaviour on every platform and file system, no limit on the
// number of folders, and "unchanged for one interval" is exactly the test that keeps a half-written
// file from being read. A few thousand files cost a few milliseconds of a background thread.

#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mason {

struct FileChange {
    std::string path;  // prefix + relative path, '/' separators, UTF-8
    int32_t what;      // MAS_FILE_*
};

class FileWatcher {
public:
    // `report` gets every change of one look at the folders together, on the watcher's thread.
    explicit FileWatcher(std::function<void(const std::vector<FileChange>&)> report);
    ~FileWatcher();
    FileWatcher(const FileWatcher&) = delete;
    FileWatcher& operator=(const FileWatcher&) = delete;

    // The folder as it is now is the starting point: read before this returns, so a change made
    // right after the call is seen. False when it is no folder.
    bool add(const std::string& folder, const std::string& prefix, int32_t interval_ms);
    void stop();
    int32_t files() const;

private:
    struct Stamp {
        uintmax_t size = 0;
        int64_t time = 0;
        bool operator==(const Stamp&) const = default;
    };
    using Files = std::map<std::string, Stamp>;
    struct Root {
        std::filesystem::path folder;
        std::string prefix;
        Files known;   // as last reported
        Files latest;  // as last seen
    };

    static bool scan(const std::filesystem::path& folder, Files& out);
    static void compare(Root& root, Files now, std::vector<FileChange>& out);
    void run();

    std::function<void(const std::vector<FileChange>&)> report_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::vector<Root> roots_;
    int32_t interval_ms_ = 250;
    bool stopping_ = false;
    std::thread thread_;
};

}  // namespace mason
