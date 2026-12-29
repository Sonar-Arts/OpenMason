// The behaviour graphs of a document, in a window of their own beside the panels: canvas, inspector, data, problems, debugger, Lua. It works on a copy, and
// its Save makes one step of the document. Java: GraphEditorWindow, and what UiEditorWorkspace does with it.
#pragma once

#include "app/uidoc/graph_canvas.hpp"
#include "app/uidoc/graph_inspector.hpp"
#include "app/uidoc/graph_panels.hpp"
#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

class GraphWindow {
public:
    static constexpr const char* kId = "###uiGraphEditor";
    explicit GraphWindow(Shared& shared) : s_(shared) {}
    void open();   // on the document in front
    void close();  // and forget what is in it
    void draw();
    const UiDocument* document() const { return st_ ? doc_.lock().get() : nullptr; }  // whose graphs it shows; null: it is closed
    bool unsaved() const { return st_ && st_->session->unsaved(); }  // edits its document does not have yet
    std::string apply();                                              // puts them there. "" when there are none or it worked, else why not
    std::function<void(const std::string& element)> jump;             // to an element a node names
    std::function<void()> save_document;  // the one it shows, which has no file yet, in the workspace's own way; that applies the edits first

    GraphState* state() { return st_ ? &*st_ : nullptr; }  // null: nothing is open
    const GraphCanvas& canvas() const { return canvas_; }

private:
    void follow();  // the document, where it changed
    author::DocumentSource source();
    std::string save();
    bool is_open(const UiDocumentPtr& d) const;

    void toolbar();
    void main_area();
    void side();
    void status();
    void dialogs();
    void new_graph_dialog();
    void convert_dialog();
    void show_graph();  // another one than before

    Shared& s_;
    std::weak_ptr<UiDocument> doc_;
    std::uint64_t revision_ = 0;  // of the document, as far as this window knows it
    ArchivePtr base_;             // what the copy started from, or was last written as: what others changed since is kept
    std::optional<GraphState> st_;
    std::string shown_;  // the graph on the canvas: undoing may lead back to another

    GraphCanvas canvas_;
    GraphInspector inspector_;
    GraphData data_;
    GraphLua lua_;
    bool visible_ = false, focused_ = false, show_lua_ = false;
    float side_width_ = 340;
    std::string new_graph_, module_, message_;
    std::vector<std::string> convert_errors_;
    const char* dialog_ = nullptr;  // to open
};

}  // namespace mason::editor::uiwork
