// What the parts of the graphs' window share: the copy that is edited, the body on the canvas, what is chosen there, where each body is looked at, and
// the graphs that run in the preview. Java: GraphEditorState, CommitField.
#pragma once

#include "app/ui.hpp"
#include "uidoc/graph_view.hpp"
#include "uidoc/screen.hpp"

namespace mason::editor::uiwork {

using namespace uidoc;
using Graphs = GraphSession::Editor;                 // edits and questions
using GraphCamera = mason::editor::CanvasView;  // not the one of the designer

struct GraphState {
    explicit GraphState(std::unique_ptr<GraphSession> of) : session(std::move(of)) {}

    std::unique_ptr<GraphSession> session;
    std::string body;               // "" is the event graph, else a function
    Keys chosen;                    // nodes, each once
    std::string comment;            // a chosen one
    std::string status;             // the line below, until something else is
    bool frame_all = true;          // all of the body, with the next picture
    std::string frame_node;         // this node
    std::function<void(const std::string& element)> jump = [](const std::string&) {};

    // Of the preview, for this frame. Null: no graphs run.
    Screen* running = nullptr;
    Screen::GraphDebug debug;
    double time = 0;

    const std::string& graph() const { return session->graph_id(); }
    const Graphs& ask() const { return session->ask(); }
    GraphCamera& view();  // of the body; one that is seen for the first time is framed

    bool is_chosen(std::string_view node) const;
    void add(const std::string& node);
    std::string only() const { return chosen.size() == 1 ? chosen.front() : ""; }
    Graphs::Ids chosen_set() const { return {chosen.begin(), chosen.end()}; }
    void choose_only(const std::string& node);
    void jump_to(const std::string& in, const std::string& node);  // shows it, and chooses it
    void show_body(const std::string& function);
    // Of the copy. A function that is not there any more is not shown either.
    void undo();
    void redo();

    std::string place(const std::string& node) const;  // as the debugger names it: "behaviors#print", "behaviors#fn:twice/print"
    bool has_breakpoint(const std::string& node) const { return running != nullptr && debug.breakpoints.contains(place(node)); }
    void toggle_breakpoint(const std::string& node);

    // Another graph or copy: what is not there any more is not chosen either.
    void rebound(bool keep_views);

private:
    void leave_lost_body();

    std::map<std::string, GraphCamera> views_;
    Names framed_;
};

// Text fields that count when they are left or Enter is pressed, so that typing is one step. What the document has shows again whenever it changes.
class CommitFields {
public:
    // id: unique in the window. What was typed, once it counts.
    std::optional<std::string> text(const std::string& id, const std::string& current, float width);
    void revert(const std::string& id) { typed_.erase(id); }

private:
    struct Typed {
        std::string buffer, shown;
    };
    std::map<std::string, Typed> typed_;
};

void status_line(Tone t, const std::string& text);  // not wrapped
ImU32 packed(Tone t, float alpha);

}  // namespace mason::editor::uiwork
