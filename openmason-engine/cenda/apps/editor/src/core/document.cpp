#include "core/document.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace mason::editor {

SaveResult Document::write(std::string* error, const std::function<SaveResult(std::string_view)>& put) {
    std::string content;
    try {
        content = bytes();
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return SaveResult::failed;
    }
    const SaveResult r = put(content);
    if (r == SaveResult::saved) {
        history_->mark_saved();
        only_copy_ = false;
    }
    return r;
}

SaveResult Document::save(bool over, std::string* error) {
    if (file_.path().empty()) return SaveResult::nowhere;
    return write(error, [&](std::string_view content) { return file_.write(content, over, error); });
}

SaveResult Document::save_as(const fs::path& file, std::string* error) {
    return write(error, [&](std::string_view content) { return file_.write_to(file, content, error); });
}

void Document::lose_file() {
    name_ = title();
    file_.forget();
    only_copy_ = true;
}

std::string Document::read(const fs::path& file) {
    auto content = file_.open(file);
    if (!content) throw std::runtime_error("cannot be read");
    return std::move(*content);
}

void DocumentSet::add(std::shared_ptr<Document> document) {
    all_.push_back(std::move(document));
    active_ = all_.size() - 1;
}

Document* DocumentSet::find(const fs::path& file) const {
    const fs::path wanted = normalized(file);
    for (const auto& d : all_) {
        std::error_code ec;
        if (!d->path().empty() && (d->path() == wanted || fs::equivalent(d->path(), wanted, ec))) return d.get();
    }
    return nullptr;
}

void DocumentSet::activate(const Document* document) {
    const auto it = std::ranges::find(all_, document, &std::shared_ptr<Document>::get);
    if (it != all_.end()) active_ = static_cast<std::size_t>(it - all_.begin());
}

void DocumentSet::close(const Document* document) {
    const auto it = std::ranges::find(all_, document, &std::shared_ptr<Document>::get);
    if (it == all_.end()) return;
    const auto at = static_cast<std::size_t>(it - all_.begin());
    all_.erase(it);
    if (active_ > at || active_ >= all_.size()) active_ = active_ > 0 ? active_ - 1 : 0;
}

std::vector<std::shared_ptr<Savable>> DocumentSet::unsaved() const {
    std::vector<std::shared_ptr<Savable>> out;
    std::ranges::copy_if(all_, std::back_inserter(out), [](const auto& d) { return d->unsaved(); });
    return out;
}

}  // namespace mason::editor
