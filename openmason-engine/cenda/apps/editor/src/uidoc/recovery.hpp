// Crash recovery of UI documents: while one is unsaved, a copy of it is written every 20 seconds, in the place and form of the Java
// editor. Saving or discarding removes it; what is left after a crash is offered.
#pragma once

#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

class Recovery {
public:
    static constexpr double kInterval = 20;  // seconds

    struct Slot {
        fs::path archive, meta;
        fs::path file;  // the document's; empty: it had none
        std::string title, document_id;
        std::int64_t saved_at = 0;  // milliseconds since 1970
    };

    explicit Recovery(fs::path folder) : folder_(std::move(folder)) {}
    static fs::path folder_in(const fs::path& data) { return data / "recovery" / "ui"; }  // of AppPaths::data
    const fs::path& folder() const { return folder_; }

    using Open = std::vector<std::shared_ptr<UiDocument>>;
    void tick(double seconds, const Open& open);  // once a frame: writes those that changed since their copy

    // False: nothing could be written. Of a document that cannot be saved, the latest state that can be is kept.
    bool write(UiDocument& d);
    void clear(const UiDocument& d);
    // Writes it a last time and leaves it there. False: nothing could be kept.
    bool release(UiDocument& d);
    void clear(const Slot& s) const;
    bool is_own(const Slot& s) const;  // written by an open document of this session

    std::vector<Slot> slots() const;  // the latest first
    // What another session left of this file, when that is newer than the file.
    std::optional<Slot> newer_than(const fs::path& file) const;
    static author::Archive read(const Slot& s);  // throws std::runtime_error

private:
    struct Own {
        std::string key;
        std::optional<std::uint64_t> revision;  // what tick wrote
    };
    fs::path folder_;
    std::map<std::uint64_t, Own> own_;  // by UiDocument::serial
    double since_ = 0;
};

// Absolute, and with links resolved when it is there: the same for every path to one file.
fs::path real_path(const fs::path& p);

}  // namespace mason::editor::uidoc
