// Exporting an FX document: as it is (.omfx), or in a game's own container (FxContainer in plugin/contributions.hpp), to a file
// somebody picks or right into the game's resources. Without a window; app/fx_export_window shows it, and #9's tool calls it.
#pragma once

#include "fx/names.hpp"
#include "plugin/contributions.hpp"

#include <optional>

namespace mason::editor::fx {

// What is exported: the document with the picture files its effects name beside it, or by their whole path, put into it.
struct ExportSource {
    omfx::Document document;
    std::vector<std::string> missing;  // textures whose file is not there, or is no picture; they stay names
};
ExportSource export_source(omfx::Document document, const fs::path& folder);

struct ExportFormat {
    std::string id, title, name, extension;
    std::optional<FxContainer> container;  // none: the engine's own format
    bool deploys() const { return container && !container->folder.empty(); }
};

// Whether a game's runtime would play it: everything compiled, and every picture in it decoded. Throws std::runtime_error.
void check_export(const omfx::Document& document);
// "<id>.<ending>", of what a file name can have. Throws std::invalid_argument for an id that looks like it had another ending.
std::string export_file_name(const ExportFormat& format, const std::string& id);

class FxExporter {
public:
    FxExporter(const Contributions& known, const GameTargets& targets) : known_(known), targets_(targets) {}

    std::vector<ExportFormat> formats() const;  // the engine's own, then those of the plugins

    // What would be written, or why this format cannot carry it. Throws std::runtime_error for a document that does not work.
    struct Plan {
        ExportFormat format;
        std::string file_name;
        std::string bytes;
        std::vector<std::string> problems;
        bool ok() const { return problems.empty(); }
    };
    Plan plan(const ExportFormat& format, const omfx::Document& document) const;

    // Where files of a format go in the game's resources, or why they cannot now.
    struct Deployment {
        bool possible = false;
        fs::path folder;
        std::string reason;
    };
    Deployment deployment(const ExportFormat& format) const;

    static void write(const Plan& plan, const fs::path& file);  // throws std::runtime_error
    struct Deployed {
        fs::path file;
        bool written = false;   // false too when the same was there already
        bool conflict = false;  // something else is there, and `over` was not said
    };
    Deployed deploy(const Plan& plan, bool over) const;  // throws std::runtime_error

private:
    const Contributions& known_;
    const GameTargets& targets_;
};

// The state of the "Export FX" window: the document, the format, what plugins keep in it, and how the last export went.
class FxExport {
public:
    FxExport(const Contributions& known, const GameTargets& targets) : known_(known), exporter_(known, targets) {}

    // notes: shown above it all. It prefers a format that can be deployed now: a game's own.
    void open(omfx::Document document, std::vector<std::string> notes);
    void close();
    bool is_open() const { return source_.has_value(); }
    const std::string& id() const { return source_->system.name; }
    const std::vector<std::string>& notes() const { return notes_; }

    std::vector<ExportFormat> formats() const { return exporter_.formats(); }
    std::optional<ExportFormat> format() const;
    int selected() const { return selected_; }
    void select(int index);
    std::string file_name() const;  // throws like export_file_name
    FxExporter::Deployment deployment() const;

    // What a game keeps in an FX (assetSections for "omfx"): a tab each. It goes into what is exported, not into the open document.
    struct Section {
        std::string id, title, key;  // key: of the document's extensions
        int order = 0;
        Schema schema;
        Value value;
        bool there = false;  // it is in the document, or somebody changed it: else nothing of it is written
    };
    std::vector<Section>& sections() { return sections_; }
    omfx::Document document() const;  // with all of them

    void export_to(const fs::path& file);
    void deploy();
    // A deploy that would replace something else waits for an answer.
    bool has_conflict() const { return conflict_.has_value(); }
    const fs::path& conflict_file() const { return conflict_file_; }
    void resolve_conflict(bool replace);

    const std::string& message() const { return message_; }
    bool failed() const { return failed_; }

private:
    std::optional<FxExporter::Plan> plan_or_report();
    void deploy(FxExporter::Plan plan, bool over);
    void report(std::string text, bool error);

    const Contributions& known_;
    FxExporter exporter_;
    std::optional<omfx::Document> source_;
    std::vector<std::string> notes_;
    std::vector<Section> sections_;
    int selected_ = 0;
    std::optional<FxExporter::Plan> conflict_;
    fs::path conflict_file_;
    std::string message_;
    bool failed_ = false;
};

}  // namespace mason::editor::fx
