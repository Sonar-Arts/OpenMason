// What stands beside the canvas of a graph: its variables and functions, what is wrong, the debugger, and the Lua it becomes. Java: GraphDataPanel,
// GraphProblemsPanel, GraphDebugPanel, GraphLuaView.
#pragma once

#include "app/uidoc/graph_state.hpp"

namespace mason::editor::uiwork {

class GraphData {
public:
    void draw(GraphState& st);

private:
    void variables(GraphState& st);
    void functions(GraphState& st);
    void signature(GraphState& st, const author::GraphFunction& f, bool inputs);

    CommitFields fields_;
    std::string new_variable_, new_function_;
    ui::ValueType new_type_ = ui::ValueType::kNumber;
};

void draw_graph_problems(GraphState& st);  // a click shows the node
void draw_graph_debug(GraphState& st);     // what waits, breakpoints, what ran

// The Lua as a release has it, with the lines of the chosen node lit.
class GraphLua {
public:
    void draw(const GraphState& st);

private:
    ArchivePtr of_;
    std::string graph_, scrolled_to_;
    author::CompiledGraph compiled_;
    std::vector<std::string> lines_;
    std::vector<author::SourceLine> map_;
};

}  // namespace mason::editor::uiwork
