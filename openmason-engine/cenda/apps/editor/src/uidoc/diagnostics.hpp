// Everything that is known to be wrong with a document, for the Diagnostics panel: its format, its assets, how it runs, what it
// refers to, and its scripts.
#pragma once

#include "style.hpp"
#include "uidoc/project.hpp"

namespace mason::editor::uidoc {

struct Trouble {
    enum class Severity { error, warning, info } severity = Severity::error;
    enum class Source { format, assets, runtime, references, script, preview } source = Source::format;
    std::string element = {};  // its key, to select; "": none
    std::string message = {}, detail = {};
    int line = 0;         // in a script
    std::string script = {};  // its id; "": none
};

// The preview of the document that runs, as far as it is asked here.
struct Running {
    std::uint64_t instance = 0;  // another one, when it was opened anew (Screen::serial)
    std::vector<ui::Diagnostic> diagnostics = {};
    std::function<bool(const std::string& key)> has_element = {};
};

class Diagnostics {
public:
    explicit Diagnostics(const ProjectContext& project) : project_(project) {}
    // Worked out again for another state of the document, or another instance. `running`: null when it does not run.
    const std::vector<Trouble>& of(const ArchivePtr& doc, const Running* running);
    void invalidate() { known_for_ = nullptr; }  // what runs reported anew

private:
    const ProjectContext& project_;
    ArchivePtr known_for_;
    std::uint64_t instance_ = 0;
    std::vector<Trouble> known_;
};

std::string element_at(const author::Archive& doc, std::string_view pointer);  // "/root/children/1/..." -> the element's id; "": none

}  // namespace mason::editor::uidoc
