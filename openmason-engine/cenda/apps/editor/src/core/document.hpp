// Open files: something that can be unsaved, a document with its file and history, and the documents a workspace has open.
#pragma once

#include "core/disk_file.hpp"
#include "core/history.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace mason::editor {

// What the editor asks about before it lets something go: a document, or the project.
class Savable {
public:
    virtual ~Savable() = default;
    virtual std::string title() const = 0;
    virtual std::string file_name() const { return title(); }  // what a first "Save As" offers, without the ending
    virtual std::string_view type() const = 0;  // its file type's id
    virtual fs::path path() const = 0;          // empty: never saved
    virtual bool unsaved() const = 0;
    virtual SaveResult save(bool over, std::string* error) = 0;
    virtual SaveResult save_as(const fs::path& file, std::string* error) = 0;
};

class Document : public Savable {
public:
    // name: what it is called until it has a file.
    explicit Document(std::string name) : name_(std::move(name)) {}

    History& history() { return *history_; }
    const History& history() const { return *history_; }
    // The content of its file. Throws std::runtime_error when it cannot be written as it is.
    virtual std::string bytes() const = 0;

    std::string title() const override { return path().empty() ? name_ : to_utf8(path().stem()); }
    fs::path path() const override { return file_.path(); }
    bool unsaved() const override { return only_copy_ || history_->dirty(); }
    SaveResult save(bool over, std::string* error) override;
    SaveResult save_as(const fs::path& file, std::string* error) override;

    bool changed_on_disk() const { return file_.changed(); }
    // Its file was deleted: what is open is the only copy left, and the next save asks for a place.
    void lose_file();

protected:
    // For a document that is read from a file: its content, remembered. Throws std::runtime_error.
    std::string read(const fs::path& file);

    std::unique_ptr<History> history_ = std::make_unique<StepHistory>();  // a derived document may bring another

private:
    SaveResult write(std::string* error, const std::function<SaveResult(std::string_view)>& put);

    std::string name_;
    DiskFile file_;
    bool only_copy_ = false;
};

class DocumentSet {
public:
    // Adds it behind the others and brings it to the front.
    void add(std::shared_ptr<Document> document);
    // The one that has this file open, or null.
    Document* find(const fs::path& file) const;
    void activate(const Document* document);
    void close(const Document* document);  // the one beside it comes to the front
    void close_all() { all_.clear(), active_ = 0; }

    Document* active() const { return all_.empty() ? nullptr : all_[active_].get(); }
    const std::vector<std::shared_ptr<Document>>& all() const { return all_; }
    std::vector<std::shared_ptr<Savable>> unsaved() const;

private:
    std::vector<std::shared_ptr<Document>> all_;
    std::size_t active_ = 0;
};

}  // namespace mason::editor
