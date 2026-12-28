// An animation graph: an .omanimgraph, and the engine's undo history for it. The Animation Graph workspace edits through it.
//
// The rules are the engine's (cenda/anim_graph_edit.h): an edit is a list of its operations, which omformat/omanimgraph_edit.hpp
// describes. A graph may be saved while it still has errors.
#pragma once

#include "core/document.hpp"
#include "core/value.hpp"
#include "model/handle.hpp"

#include "cenda/anim_graph_edit.h"

#include <map>

namespace mason::editor {

// A graph as it is after an edit.
struct GraphState {
    struct Input {
        std::string at;            // what the operations call it: "sample:0", "state:run", "layer:1", "base", "source"
        std::string label, child;  // child "": nothing is connected
    };
    struct Node {
        std::string id, type, title;
        double x = 0, y = 0;  // its corner
        std::vector<Input> inputs;
        int errors = 0;
        bool grows() const { return type != "clip" && type != "slot"; }  // takes one more input
    };
    struct State {
        std::string name, node;
        bool conduit = false;
        double x = 0, y = 0;  // its middle
    };
    struct Transition {
        std::string from, to, label;  // from "*": any state
    };
    struct Machine {
        std::string id, entry;
        std::vector<State> states;
        std::vector<Transition> transitions;
        const State* state(std::string_view name) const;
    };
    struct Problem {
        std::string severity, node, subject, message;  // severity: "error", "warning", "info"
    };

    Value file;  // the content of the file: what an inspector shows
    std::vector<Node> nodes;
    std::vector<Machine> machines;
    std::vector<Problem> problems;
    bool valid = false;  // no errors: it can play
    // What it is tried out with (the file's editor.preview).
    std::string character;
    std::map<std::string, std::string> clips;  // slot -> "model:<clip of the character's model>" or "file:<path>"

    const Node* node(std::string_view id) const;
    const Machine* machine(std::string_view id) const;
    const Value& member(std::string_view list, std::string_view name) const;  // of "nodes", "parameters", "masks"; null: none
    std::string root() const { return file["root"].as_string(); }
};

// One of the engine's operations: what it is, what it is about, and what becomes of that.
Value operation(const char* what, Object members, Object more = {});

class GraphDocument : public Document {
public:
    static constexpr std::string_view kExtension = ".omanimgraph";

    // Opens a file; "" starts an empty graph. Throws std::runtime_error.
    explicit GraphDocument(const fs::path& file);

    // Never null. It stays as it is when the graph changes; the next call then gives another one.
    std::shared_ptr<const GraphState> state() const;

    // One step to undo, all of them or, with std::runtime_error, none. Steps in a row with the same merge_key are one, until
    // seal().
    void edit(const std::string& label, const std::string& merge_key, Array operations);
    void seal() { cg_doc_seal(doc_.get()); }

    // The edits that are more than an operation. They return the name they gave.
    std::string add_node(const std::string& type, double x, double y);
    std::string add_state(const std::string& machine, bool conduit, double x, double y);
    void set_character(const std::string& path);                       // "" takes it away
    void set_clip(const std::string& slot, const std::string& source);  // as GraphState::clips; "" takes it away

    Handle<cg_graph, cg_graph_destroy> compile() const;  // null while it has errors

    std::string title() const override;
    std::string_view type() const override { return "omanimgraph"; }
    // As it was read, to the byte, while nothing in it differs from that.
    std::string bytes() const override;

private:
    void set_preview(const std::string& character, const std::map<std::string, std::string>& clips);

    Handle<cg_doc, cg_doc_destroy> doc_;
    std::string read_, read_as_;  // the file, and how the engine writes the same graph

    mutable std::shared_ptr<const GraphState> state_;
    mutable std::int64_t revision_ = 0;
};

}  // namespace mason::editor
