// The row above the panels of a workspace with documents, as the Java editor's have it: buttons for the file and its history, then what
// is open. The tabs of the documents are above it (document_tabs.hpp).
#pragma once

#include "app/save_flow.hpp"

namespace mason::editor {

// What the buttons do, given by the editor.
struct HeaderActions {
    std::function<void(const char* command)> run;  // one of its commands
    std::function<void()> open;                    // asks for a file of the workspace's own type
};

// Draws as it is called, everything in one row.
class DocumentHeader {
public:
    DocumentHeader(const Document* front, const HeaderActions& actions) : front_(front), actions_(actions) {}
    bool button(const char* label, const std::string& tip = {}, bool enabled = true);
    void files();         // Open... Save Save As... |
    void history();       // Undo Redo
    void divide();
    void reset_layout();
    void about(const std::string& text);  // dim, at the end

private:
    void next();
    const Document* front_;
    const HeaderActions& actions_;
    bool first_ = true;
};

// "name  -  file.omchar *", or "(unsaved)" for the file.
std::string header_text(const Document& d, const std::string& name);

}  // namespace mason::editor
