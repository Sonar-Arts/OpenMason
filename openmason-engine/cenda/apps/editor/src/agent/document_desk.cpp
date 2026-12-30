#include "agent/document_desk.hpp"

#include "agent/args.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

std::shared_ptr<Document> shared(DocumentSet& all, const Document* d) {
    const auto it = std::ranges::find(all.all(), d, &std::shared_ptr<Document>::get);
    return it == all.all().end() ? nullptr : *it;
}

}  // namespace

std::shared_ptr<Document> DocumentDesk::front() { return shared(documents(), documents().active()); }
std::shared_ptr<Document> DocumentDesk::with_file(const fs::path& file) { return shared(documents(), documents().find(file)); }

void DocumentDesk::put(std::shared_ptr<Document> d, bool discard) {
    if (discard) {
        documents().close(documents().active());
        if (!d->path().empty()) documents().close(documents().find(d->path()));
    }
    add(std::move(d));
    show();
}

void DocumentDesk::bring(const Document& d) {
    documents().activate(&d);
    show();
}

void need_free(DocumentDesk& desk, const DocumentWords& words) {
    if (desk.busy()) throw Refusal("busy: somebody is dragging in " + std::string(words.busy) + " — try again when it is done");
}

void need_saved(const Document& d, const std::string& name, const DocumentWords& words) {
    if (d.unsaved()) throw Refusal("'" + name + "' has unsaved changes: " + words.save + " it, or pass discard:true");
}

std::shared_ptr<Document> open_already(DocumentDesk& desk, const fs::path& file, bool discard) {
    auto d = discard ? nullptr : desk.with_file(file);
    if (d) desk.bring(*d);
    return d;
}

Value closed(DocumentDesk& desk, const DocumentWords& words, const std::function<std::string(const Document&)>& name, bool discard) {
    const auto d = desk.front();
    if (!d) return Object{{"ok", true}, {"closed", false}};
    if (!discard) need_saved(*d, name(*d), words);
    need_free(desk, words);
    desk.documents().close(d.get());
    return Object{{"ok", true}, {"closed", true}};
}

Value save_document(const Services& s, DocumentDesk& desk, const DocumentWords& words, const std::function<std::shared_ptr<Document>()>& need,
                    const std::function<std::string(const Document&)>& name, const Value& args, const std::function<Object(const Document&)>& more) {
    const auto path = text_of(args, "path");
    const bool prompt = flag_or(args, "prompt", false), overwrite = flag_or(args, "overwrite", false);
    std::shared_ptr<Document> d;
    std::string called;
    fs::path own;
    Object also;
    s.main.run([&] {
        d = need();
        called = name(*d);
        own = d->path();
        if (more) also = more(*d);
    });
    const bool in_place = !path && !prompt && !own.empty();
    const FileWriter::Write write = [&](const fs::path& to) {
        std::string error;
        const SaveResult r = in_place ? d->save(overwrite, &error) : d->save_as(to, &error);
        if (r == SaveResult::changed) throw std::runtime_error(to_utf8(to.filename()) + " was changed on disk after it was opened here — pass overwrite:true to replace it");
        if (r != SaveResult::saved) throw std::runtime_error(error.empty() ? "it could not be written" : error);
        desk.saved(*d);
        return true;
    };
    const WriteKind& kind = core_write_kind(words.kind);
    const std::string file = called + kind.extension;
    const WriteOutcome out = in_place ? s.files.save_in_place(own, write)
                                      : s.files.save({.kind = kind, .path = path ? path : prompt ? std::nullopt : std::optional(file), .prompt = prompt, .overwrite = overwrite, .name = file,
                                                      .details = {std::string(words.called) + " " + called + (words.kind == "omanimgraph" ? "" : " (" + kind.extension + ")")}},
                                                     write);
    if (!out.ok) return out.value();
    Object answer{{"ok", true}, {"saved", out.path}, {"promptedUser", out.prompted.value_or(false)}};
    std::ranges::move(also, std::back_inserter(answer));
    return answer;
}

}  // namespace mason::editor::agent
