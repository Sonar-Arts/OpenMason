#include "agent/model_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::ModelDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    std::shared_ptr<MeshDocument> model() override {
        const OpenMesh* const m = models().active();
        for (const auto& d : models().model_documents().all()) {
            if (d.get() == m) return std::static_pointer_cast<MeshDocument>(d);
        }
        return nullptr;
    }
    bool busy() override { return models().working(); }

    Choice choice() override {
        const OpenMesh* const m = models().active();
        return m ? Choice{m->parts, m->bone, m->socket} : Choice{};
    }
    void choose(const Choice& c) override {
        OpenMesh* const m = models().active();
        if (!m) return;
        m->parts = c.parts, m->bone = c.bone, m->socket = c.socket;
        m->forget_gone();
    }
    ShapePreview* preview() override {
        OpenMesh* const m = models().active();
        return m ? &m->preview : nullptr;
    }

    void create() override {
        show();
        models().create();
    }
    bool open(const fs::path& file, std::string* error) override {
        show();
        // Open already: it comes to the front as it is. Another program wrote the file, and nothing here is unsaved: read again.
        DocumentSet& all = *models().document_sets().front();
        if (const Document* const there = all.find(file); there && !there->unsaved() && there->changed_on_disk()) all.close(there);
        return models().open_file(file, error);
    }
    bool create(const std::string& name, std::string_view omo, std::string* error) override {
        show();
        return models().create(name, omo, true, error);
    }
    void saved(const MeshDocument& d) override {
        if (editor_.saving().on_saved) editor_.saving().on_saved(d);
    }

private:
    MeshWorkspace& models() { return editor_.models(); }
    void show() {
        editor_.leave_hub();
        editor_.workspaces().open(MeshWorkspace::kId);
        models().bring_forward(MeshWorkspace::Center::model);
    }
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::ModelDesk> model_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
