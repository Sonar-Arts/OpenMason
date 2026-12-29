#include "uidoc/ui_document.hpp"

#include "core/files.hpp"
#include "omui.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <atomic>

namespace mason::editor::uidoc {

namespace {

using Edits = std::vector<author::AssetEdit>;

// Files an edit wrote, back or forth. Edits without any need no project.
void write(const author::AssetEdit& e, const author::ProjectFolder* folder, bool undo) {
    if (!e.writes.empty() && folder != nullptr) author::apply_writes(e.writes, *folder, undo);
}

void try_write(const author::AssetEdit& e, const author::ProjectFolder* folder, bool undo) {
    try {
        write(e, folder, undo);
    } catch (const std::exception&) {  // best effort: what failed first is what is reported
    }
}

// Takes all of them back, or throws with all of them still there.
void take_back(const Edits& edits, const author::ProjectFolder* folder) {
    for (std::size_t i = edits.size(); i-- > 0;) {
        try {
            write(edits[i], folder, true);
        } catch (const std::exception&) {
            for (std::size_t j = i + 1; j < edits.size(); j++) try_write(edits[j], folder, false);
            throw;
        }
    }
}

void do_again(const Edits& edits, const author::ProjectFolder* folder) {
    for (std::size_t i = 0; i < edits.size(); i++) {
        try {
            write(edits[i], folder, false);
        } catch (const std::exception&) {
            for (std::size_t j = i; j-- > 0;) try_write(edits[j], folder, true);
            throw;
        }
    }
}

bool same(const NodePtr& a, const NodePtr& b);

bool same_nodes(const ui::NodeList& a, const ui::NodeList& b) {
    return std::ranges::equal(a, b, [](const NodePtr& x, const NodePtr& y) { return same(x, y); });
}

// Most of two trees is one and the same: only what an edit made anew is looked at.
bool same(const NodePtr& a, const NodePtr& b) {
    if (a == b) return true;
    const auto alone = [](const ui::Node& n) {
        ui::Node copy = n;
        copy.children.clear();
        if (copy.instance) copy.instance->slots.clear();
        return ui::write_node(copy, ui::Form::kFull);
    };
    if (a->id != b->id || alone(*a) != alone(*b) || !same_nodes(a->children, b->children)) return false;
    return !a->instance || std::ranges::equal(a->instance->slots, b->instance->slots, [](const auto& x, const auto& y) {
        return x.first == y.first && same_nodes(x.second, y.second);
    });
}

}  // namespace

bool same(const author::Archive& a, const author::Archive& b) {
    const auto rest = [](author::Archive c) {  // what the tree and the bytes are not in
        c.document.root = make_node("root", "Box");
        c.assets = c.editor = c.extra = {};
        return author::value_of(c);
    };
    return a.assets == b.assets && a.editor == b.editor && a.extra == b.extra && same(a.document.root, b.document.root) && rest(a) == rest(b);
}

std::string reason(const std::exception& e) {
    std::string out = e.what();
    const auto* format = dynamic_cast<const ui::FormatError*>(&e);
    int shown = 0;
    for (const ui::Finding& f : format != nullptr ? format->findings.list : std::vector<ui::Finding>()) {
        if (!f.is_error()) continue;
        const std::string place = f.entry.empty() ? "" : " " + f.entry + (f.pointer.empty() ? "" : "#" + f.pointer);
        out += (shown == 0 ? ": ERROR " : "; ERROR ") + f.code + place + ": " + f.message;
        if (++shown == 5) return out + "; ...";
    }
    return out;
}

std::string first_reason(const ui::FormatError& e) { return e.findings.list.empty() ? e.what() : e.findings.list.front().message; }

author::Manifest new_manifest(std::string document_id, bool is_component, std::string display_name) {
    author::Manifest m;
    m.layout_semantics = "flex-1";
    m.document_id = std::move(document_id);
    m.is_component = is_component;
    m.display_name = std::move(display_name);
    return m;
}

// --- Edit --------------------------------------------------------------------------------------------------

const ui::Node& Edit::require(std::string_view id) const {
    const ui::Node* n = find(*root(), id);
    if (n == nullptr) throw Refused("No element '" + std::string(id) + "' in the document");
    return *n;
}

void Edit::change(std::string_view id, const Change& what) {
    require(id);
    set_root(replace(root(), id, what));
}

void Edit::apply(author::AssetEdit edit) {
    if (!edit.writes.empty() && folder_ == nullptr) throw Refused(edit.label + " needs an open project");
    try {
        write(edit, folder_, false);
    } catch (const std::exception& e) {
        throw Refused(edit.label + " failed: " + e.what());
    }
    doc = edit.after;
    asset_edits.push_back(std::move(edit));
}

void Edit::take_back_writes() {
    for (std::size_t i = asset_edits.size(); i-- > 0;) try_write(asset_edits[i], folder_, true);
    asset_edits.clear();
}

Command compound(std::string label, std::vector<Command> steps) {
    return {std::move(label), [steps = std::move(steps)](Edit& e) {
                for (const Command& c : steps) c.apply(e);
            }};
}

// --- History -----------------------------------------------------------------------------------------------

bool UiHistory::undo() {
    if (undo_.empty()) return false;
    const StepPtr s = undo_.back();
    try {
        take_back(s->asset_edits, owner_.folder());
    } catch (const std::exception& e) {
        owner_.message = "Cannot undo " + s->label + ": " + e.what();
        return false;
    }
    undo_.pop_back();
    redo_.push_back(s);
    merging_ = false;
    owner_.message = "Undo " + s->label;
    owner_.take(s->before, s->selection_before);
    return true;
}

bool UiHistory::redo() {
    if (redo_.empty()) return false;
    const StepPtr s = redo_.back();
    try {
        do_again(s->asset_edits, owner_.folder());
    } catch (const std::exception& e) {
        owner_.message = "Cannot redo " + s->label + ": " + e.what();
        return false;
    }
    redo_.pop_back();
    undo_.push_back(s);
    merging_ = false;
    owner_.message = "Redo " + s->label;
    owner_.take(s->after, s->selection_after);
    return true;
}

bool UiHistory::dirty() const { return top() != saved_; }

void UiHistory::mark_saved() {
    saved_ = top();
    merging_ = false;
}

std::vector<std::string> UiHistory::undo_labels() const {
    std::vector<std::string> out;
    for (auto s = undo_.rbegin(); s != undo_.rend(); ++s) out.push_back((*s)->label);
    return out;
}

std::vector<std::string> UiHistory::redo_labels() const {
    std::vector<std::string> out;
    for (auto s = redo_.rbegin(); s != redo_.rend(); ++s) out.push_back((*s)->label);
    return out;
}

std::vector<ArchivePtr> UiHistory::earlier() const {
    std::vector<ArchivePtr> out;
    for (auto s = undo_.rbegin(); s != undo_.rend(); ++s) out.push_back((*s)->before);
    return out;
}

// --- Document ----------------------------------------------------------------------------------------------

UiDocument::UiDocument(author::Archive archive, Origin origin, fs::path imported_from)
    : Document(archive.manifest.document_id), now_(std::make_shared<author::Archive>(std::move(archive))), origin_(origin), imported_from_(std::move(imported_from)) {
    history_ = std::make_unique<UiHistory>(*this);
    if (origin != Origin::file) steps().mark_unsaved();
}

UiDocument::UiDocument(const fs::path& file) : Document(to_utf8(file.stem())), origin_(Origin::file) {
    history_ = std::make_unique<UiHistory>(*this);
    author::ReadArchive in = author::read_omui(read(file));
    now_ = std::make_shared<author::Archive>(std::move(in.archive));
    const auto problem = std::ranges::find_if(in.findings.list, [](const ui::Finding& f) { return f.severity != ui::Finding::Severity::kInfo; });
    if (problem != in.findings.list.end()) message = "Opened with problems: " + problem->message;
}

std::uint64_t UiDocument::next_serial() {
    static std::atomic<std::uint64_t> last = 0;
    return ++last;
}

std::string UiDocument::title() const {
    const std::string& name = now_->manifest.display_name;
    if (name.find_first_not_of(" \t\r\n") != std::string::npos) return name;
    return path().empty() ? id() : to_utf8(path().filename());
}

author::Archive UiDocument::stamped() const {
    author::Archive a = *now_;
    if (stamps) {
        for (auto& [entry, bytes] : stamps(*this)) {
            if (bytes) a.editor.insert_or_assign(entry, *bytes);
            else a.editor.erase(entry);
        }
    }
    return a;
}

std::string UiDocument::bytes() const {
    try {
        return author::write_omui(stamped());
    } catch (const ui::FormatError& e) {
        throw std::runtime_error(first_reason(e));
    }
}

SaveResult UiDocument::save(bool over, std::string* error) {
    std::string why;
    const fs::path file = path();
    if (file.empty()) {
        const fs::path to = home ? home(*this, &why) : fs::path{};
        if (!to.empty()) return save_as(to, error);
        if (error) *error = why;
        return why.empty() ? SaveResult::nowhere : SaveResult::failed;
    }
    std::error_code ec;
    const SaveResult r = Document::save(over || !fs::exists(file, ec), &why);
    if (error) *error = why;
    return written(r, file, error);
}

SaveResult UiDocument::save_as(const fs::path& file, std::string* error) {
    fs::path to = file;
    if (lower(to_utf8(to.extension())) != ".omui") to += ".omui";
    std::string why;
    const SaveResult r = Document::save_as(to, &why);
    if (error) *error = why;
    return written(r, to, error);
}

SaveResult UiDocument::written(SaveResult r, const fs::path& file, std::string* error) {
    if (r == SaveResult::saved) {
        if (author::Archive now = stamped(); now.editor != now_->editor) {
            now_ = std::make_shared<const author::Archive>(std::move(now));
            revision_++;
        }
        if (on_saved) on_saved(*this);
    } else if (error) {
        *error = r == SaveResult::changed ? "Not saved: " + to_utf8(file.filename()) + " changed on disk since it was opened (reopen it to see that version, or Save As over it to replace it)"
                                          : "Not saved: " + *error;
    }
    return r;
}

bool UiDocument::selected(std::string_view key) const { return std::ranges::find(selection_, key) != selection_.end(); }

void UiDocument::select(Keys keys) {
    selection_.clear();
    for (std::string& k : keys) {
        if (!selected(k)) selection_.push_back(std::move(k));
    }
}

void UiDocument::toggle(const std::string& key) {
    if (std::erase(selection_, key) == 0) selection_.push_back(key);
}

void UiDocument::add_to_selection(const std::string& key) {
    std::erase(selection_, key);
    selection_.push_back(key);
}

void UiDocument::prune_selection(const std::function<bool(const std::string&)>& there) {
    std::erase_if(selection_, [&](const std::string& k) { return !there(k); });
}

void UiDocument::take(const ArchivePtr& archive, const Keys& selection) {
    if (archive != now_) {
        now_ = archive;
        revision_++;
    }
    select(selection);
    prune_selection([&](const std::string& k) { return find(root(), head_of(k)) != nullptr; });
}

bool UiDocument::execute(const Command& command) {
    Edit edit(*now_, selection_, folder());
    try {
        command.apply(edit);
    } catch (const std::exception& e) {
        edit.take_back_writes();
        message = dynamic_cast<const Refused*>(&e) != nullptr ? e.what() : command.label + " failed: " + reason(e);
        return false;
    }
    message.clear();
    author::infer_features(edit.doc);
    if (same(edit.doc, *now_) && edit.asset_edits.empty()) {
        if (edit.selection != selection_) take(now_, edit.selection);
        return true;
    }

    UiHistory& h = steps();
    const auto after = std::make_shared<const author::Archive>(std::move(edit.doc));
    const UiHistory::StepPtr last = h.undo_.empty() ? nullptr : h.undo_.back();
    if (!command.merge_key.empty() && h.merging_ && last && last->merge_key == command.merge_key && last->serial != h.saved_ && edit.asset_edits.empty() &&
        last->asset_edits.empty()) {
        auto merged = std::make_shared<UiHistory::Step>(*last);
        merged->after = after;
        merged->selection_after = edit.selection;
        h.undo_.back() = std::move(merged);
    } else {
        h.undo_.push_back(std::make_shared<UiHistory::Step>(
            UiHistory::Step{h.next_++, command.label, now_, after, selection_, edit.selection, std::move(edit.asset_edits), command.merge_key}));
        while (h.undo_.size() > UiHistory::kMost) {
            h.base_ = h.undo_.front()->serial;
            h.undo_.pop_front();
        }
    }
    h.redo_.clear();
    h.merging_ = true;
    take(after, edit.selection);
    return true;
}

UiHistory::Checkpoint UiDocument::checkpoint() const {
    const UiHistory& h = steps();
    return {h.undo_.empty() ? nullptr : h.undo_.back(), {h.redo_.begin(), h.redo_.end()}};
}

bool UiDocument::roll_back(const UiHistory::Checkpoint& to) {
    UiHistory& h = steps();
    const auto top = [&] { return h.undo_.empty() ? nullptr : h.undo_.back(); };
    if (top() == to.top) return false;
    std::vector<UiHistory::StepPtr> gone;
    while (!h.undo_.empty() && top() != to.top) {
        const UiHistory::StepPtr s = top();
        try {
            take_back(s->asset_edits, folder());
        } catch (const std::exception& e) {  // all or nothing: the steps and the files go on describing the same
            for (std::size_t i = gone.size(); i-- > 0;) {
                for (const author::AssetEdit& a : gone[i]->asset_edits) try_write(a, folder(), false);
                h.undo_.push_back(gone[i]);
            }
            message = "Cannot retract " + s->label + " (nothing was retracted): " + e.what();
            return false;
        }
        h.undo_.pop_back();
        gone.push_back(s);
    }
    h.redo_.assign(to.redo.begin(), to.redo.end());
    h.merging_ = false;
    message = "Rolled back " + gone.back()->label + " (the run that made it failed)";
    take(gone.back()->before, gone.back()->selection_before);
    return true;
}

}  // namespace mason::editor::uidoc
