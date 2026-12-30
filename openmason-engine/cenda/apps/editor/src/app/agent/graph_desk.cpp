#include "agent/graph_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/agent/document_desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::GraphDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    DocumentSet& documents() override { return *editor_.graphs().documents(); }
    const Contributions& known() const override { return editor_.known(); }
    fs::path project() const override { return project_folder(editor_); }
    bool busy() const override { return somebody_drags(editor_, GraphWorkspace::kId); }
    void show() override { bring_forward(editor_, GraphWorkspace::kId); }
    void saved(const Document& d) override { editor_.saving().on_saved(d); }

    GraphPreview& preview(GraphDocument& g) override {
        // It is told of another project when it is drawn, which may not have happened yet.
        if (const fs::path folder = project(); g.project() != folder) g.set_project(folder);
        return static_cast<OpenGraph&>(g).preview;
    }
    void hold(GraphDocument& g) override { static_cast<OpenGraph&>(g).playing = false; }

    std::shared_ptr<GraphDocument> make(const fs::path& file) override { return still(std::make_shared<OpenGraph>(file, project(), known())); }
    std::shared_ptr<GraphDocument> make(const GraphDocument::New& start) override { return still(std::make_shared<OpenGraph>(start, project(), known())); }

private:
    static std::shared_ptr<GraphDocument> still(std::shared_ptr<OpenGraph> g) {
        g->playing = false;
        return g;
    }
    void add(std::shared_ptr<Document> d) override { editor_.graphs().add(std::static_pointer_cast<OpenGraph>(std::move(d))); }

    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::GraphDesk> graph_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
