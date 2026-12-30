#include "agent/texture_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::TextureDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    DocumentSet& documents() override { return *textures().documents(); }
    bool shown() override { return !editor_.in_hub() && editor_.workspaces().is_open(TextureWorkspace::kId); }
    bool busy() override { return textures().unsettled(); }
    void settle() override { textures().settle(); }

    void create(int width, int height) override {
        show();
        textures().create(width, height);
    }
    bool open(const fs::path& omt, std::string* error) override {
        if (!textures().open_file(omt, error)) return false;
        show();
        return true;
    }
    void open_face(const std::shared_ptr<MeshDocument>& model, int face) override {
        editor_.faces().open(std::static_pointer_cast<OpenMesh>(model), face);  // which shows it, too
    }
    void show() override {
        editor_.leave_hub();
        editor_.workspaces().open(TextureWorkspace::kId);
    }
    void close(const Texture& texture) override { editor_.faces().close(texture); }
    void saved(const Texture& texture) override {
        if (editor_.saving().on_saved) editor_.saving().on_saved(*texture);
    }

    void flush() override { editor_.faces().follow(); }
    void resize_face(const Texture& texture, int width, int height) override {
        if (textures().on_resize_face) textures().on_resize_face(*texture, width, height);
    }

    paint::Painter& painter() override { return textures().painter(); }
    void take_color(paint::Color c) override {
        painter().color = c;
        if (painter().on_picked) painter().on_picked(c);
    }
    const paint::Palettes& palettes() override { return textures().palettes(); }
    void set_palettes(paint::Palettes palettes) override { textures().set_palettes(std::move(palettes)); }

private:
    TextureWorkspace& textures() { return editor_.textures(); }
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::TextureDesk> texture_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
