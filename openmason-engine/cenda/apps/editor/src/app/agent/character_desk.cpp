#include "agent/character_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/agent/document_desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::CharacterDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    DocumentSet& documents() override { return *editor_.characters().documents(); }
    const Contributions& known() const override { return editor_.known(); }
    fs::path project() const override { return project_folder(editor_); }
    bool busy() const override { return somebody_drags(editor_, CharacterWorkspace::kId); }
    void show() override { bring_forward(editor_, CharacterWorkspace::kId); }
    void saved(const Document& d) override { editor_.saving().on_saved(d); }

    std::shared_ptr<CharacterDocument> make(const fs::path& file) override { return std::make_shared<OpenCharacter>(file, project(), known()); }

private:
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::CharacterDesk> character_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
