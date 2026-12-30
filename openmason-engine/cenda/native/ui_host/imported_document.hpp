// A UI document as a game takes it (docs/ui-program/ui-native.md section 6): read from its file, exported by the editor's own export,
// and checked against the host it will run on. It does not change; from any thread.
#pragma once

#include "contracts.hpp"
#include "ui_host/assets_in_use.hpp"

#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>

namespace mason::ui::host {

// A game's packaged content by path; none: no such file. Throws an author::IoFailure for one that cannot be read.
using ReadContent = author::ReadFile;

// Where a game's shared assets are: `folder` + "stonebreak/ui/panel.omt".
struct ContentLayout {
    std::string folder;
    Containers containers = {};

    author::Sources sources(ReadContent read) const;
};

struct MissingFile : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class ImportedDocument {
public:
    // The screen `name` in the content, exported with its shared assets left where they are. Throws MissingFile, or a FormatError when it
    // cannot be read, is not `id`, or the export is blocked.
    static std::shared_ptr<const ImportedDocument> screen(const std::string& name, const std::string& path, const std::string& id, ContentLayout layout, const ReadContent& read);
    // The bytes of an .omui or .sbui. `exported`: as a game ships it, with its own resolution table; else as its author's document.
    static std::shared_ptr<const ImportedDocument> from_bytes(const std::string& bytes, bool exported, ContentLayout layout, const ReadContent& read);
    // The parts of an .omui as archive_from() has them; what a manifest leaves out is that of a new one.
    static std::shared_ptr<const ImportedDocument> from_parts(const Value& parts, bool exported, ContentLayout layout, const ReadContent& read);

    const ArchivePtr& document() const { return document_; }
    const std::shared_ptr<const author::SbuiArchive>& exported() const { return exported_; }  // null: an author's document
    const std::string& id() const { return document_->manifest.document_id; }
    const author::Requirements& needs() const;
    const std::vector<Finding>& findings() const { return findings_; }  // of the export: warnings and notes
    const ContentLayout& layout() const { return layout_; }

    // Pictures its screens showed stay decoded for as long as the document is there: opening it again does not decode them again.
    void keep(const std::vector<TexturePtr>& textures) const;

private:
    ImportedDocument(author::Archive document, bool exported, ContentLayout layout, const ReadContent& read);
    ImportedDocument(author::SbuiArchive exported, ContentLayout layout);

    std::shared_ptr<const author::SbuiArchive> exported_;
    ArchivePtr document_;
    std::vector<Finding> findings_;
    ContentLayout layout_;
    mutable std::mutex lock_;
    mutable std::set<TexturePtr> kept_;
};
using ImportedPtr = std::shared_ptr<const ImportedDocument>;

// A document with the assets one running screen uses.
class RunningDocument {
public:
    RunningDocument(ImportedPtr imported, ReadContent read);
    ~RunningDocument();
    RunningDocument(const RunningDocument&) = delete;
    RunningDocument& operator=(const RunningDocument&) = delete;

    const ImportedDocument& imported() const { return *imported_; }
    AssetsInUse& assets() { return *assets_; }
    // Null: neither the document nor one of its components.
    ArchivePtr by_id(const std::string& document_id);

private:
    ImportedPtr imported_;
    std::unique_ptr<AssetsInUse> assets_;
};

// --- Whether a host can run it ------------------------------------------------------------------------------

// What the host offers, and the contract each of its data roots belongs to.
struct Offer {
    author::HostProfile profile;
    std::function<const std::string*(std::string_view root)> contract_of;  // null: no such root
};
// The host's contracts, providers and features, and every data root the document or a component of it names.
Findings check_activation(RunningDocument& document, const Offer& host);

struct Refusal {
    std::string id;  // of what was refused
    std::vector<Finding> findings;
};
// Everything a screen needs before it opens: activation, then its shared assets, then through the tables and fallbacks it will run with.
std::optional<Refusal> refuse(RunningDocument& document, const Offer& host);
// Activation, and of an export its shared assets: every finding, without stopping at the first that fails.
std::vector<Finding> check_all(RunningDocument& document, const Offer& host);

// --- As the runtime takes it --------------------------------------------------------------------------------

std::shared_ptr<const Document> runtime_document(const author::Archive& a);
// The same as a value (read_document has its form), for a runtime behind an ABI.
Value document_value(const author::Archive& a);

struct GraphCode {
    bool debug = false;      // with the calls of a preview
    const author::SbuiArchive* derived = nullptr;  // an export whose compiled Lua may be used while it still fits
};
// The document's graphs as Lua: [{id, lua, problems: [{severity, node, message}]}].
Value graph_code(const author::Archive& document, const author::DocumentSource& source, const GraphCode& options);

}  // namespace mason::ui::host
