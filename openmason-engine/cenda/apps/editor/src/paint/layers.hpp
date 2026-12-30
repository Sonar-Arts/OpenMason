// The layers of a texture, the bottom one first.
#pragma once

#include "paint/pixels.hpp"

#include <algorithm>

namespace mason::editor::paint {

struct Layer {
    std::string name;
    PixelsPtr pixels;
    bool visible = true;
    float opacity = 1.0f;

    Layer copy() const;  // "Name (Copy)", with pixels of its own that may be painted everywhere
};

// There is always one. What is done here is no step to undo: that is TextureDocument's.
class LayerStack {
public:
    LayerStack(int width, int height);  // one empty layer, "Background"
    LayerStack(int width, int height, std::vector<Layer> layers, int active);  // throws std::invalid_argument

    int width() const { return width_; }
    int height() const { return height_; }
    const std::vector<Layer>& all() const { return layers_; }
    int size() const { return static_cast<int>(layers_.size()); }
    const Layer& at(int i) const { return layers_.at(static_cast<std::size_t>(i)); }
    int active_index() const { return active_; }
    const Layer& active() const { return at(active_); }
    void activate(int i);

    // What is put in becomes the active one. Every index has to be one there is.
    void insert(int at, Layer layer);
    void remove(int i);  // not the last one left
    void move(int from, int to);
    void merge_down(int i);  // into the one below it
    void rename(int i, std::string name);  // not to a blank one
    void show(int i, bool visible) { layer(i).visible = visible; }
    void set_opacity(int i, float opacity) { layer(i).opacity = std::clamp(opacity, 0.0f, 1.0f); }

    // All that is visible, over each other. It stays as it is when a layer changes; the next call then gives another one.
    std::shared_ptr<const Pixels> composite() const;
    Pixels composite_without(int i) const;  // -1: with all of them

private:
    Layer& layer(int i) { return layers_.at(static_cast<std::size_t>(i)); }
    struct Seen {
        const Pixels* pixels;
        std::uint64_t revision;
        bool visible;
        float opacity;
        friend bool operator==(const Seen&, const Seen&) = default;
    };

    int width_, height_, active_ = 0;
    std::vector<Layer> layers_;
    mutable std::shared_ptr<const Pixels> composite_;
    mutable std::vector<Seen> composite_of_;
};

}  // namespace mason::editor::paint
