// The behaviour graphs of a document while they are edited in their window: a copy of it, with one history for all its graphs. What an edit does
// is the native graph editor's (native/ui_author graph_editor.hpp); here is the document around. The document that is open gets the copy by
// replace_graphs() (document_commands.hpp). Java: ui/graph/edit/GraphEditor.
#pragma once

#include "graph_editor.hpp"
#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

class GraphSession {
public:
    using Editor = author::GraphEditor;
    static constexpr std::size_t kMost = 200;  // steps

    // Without a graph of that name an empty one is there to begin with: no step and no edit (see edited()). `source`: the components and shared scripts
    // graphs see. Throws std::invalid_argument for a name that no graph can have.
    GraphSession(ArchivePtr document, std::string graph, author::DocumentSource source = {});
    GraphSession(const GraphSession&) = delete;
    GraphSession& operator=(const GraphSession&) = delete;

    const std::string& graph_id() const { return id_; }
    const ArchivePtr& document() const { return now_; }  // with every edit
    ArchivePtr edited() const;                           // the same for its document: without the graph to begin with while nothing is in it
    const author::Graph& graph() const { return now_->graphs.at(id_); }
    const author::GraphLayout& layout() const { return ask().layout; }
    bool unsaved() const { return now_ != saved_; }
    void mark_saved();  // edited() is in the document

    // `body` is "" for the event graph, else a function. One that is not there throws std::invalid_argument.
    bool has_body(std::string_view body) const;
    const std::vector<author::GraphNode>& nodes(std::string_view body) const;
    const std::vector<author::GraphEdge>& edges(std::string_view body) const;
    const author::GraphNode* node(std::string_view body, std::string_view id) const;  // null: not there
    std::vector<author::GraphGroup> groups_of(std::string_view body, std::string_view node) const;
    author::Ports ports_of(std::string_view body, const author::PaletteEntry& entry) const;  // that its node would have

    const Editor& ask() const;  // for its questions
    // edit([&](GraphSession::Editor& e) { return e.connect(...); }) does one edit, as one step. Those with the same `merge` in a row are one,
    // until end_drag(); "": never. When it throws, nothing happened.
    template <typename Fn>
    auto edit(Fn&& fn, const std::string& merge = {}) {
        Editor e = ask();
        if constexpr (std::is_void_v<std::invoke_result_t<Fn&, Editor&>>) {
            fn(e);
            take(e, merge);
        } else {
            auto answer = fn(e);
            take(e, merge);
            return answer;
        }
    }
    void end_drag();
    // Goes on with another graph of the document. Making one that is not there is a step.
    void switch_graph(const std::string& id);

    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    bool undo();  // back to the graph the step was made in
    bool redo();
    std::string undo_label() const { return undo_.empty() ? "" : undo_.back().label; }
    std::string redo_label() const { return redo_.empty() ? "" : redo_.back().label; }

    const std::vector<author::GraphDiagnostic>& diagnostics() const;  // errors first
    author::CompiledGraph compile(bool debug) const;
    // "Convert to script": the Lua as a new module of the document. Its errors when it has any: then nothing happened. Throws
    // std::invalid_argument for a name that is taken or none.
    std::vector<author::GraphDiagnostic> convert_to_script(const std::string& module);

private:
    struct Step {  // it knows which graph was open before and after it
        std::string label;
        ArchivePtr before, after;
        std::string merge, graph_before, graph_after;
    };
    void take(Editor& e, const std::string& merge);
    void push(std::string label, ArchivePtr next, const std::string& merge, const std::string& graph_after);
    const author::GraphEnvironment& environment() const;

    std::string id_, begun_;  // begun_: the graph to begin with, "" when the document had it
    author::DocumentSource source_;
    ArchivePtr now_, saved_;
    std::deque<Step> undo_, redo_;

    // Read again when they are of another document or graph.
    mutable ArchivePtr env_of_, editor_of_, checked_;
    mutable std::string editor_graph_, checked_graph_;
    mutable std::optional<author::GraphEnvironment> env_;
    mutable std::optional<Editor> editor_;
    mutable std::vector<author::GraphDiagnostic> diagnostics_;
};

std::string to_text(author::GraphDiagnostic const& d, std::string_view graph);  // "ERROR MISSING_ELEMENT behaviors#print.message: ..."
std::string_view severity_name(const author::GraphDiagnostic& d);               // "ERROR", "WARNING", "INFO"

}  // namespace mason::editor::uidoc
