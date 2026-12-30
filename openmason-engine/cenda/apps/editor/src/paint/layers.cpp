#include "paint/layers.hpp"

#include <stdexcept>
#include <utility>

namespace mason::editor::paint {
namespace {

// Java's String.trim().isEmpty().
bool blank(const std::string& s) {
    return std::ranges::all_of(s, [](unsigned char c) { return c <= ' '; });
}

Color faded(Color c, float opacity) { return pack(red(c), green(c), blue(c), java_round(static_cast<float>(alpha(c)) * opacity)); }

}  // namespace

Layer Layer::copy() const {
    Layer out{name + " (Copy)", std::make_shared<Pixels>(*pixels), visible, opacity};
    out.pixels->mask.reset();
    return out;
}

LayerStack::LayerStack(int width, int height) : LayerStack(width, height, {{"Background", std::make_shared<Pixels>(width, height)}}, 0) {}

LayerStack::LayerStack(int width, int height, std::vector<Layer> layers, int active) : width_(width), height_(height), active_(active), layers_(std::move(layers)) {
    if (layers_.empty()) throw std::invalid_argument("a texture needs a layer");
    if (active < 0 || active >= size()) throw std::invalid_argument("there is no such layer");
    for (const Layer& l : layers_) {
        if (l.pixels->width() != width || l.pixels->height() != height) throw std::invalid_argument("a layer has another size than its texture");
    }
}

void LayerStack::activate(int i) {
    at(i);
    active_ = i;
}

void LayerStack::insert(int at, Layer layer) {
    if (at < 0 || at > size()) throw std::out_of_range("there is no such layer");
    layers_.insert(layers_.begin() + at, std::move(layer));
    active_ = at;
}

void LayerStack::remove(int i) {
    if (size() <= 1) throw std::logic_error("a texture needs a layer");
    at(i);
    layers_.erase(layers_.begin() + i);
    if (i < active_ || active_ >= size() || (active_ == i && active_ > 0)) --active_;
}

void LayerStack::move(int from, int to) {
    at(from), at(to);
    if (from == to) return;
    Layer moved = std::move(layers_[static_cast<std::size_t>(from)]);
    layers_.erase(layers_.begin() + from);
    layers_.insert(layers_.begin() + to, std::move(moved));
    if (active_ == from) active_ = to;
    else if (from < active_ && active_ <= to) --active_;
    else if (to <= active_ && active_ < from) ++active_;
}

void LayerStack::merge_down(int i) {
    if (i < 1) throw std::out_of_range("there is no layer below");
    const Layer top = at(i);
    Pixels& under = *at(i - 1).pixels;
    std::vector<Color> mixed = under.all();
    for (std::size_t p = 0; p < mixed.size(); ++p) {
        if (const Color c = faded(top.pixels->at(p), top.opacity); alpha(c) != 0) mixed[p] = blend(c, mixed[p]);
    }
    under.replace(std::move(mixed));
    layers_.erase(layers_.begin() + i);
    active_ = i - 1;
}

void LayerStack::rename(int i, std::string name) {
    if (!blank(name)) layer(i).name = std::move(name);
}

std::shared_ptr<const Pixels> LayerStack::composite() const {
    std::vector<Seen> now;
    now.reserve(layers_.size());
    for (const Layer& l : layers_) now.push_back({l.pixels.get(), l.pixels->revision(), l.visible, l.opacity});
    if (!composite_ || now != composite_of_) {
        composite_ = std::make_shared<const Pixels>(composite_without(-1));
        composite_of_ = std::move(now);
    }
    return composite_;
}

Pixels LayerStack::composite_without(int without) const {
    std::vector<Color> out(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_));
    for (int i = 0; i < size(); ++i) {
        const Layer& l = at(i);
        if (i == without || !l.visible) continue;
        for (std::size_t p = 0; p < out.size(); ++p) out[p] = blend(faded(l.pixels->at(p), l.opacity), out[p]);
    }
    Pixels all(width_, height_);
    all.replace(std::move(out));
    return all;
}

}  // namespace mason::editor::paint
