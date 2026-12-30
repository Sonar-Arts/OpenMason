#include "agent/view_previews.hpp"

#include "app/agent/desks.hpp"
#include "app/editor.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::ViewDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor), items_(editor.known(), editor.targets()) {}

    Camera* camera() override {
        OpenMesh* const m = models().active();
        return m ? &m->camera : nullptr;
    }
    std::array<int, 2> size() override { return models().picture_size(); }
    Gizmo& gizmo() override { return models().gizmo(); }
    bool shows_gizmo() override {
        models().follow_choice(*models().active());  // the last choice may not have been drawn yet
        return models().shows_gizmo();
    }
    void show_gizmo(bool on) override {
        models().follow_choice(*models().active());
        models().show_gizmo(on);
    }
    bool gizmo_follows_choice() override { return models().gizmo_is_automatic(); }
    bool busy() override { return models().working() || models().gizmo().dragging(); }
    mdd_buffer* marks() override { return models().marks(); }
    Image picture() override { return image_of(models().picture()); }

    HeldItems* held_items() override { return &items_; }
    Image picture(const agent::PreviewPicture& p) override {
        if (!viewport_) viewport_ = std::make_unique<Viewport>();
        ViewOptions options;
        options.preview = true;
        options.ground = p.ground;
        options.lens = &p.lens;
        std::array<Scene, 2> scenes;
        std::size_t shown = 0;
        std::vector<const char*> hidden;
        for (const std::string& g : p.hidden_groups) hidden.push_back(g.c_str());
        if (p.model && !p.skin.empty()) {
            const ModelAsset& asset = p.model->model();
            if (!body_ || body_of_.lock() != p.of || body_asset_ != &asset) {
                body_ = std::make_unique<GpuModel>(asset);
                body_of_ = p.of, body_asset_ = &asset;
            }
            Scene& body = scenes[shown++];
            body.asset = &asset;
            body.model = body_.get();
            body.skin = p.skin.data();
            body.shapes = p.shapes;
            body.hidden = hidden;
            if (!p.parts.empty()) body.parts = &p.parts;
        }
        if (p.held) {
            if (held_ != p.held) held_model_ = std::make_unique<GpuModel>(p.held->model), held_ = p.held;
            Scene& held = scenes[shown++];
            held.asset = &p.held->model;
            held.model = held_model_.get();
            held.placed = p.held_at;
        }
        if (p.lines) p.lines(viewport_->shapes());
        viewport_->render(p.width, p.height, Camera(), std::span(scenes).first(shown), options);
        return image_of(*viewport_);
    }

private:
    MeshWorkspace& models() { return editor_.models(); }

    static Image image_of(const Viewport& v) {
        const std::vector<unsigned char> rgb = v.pixels();
        Image out{v.width(), v.height(), {}};
        out.pixels.resize(rgb.size() / 3 * 4, 255);
        for (std::size_t i = 0; i < rgb.size() / 3; ++i) std::copy_n(rgb.begin() + static_cast<std::ptrdiff_t>(i * 3), 3, out.pixels.begin() + static_cast<std::ptrdiff_t>(i * 4));
        return out;
    }

    Editor& editor_;
    // Of the previews: for no window, and made when they are first asked for.
    HeldItems items_;
    std::unique_ptr<Viewport> viewport_;
    std::unique_ptr<GpuModel> body_, held_model_;  // on the graphics card,
    std::weak_ptr<const void> body_of_;            // and what they are
    const ModelAsset* body_asset_ = nullptr;
    std::shared_ptr<const HeldItem> held_;
};

}  // namespace

std::unique_ptr<agent::ViewDesk> view_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
