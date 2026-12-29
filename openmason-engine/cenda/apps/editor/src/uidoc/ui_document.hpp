// An .omui being edited: the archive, what is chosen in it and its undo history. Without a window. The archive only changes through
// execute(): a command is one step, done whole or not at all. How a document runs in a preview (stage.hpp) never gets here.
#pragma once

#include "asset_edits.hpp"
#include "core/document.hpp"
#include "uidoc/tree.hpp"

#include <deque>
#include <stdexcept>

namespace mason::editor::uidoc {

using ArchivePtr = std::shared_ptr<const author::Archive>;

bool same(const author::Archive& a, const author::Archive& b);
author::Manifest new_manifest(std::string document_id, bool is_component, std::string display_name);  // that asks nothing of a host

// Why a command cannot be done. The message is shown.
struct Refused : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// Why something failed, to show: of a document that cannot be read or written also its errors, the first five.
std::string reason(const std::exception& e);
std::string first_reason(const ui::FormatError& e);  // only what was found first

// What a command works on: a copy, what is chosen, and what it wrote into the project so far.
class Edit {
public:
    Edit(const author::Archive& from, Keys chosen, const author::ProjectFolder* folder) : doc(from), selection(std::move(chosen)), folder_(folder) {}

    author::Archive doc;
    Keys selection;  // in the order they were chosen, each once

    const NodePtr& root() const { return doc.document.root; }
    void set_root(NodePtr root) { doc.document.root = std::move(root); }
    const ui::Node& require(std::string_view id) const;  // Refused when there is none
    void change(std::string_view id, const Change& what);  // of a node that is there
    // Writes the files of an edit of assets now, and takes its document.
    void apply(author::AssetEdit edit);
    const author::ProjectFolder* folder() const { return folder_; }  // null: no project

    std::vector<author::AssetEdit> asset_edits;
    void take_back_writes();

private:
    const author::ProjectFolder* folder_;
};

struct Command {
    std::string label;      // "Delete 2 elements"
    std::function<void(Edit&)> apply;  // may throw Refused; then nothing changed
    std::string merge_key = {};  // those with the same in a row are one step, until end_interaction(). "" = never
};
// One step, of all of them or none.
Command compound(std::string label, std::vector<Command> steps);

class UiDocument;

// Snapshots of the document with what was chosen. Files a step wrote are put back before it is undone; when that fails, it stays.
class UiHistory final : public History {
public:
    static constexpr std::size_t kMost = 256;
    struct Step {
        std::int64_t serial;
        std::string label;
        ArchivePtr before, after;
        Keys selection_before, selection_after;
        std::vector<author::AssetEdit> asset_edits;
        std::string merge_key;
    };
    // To go back to when a run that made steps fails later.
    struct Checkpoint {
        std::shared_ptr<const Step> top;
        std::vector<std::shared_ptr<const Step>> redo;
    };

    explicit UiHistory(UiDocument& owner) : owner_(owner) {}
    bool can_undo() const override { return !undo_.empty(); }
    bool can_redo() const override { return !redo_.empty(); }
    bool undo() override;  // UiDocument::message says why not
    bool redo() override;
    std::string undo_label() const override { return can_undo() ? undo_.back()->label : ""; }
    std::string redo_label() const override { return can_redo() ? redo_.back()->label : ""; }
    bool dirty() const override;
    void mark_saved() override;
    void mark_unsaved() { saved_ = -1; }  // until the next save

    std::vector<std::string> undo_labels() const;  // the latest first
    std::vector<std::string> redo_labels() const;
    std::vector<ArchivePtr> earlier() const;  // what was there before each step, the latest first

private:
    friend class UiDocument;
    using StepPtr = std::shared_ptr<const Step>;
    std::int64_t top() const { return undo_.empty() ? base_ : undo_.back()->serial; }

    UiDocument& owner_;
    std::deque<StepPtr> undo_, redo_;
    std::int64_t next_ = 1, saved_ = 0, base_ = 0;
    bool merging_ = false;
};

class UiDocument : public Document {
public:
    enum class Origin {
        fresh,      // made here; no file yet
        file,
        sbui_copy,  // of an export, which is never written to
        recovered   // after a crash
    };
    UiDocument(author::Archive archive, Origin origin, fs::path imported_from = {});
    // Its message says so when the file has problems.
    explicit UiDocument(const fs::path& file);  // an .omui. Throws ui::FormatError or std::runtime_error

    const author::Archive& archive() const { return *now_; }
    ArchivePtr shared_archive() const { return now_; }
    const ui::Node& root() const { return *now_->document.root; }
    const std::string& id() const { return now_->manifest.document_id; }
    std::uint64_t revision() const { return revision_; }  // goes up with every change of the archive
    Origin origin() const { return origin_; }
    const fs::path& imported_from() const { return imported_from_; }
    UiHistory& steps() { return static_cast<UiHistory&>(*history_); }
    const UiHistory& steps() const { return static_cast<const UiHistory&>(*history_); }

    // The display name, else the file's name, else the id.
    std::string title() const override;
    std::string file_name() const override { return id().substr(id().rfind('/') + 1); }  // npos + 1 is 0
    std::string_view type() const override { return "omui"; }
    std::string bytes() const override;
    std::uint64_t serial() const { return serial_; }  // another one for each document of this session

    // As every document, but a file that is gone is written again. Without a file it goes where `home` says; that answers "" to have
    // somebody asked, with a reason when it must not go there. What `stamps` put into the file is part of the document from then on.
    SaveResult save(bool over, std::string* error) override;
    SaveResult save_as(const fs::path& file, std::string* error) override;  // with ".omui" when it has another ending
    std::function<fs::path(const UiDocument&, std::string* error)> home;
    std::function<void(UiDocument&)> on_saved;
    // Its file from now on, though it was not read from it (a recovered document): what is there now may be written over.
    void set_file(const fs::path& file) { read(file); }

    // The project it belongs to: its steps write files there.
    void set_folder(std::optional<author::ProjectFolder> folder) { folder_ = std::move(folder); }
    const author::ProjectFolder* folder() const { return folder_ ? &*folder_ : nullptr; }

    // The last refusal or note, for the status line; the next success takes it away.
    std::string message;

    const Keys& selection() const { return selection_; }
    std::string primary() const { return selection_.empty() ? "" : selection_.back(); }  // the one chosen last
    bool selected(std::string_view key) const;
    void select(Keys keys);
    void toggle(const std::string& key);
    void add_to_selection(const std::string& key);  // and makes it the last
    void prune_selection(const std::function<bool(const std::string&)>& there);

    bool execute(const Command& command);  // false: refused, `message` says why
    void end_interaction() { steps().merging_ = false; }
    UiHistory::Checkpoint checkpoint() const;
    bool roll_back(const UiHistory::Checkpoint& to);  // leaves nothing to redo of what it takes back

    // What the editor keeps in the file (editor/...), put there right before it is saved. No step. None: the entry goes.
    using Stamps = std::map<std::string, std::optional<author::Bytes>>;
    std::function<Stamps(const UiDocument&)> stamps;
    author::Archive stamped() const;  // the archive with them

private:
    friend class UiHistory;
    static std::uint64_t next_serial();
    void take(const ArchivePtr& archive, const Keys& selection);
    SaveResult written(SaveResult r, const fs::path& file, std::string* error);

    ArchivePtr now_;
    std::optional<author::ProjectFolder> folder_;
    Keys selection_;
    std::uint64_t revision_ = 0, serial_ = next_serial();
    Origin origin_;
    fs::path imported_from_;
};

}  // namespace mason::editor::uidoc
