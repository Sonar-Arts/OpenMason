// The Animation Graph workspace, as tools see it.
#pragma once

#include "agent/document_desk.hpp"
#include "model/graph_preview.hpp"

namespace mason::editor::agent {

class GraphDesk : public DocumentDesk {
public:
    // What is in front there, or null. Its history is what undo steps through.
    std::shared_ptr<GraphDocument> graph() { return std::static_pointer_cast<GraphDocument>(front()); }
    // How it plays there; it may not have seen the last edit yet (follow). skin() and world() are the pose of its last step.
    virtual GraphPreview& preview(GraphDocument& g) = 0;
    // From now on it only moves when a tool steps it, until somebody lets it play again.
    virtual void hold(GraphDocument& g) = 0;

    // One of these that is not open yet (put), and does not play. Throws std::runtime_error.
    virtual std::shared_ptr<GraphDocument> make(const fs::path& file) = 0;
    virtual std::shared_ptr<GraphDocument> make(const GraphDocument::New& start) = 0;
};

}  // namespace mason::editor::agent
