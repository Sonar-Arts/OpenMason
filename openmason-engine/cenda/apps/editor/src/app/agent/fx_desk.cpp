#include "agent/fx_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/agent/texture_pixels.hpp"
#include "app/editor.hpp"
#include "view/fx_view.hpp"
#include "view/gl_state.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::FxDesk {
public:
    explicit Desk(Editor& editor) : exporter_(editor.known(), editor.targets()) {}

    const fx::FxExporter& exporter() override { return exporter_; }

    cenda::omformat::RgbaImage picture(const std::shared_ptr<mfx_system>& particles, const std::shared_ptr<const fx::omfx::Document>& of, const Shot& shot,
                                       std::vector<std::string>& missing) override {
        const KeepGlState keep;
        FxView view;
        view.use_sprites(of, std::nullopt, false);
        missing = view.missing();
        view.look = {shot.yaw, shot.pitch, shot.distance, shot.target};
        view.soft = false;
        view.render(particles, shot.floor, shot.size, shot.size);
        cenda::omformat::RgbaImage out = pixels_of_texture(view.texture(), shot.size, shot.size, true);
        for (std::size_t i = 3; i < out.pixels.size(); i += 4) out.pixels[i] = 255;
        return out;
    }

private:
    fx::FxExporter exporter_;
};

}  // namespace

std::unique_ptr<agent::FxDesk> fx_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
