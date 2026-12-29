// The panels at the right of the Texture Editor: "Layers", "Noise Filter" and "Symmetry". Each draws into the current window.
#pragma once

#include "app/ui.hpp"
#include "paint/painter.hpp"

namespace mason::editor {

class LayersPanel {
public:
    LayersPanel() = default;
    ~LayersPanel();
    LayersPanel(const LayersPanel&) = delete;
    LayersPanel& operator=(const LayersPanel&) = delete;

    void draw(paint::TextureDocument& texture);

private:
    struct Thumbnail {
        unsigned texture = 0;
        std::uint64_t revision = 0;
    };

    static void draw_buttons(paint::TextureDocument& texture);
    void draw_layer(paint::TextureDocument& texture, int i, bool active);
    void draw_name(paint::TextureDocument& texture, int i, const paint::Layer& layer, bool active);
    void draw_menu(paint::TextureDocument& texture, int i);
    void begin_rename(int i, const std::string& name) { renaming_ = i, name_ = name; }
    unsigned thumbnail(int i, const paint::Pixels& pixels);

    int renaming_ = -1;
    std::string name_;  // as it is typed
    std::vector<Thumbnail> thumbnails_;  // by the layer's place
};

class NoisePanel {
public:
    NoisePanel();
    void draw(const std::shared_ptr<paint::TextureDocument>& texture);  // null: nothing is open
    const paint::NoisePreview& preview() const { return preview_; }
    void cancel() { preview_.cancel(); }
    paint::NoiseSettings& settings() { return settings_; }

private:
    // Each true when something was changed.
    bool draw_kind();
    bool draw_mode();
    bool draw_seed();
    bool draw_diffusion();
    void draw_picture();
    void draw_buttons(const std::shared_ptr<paint::TextureDocument>& texture);
    void take_seed();  // another one, from the clock

    paint::NoiseSettings settings_;
    paint::NoisePreview preview_;
    std::string seed_;  // as it is typed
    std::vector<ImU32> picture_;
    paint::NoiseSettings picture_of_;
};

void draw_symmetry(paint::Symmetry& symmetry, int canvas_width, int canvas_height);

}  // namespace mason::editor
