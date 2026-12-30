#include "agent/animation_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/agent/document_desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::AnimationDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    DocumentSet& documents() override { return *editor_.animations().documents(); }
    const Contributions& known() const override { return editor_.known(); }
    fs::path project() const override { return project_folder(editor_); }
    bool busy() const override { return somebody_drags(editor_, AnimationWorkspace::kId); }
    void show() override { bring_forward(editor_, AnimationWorkspace::kId); }
    void saved(const Document& d) override { editor_.saving().on_saved(d); }

    AnimationPlayer& player(AnimationDocument& a) override { return static_cast<OpenAnimation&>(a).player; }
    std::shared_ptr<AnimationDocument> make(const AnimationDocument::Source& source, const fs::path& model) override {
        return std::make_shared<OpenAnimation>(source, model, project(), known());
    }

private:
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::AnimationDesk> animation_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
