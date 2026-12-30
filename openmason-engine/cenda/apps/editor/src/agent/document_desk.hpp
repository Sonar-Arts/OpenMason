// A workspace whose documents tools open, edit and save, whatever is in them: animations, graphs, characters.
//
// Several can be open, and tools work on the one in front. What they open comes beside it, so nothing is lost; closing one refuses
// while it is unsaved.
#pragma once

#include "agent/services.hpp"
#include "core/document.hpp"
#include "plugin/contributions.hpp"

namespace mason::editor::agent {

class DocumentDesk {
public:
    virtual ~DocumentDesk() = default;

    virtual DocumentSet& documents() = 0;
    virtual const Contributions& known() const = 0;
    virtual fs::path project() const = 0;  // its folder, where files a document names may lie; empty: none
    virtual bool busy() const { return false; }  // somebody holds a drag: nothing else may edit now
    virtual void show() {}                       // brings the workspace forward
    virtual void saved(const Document&) {}       // its file was written

    std::shared_ptr<Document> front();  // null: nothing is open
    std::shared_ptr<Document> with_file(const fs::path& file);
    // It comes to the front. discard: the one that is there, and one that has the same file, are closed as they are.
    void put(std::shared_ptr<Document> d, bool discard);
    void bring(const Document& d);

protected:
    virtual void add(std::shared_ptr<Document> d) { documents().add(std::move(d)); }
};

// What a group of tools calls its documents.
struct DocumentWords {
    const char *none, *busy, *save;  // "no animation is open: ..", "an animation", "anim_save"
    std::string_view kind;           // of its files, to write
    const char* called;              // "Animation", in the Save Sheet
};

// Throw Refusal. To edit: also while somebody holds a drag.
void need_free(DocumentDesk& desk, const DocumentWords& words);
void need_saved(const Document& d, const std::string& name, const DocumentWords& words);
// The one that has this file open, in front; null when it is to be read: there is none, or discard.
std::shared_ptr<Document> open_already(DocumentDesk& desk, const fs::path& file, bool discard);

Value closed(DocumentDesk& desk, const DocumentWords& words, const std::function<std::string(const Document&)>& name, bool discard);

// Where its file is, to `path`, or where somebody chooses. `name` is what it is called; what goes with the answer comes from `more`, which
// is asked before anything is written. On a tool's thread.
Value save_document(const Services& s, DocumentDesk& desk, const DocumentWords& words, const std::function<std::shared_ptr<Document>()>& need,
                    const std::function<std::string(const Document&)>& name, const Value& args, const std::function<Object(const Document&)>& more = {});

}  // namespace mason::editor::agent
