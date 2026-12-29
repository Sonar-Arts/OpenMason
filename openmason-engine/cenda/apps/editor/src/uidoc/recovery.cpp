#include "uidoc/recovery.hpp"

#include "core/log.hpp"
#include "core/value.hpp"
#include "omui.hpp"

#include <algorithm>
#include <chrono>
#include <random>

namespace mason::editor::uidoc {

namespace {

std::int64_t milliseconds(std::chrono::system_clock::duration since_1970) { return std::chrono::duration_cast<std::chrono::milliseconds>(since_1970).count(); }
std::int64_t now_ms() { return milliseconds(std::chrono::system_clock::now().time_since_epoch()); }

// Another one for every document and session: what a crashed session left of a file must stay until somebody restored or dropped it.
std::string new_key(const UiDocument& d) {
    std::random_device random;
    const std::string of = d.path().empty() ? "untitled:" + d.id() : to_utf8(d.path());
    return author::Bytes(of + ":" + std::to_string(random()) + ":" + std::to_string(random()) + ":" + std::to_string(now_ms())).sha256().substr(0, 24);
}

void remove_file(const fs::path& p) {
    std::error_code ec;
    fs::remove(p, ec);
}

}  // namespace

fs::path real_path(const fs::path& p) {
    std::error_code ec;
    const fs::path file = normalized(p), real = fs::canonical(file, ec);
    return ec ? file : real;
}

void Recovery::tick(double seconds, const Open& open) {
    since_ += seconds;
    if (since_ < kInterval) return;
    since_ = 0;
    for (const auto& d : open) {
        const auto own = own_.find(d->serial());
        if (!d->unsaved() || (own != own_.end() && own->second.revision == d->revision())) continue;
        if (write(*d)) own_[d->serial()].revision = d->revision();
    }
}

bool Recovery::write(UiDocument& d) {
    // An edit may have left it so that it cannot be saved: then the latest state before that is what is kept.
    std::vector<ArchivePtr> states = d.steps().earlier();
    states.insert(states.begin(), d.shared_archive());
    states.erase(std::unique(states.begin(), states.end()), states.end());
    std::string bytes, refused;
    std::int64_t skipped = 0;
    for (const ArchivePtr& state : states) {
        try {
            bytes = author::write_omui(*state);
            break;
        } catch (const ui::FormatError& e) {
            if (skipped++ == 0) refused = first_reason(e);
        }
    }
    if (bytes.empty()) {
        log_warning("Could not write UI recovery for {}: no state in its history is saveable ({})", d.title(), refused);
        return false;
    }

    Own& own = own_[d.serial()];
    if (own.key.empty()) own.key = new_key(d);
    Value meta = Object{};
    if (!d.path().empty()) meta.set("file", to_utf8(real_path(d.path())));
    meta.set("title", d.title());
    meta.set("documentId", d.id());
    meta.set("savedAt", now_ms());
    if (skipped > 0) {
        meta.set("skippedEdits", skipped);
        meta.set("reason", refused);
        d.message = "The document cannot be saved (" + refused + "); crash recovery keeps the state before the last " + std::to_string(skipped) + " edit(s)";
    }
    std::string error;
    if (write_file(folder_ / (own.key + ".omui"), bytes, &error) && write_file(folder_ / (own.key + ".json"), write_json(meta), &error)) return true;
    log_warning("Could not write UI recovery for {}: {}", d.title(), error);
    return false;
}

void Recovery::clear(const UiDocument& d) {
    const auto own = own_.find(d.serial());
    if (own == own_.end()) return;
    for (const char* end : {".omui", ".json"}) remove_file(folder_ / (own->second.key + end));
    own_.erase(own);
}

bool Recovery::release(UiDocument& d) {
    const bool kept = write(d);
    own_.erase(d.serial());
    return kept;
}

void Recovery::clear(const Slot& s) const {
    remove_file(s.archive);
    remove_file(s.meta);
}

bool Recovery::is_own(const Slot& s) const {
    const std::string key = to_utf8(s.meta.stem());
    return std::ranges::any_of(own_, [&](const auto& own) { return own.second.key == key; });
}

std::vector<Recovery::Slot> Recovery::slots() const {
    std::vector<Slot> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& meta = it->path();
        fs::path archive = meta;
        archive.replace_extension(".omui");
        std::error_code ignored;
        if (meta.extension() != ".json" || !fs::is_regular_file(archive, ignored)) continue;
        const auto text = read_file(meta);
        const auto v = text ? parse_json(*text) : std::nullopt;
        if (!v || !v->object()) {
            log_warning("{} says nothing about a recovered UI document", to_utf8(meta));
            continue;
        }
        out.push_back({archive, meta, from_utf8((*v)["file"].as_string()), (*v)["title"].as_string(), (*v)["documentId"].as_string(), (*v)["savedAt"].as_integer(0)});
    }
    std::ranges::stable_sort(out, std::ranges::greater{}, &Slot::saved_at);
    return out;
}

std::optional<Recovery::Slot> Recovery::newer_than(const fs::path& file) const {
    const fs::path wanted = real_path(file);
    for (const Slot& s : slots()) {
        if (s.file.empty() || real_path(s.file) != wanted || is_own(s)) continue;
        std::error_code ec;
        const auto written = fs::last_write_time(file, ec);
        if (ec) return s;  // the file is gone, or cannot be asked
        // The clock of files has an epoch of its own.
        const auto age = std::chrono::duration_cast<std::chrono::system_clock::duration>(fs::file_time_type::clock::now() - written);
        return s.saved_at > milliseconds((std::chrono::system_clock::now() - age).time_since_epoch()) ? std::optional(s) : std::nullopt;
    }
    return std::nullopt;
}

author::Archive Recovery::read(const Slot& s) {
    const auto content = read_file(s.archive);
    if (!content) throw std::runtime_error(to_utf8(s.archive) + " cannot be read");
    return author::read_omui(*content).archive;
}

}  // namespace mason::editor::uidoc
