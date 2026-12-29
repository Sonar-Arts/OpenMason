// The properties of the chosen node and the values of its inputs that nothing leads to, or a comment's text and colour. Java: GraphInspectorPanel.
#pragma once

#include "app/uidoc/graph_state.hpp"
#include "graph_kinds.hpp"

namespace mason::editor::uiwork {

class GraphInspector {
public:
    void draw(GraphState& st);

private:
    void comment(GraphState& st, const author::GraphComment& c);
    void property(GraphState& st, const author::GraphNode& n, const author::PropSpec& p);
    void parameters(GraphState& st, const author::GraphNode& n, const std::string& prop, const ui::Value* now);  // rows of a name and a type
    void names(GraphState& st, const author::GraphNode& n, const std::string& prop, const ui::Value* now);
    void inputs(GraphState& st, const author::GraphNode& n);

    CommitFields fields_;
};

}  // namespace mason::editor::uiwork
