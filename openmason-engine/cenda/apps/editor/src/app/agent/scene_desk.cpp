#include "agent/scene_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::SceneDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    std::shared_ptr<SceneDocument> scene() override {
        viewer().create_default();
        const OpenScene* const s = viewer().active();
        for (const auto& d : viewer().documents().all()) {
            if (d.get() == s) return std::static_pointer_cast<OpenScene>(d);
        }
        return nullptr;
    }
    SceneSelection& chosen() override {
        OpenScene& s = *viewer().active();
        s.forget_gone();
        return s.chosen;
    }
    bool busy() override { return viewer().dragging() || (viewer().active() && viewer().active()->dragging()); }
    fs::path project() const override { return editor_.session().is_open() ? editor_.session().root() : fs::path(); }

    void create() override {
        viewer().create();
        show();
    }
    bool open(const fs::path& file, std::string* error) override {
        if (!editor_.models().open_file(file, error)) return false;
        show();
        return true;
    }
    void saved(const SceneDocument& s) override { editor_.saving().on_saved(s); }

    void look_at_chosen() override { viewer().focus(); }
    void look_at_all() override { viewer().frame_all(); }

private:
    SceneViewer& viewer() { return editor_.models().scenes(); }
    void show() {
        editor_.leave_hub();
        editor_.workspaces().open(MeshWorkspace::kId);
        editor_.models().bring_forward(MeshWorkspace::Center::scene);
    }
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::SceneDesk> scene_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
