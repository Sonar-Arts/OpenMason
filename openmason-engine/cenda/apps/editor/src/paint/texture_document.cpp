#include "paint/texture_document.hpp"

#include "import/import_internal.hpp"  // encode_png

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace mason::editor::paint {

namespace omt = cenda::omformat::omo::omt;

namespace {

std::span<const std::byte> as_bytes(std::string_view s) { return std::as_bytes(std::span(s)); }

std::vector<std::byte> png_of(const Pixels& p) {
    return cenda::omformat::import::detail::encode_png(reinterpret_cast<const unsigned char*>(p.all().data()), p.width(), p.height(), 4);
}

Pixels decoded(std::span<const std::byte> bytes) {
    cenda::omformat::RgbaImage image;
    if (bytes.empty() || !cenda::omformat::decode_image(bytes, image)) throw std::runtime_error("is no picture that can be read");
    return pixels_of(image);
}

std::string size_text(int width, int height) { return std::to_string(width) + "x" + std::to_string(height); }

LayerStack stack_of(const omt::Texture& t) {
    std::vector<Layer> layers;
    for (const omt::Layer& l : t.layers) {
        if (l.png.empty()) throw std::runtime_error("has no picture for its layer \"" + l.name + "\"");
        layers.push_back({l.name, std::make_shared<Pixels>(decoded(l.png)), l.visible, l.opacity});
    }
    return {t.width, t.height, std::move(layers), t.active_layer};
}

}  // namespace

Pixels pixels_of(const cenda::omformat::RgbaImage& image) {
    Pixels out(image.width, image.height);
    std::vector<Color> all(out.all().size());
    for (std::size_t i = 0; i < all.size(); ++i) all[i] = pack(image.pixels[i * 4], image.pixels[i * 4 + 1], image.pixels[i * 4 + 2], image.pixels[i * 4 + 3]);
    out.replace(std::move(all));
    return out;
}

Pixels read_picture(std::string_view bytes) { return decoded(as_bytes(bytes)); }

std::string write_png(const Pixels& pixels) {
    const auto png = png_of(pixels);
    return {reinterpret_cast<const char*>(png.data()), png.size()};
}

// ---- The view

float CanvasView::zoom_to_fit(int width, int height, float panel_width, float panel_height) {
    if (width <= 0 || height <= 0 || panel_width <= 0 || panel_height <= 0) return kUsual;
    return std::clamp(std::min(panel_width * 0.9f / static_cast<float>(width), panel_height * 0.9f / static_cast<float>(height)), kLeast, kMost);
}

void CanvasView::frame(const std::array<float, 4>& uv, int width, int height, float panel_width, float panel_height) {
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    const float across = (uv[2] - uv[0]) * w, down = (uv[3] - uv[1]) * h;
    if (across <= 0 || down <= 0 || panel_width <= 0 || panel_height <= 0) return reset();
    set_zoom(zoom_to_fit(std::max(1, java_round(across)), std::max(1, java_round(down)), panel_width, panel_height));
    pan_x = (w * 0.5f - (uv[0] + uv[2]) * 0.5f * w) * zoom;
    pan_y = (h * 0.5f - (uv[1] + uv[3]) * 0.5f * h) * zoom;
}

// ---- The document

TextureDocument::TextureDocument(std::string name, int width, int height) : TextureDocument(std::move(name), LayerStack(width, height)) {}

TextureDocument::TextureDocument(std::string name, LayerStack layers) : Document(std::move(name)), layers_(std::move(layers)) {}

TextureDocument::TextureDocument(const fs::path& file) : Document(to_utf8(file.filename())), layers_(1, 1) {
    read_ = read(file);
    try {
        kept_ = omt::read(as_bytes(read_));
        layers_ = stack_of(kept_);
    } catch (const std::invalid_argument& e) {
        throw std::runtime_error(e.what());
    }
    for (const Layer& l : layers_.all()) as_read_.push_back({l.pixels, l.pixels->revision()});
}

std::shared_ptr<TextureDocument> TextureDocument::of_picture(const fs::path& file, int width, int height) {
    const auto bytes = read_file(file);
    if (!bytes) throw std::runtime_error("cannot be read");
    auto pixels = std::make_shared<Pixels>(read_picture(*bytes).resized(width, height));
    pixels->mask = CubeNetMask::for_size(width, height);
    auto d = std::make_shared<TextureDocument>(to_utf8(file.filename()), LayerStack(width, height, {{"Imported", std::move(pixels)}}, 0));
    d->touched_ = true;
    return d;
}

std::shared_ptr<TextureDocument> TextureDocument::of_face(Pixels pixels, int face, int material, const std::array<float, 4>& uv, MaskPtr mask) {
    auto d = std::make_shared<TextureDocument>("Face", 1, 1);
    d->face_ = FaceBinding{face, material, uv, nullptr, nullptr};
    d->replace_face(std::move(pixels), uv, std::move(mask));
    return d;
}

void TextureDocument::replace_face(Pixels pixels, const std::array<float, 4>& uv, MaskPtr mask) {
    face_->uv = uv;
    face_->mask = mask;
    face_->base = CubeNetMask::for_size(pixels.width(), pixels.height());
    pixels.mask = face_->base && mask ? std::make_shared<const BothMasks>(face_->base, mask) : mask ? mask : face_->base;
    // What cannot be painted is empty.
    if (pixels.mask) {
        std::vector<Color> all = pixels.all();
        for (int y = 0; y < pixels.height(); ++y) {
            for (int x = 0; x < pixels.width(); ++x) {
                if (!pixels.mask->editable(x, y)) all[pixels.index(x, y)] = kTransparent;
            }
        }
        pixels.replace(std::move(all));
    }
    const int width = pixels.width(), height = pixels.height();
    layers_ = LayerStack(width, height, {{"Background", std::make_shared<Pixels>(std::move(pixels))}}, 0);
    steps().clear();
    select(nullptr);
    view.frame(uv, width, height, 800, 600);
}

std::string TextureDocument::title() const {
    if (face_) return face_->face >= 0 ? "Face " + std::to_string(face_->face) : "Face (material " + std::to_string(face_->material) + ")";
    return path().empty() ? Document::title() : to_utf8(path().filename());
}

std::string TextureDocument::bytes() const {
    omt::Texture t = kept_;
    t.width = width(), t.height = height();
    t.active_layer = layers_.active_index();
    t.layers.clear();
    // The layers' pictures have the names they had only while all of them are there, in their order; other names could meet.
    const bool in_order = std::ranges::equal(layers_.all(), as_read_, {}, &Layer::pixels, &Read::pixels);
    for (int i = 0; i < layers_.size(); ++i) {
        const Layer& l = layers_.at(i);
        omt::Layer out{l.name, l.visible, l.opacity, "layer_" + std::to_string(i) + ".png", {}};
        // A layer that has the pixels of the file keeps their bytes.
        const auto read = std::ranges::find(as_read_, l.pixels, &Read::pixels);
        if (read != as_read_.end()) {
            const omt::Layer& kept = kept_.layers[static_cast<std::size_t>(read - as_read_.begin())];
            if (l.pixels->revision() == read->revision || decoded(kept.png).all() == l.pixels->all()) {
                out.png = kept.png;
            }
            if (in_order) out.data_file = kept.data_file;
        }
        if (out.png.empty()) out.png = png_of(*l.pixels);
        t.layers.push_back(std::move(out));
    }
    std::erase_if(t.other_entries, [&](const auto& e) { return std::ranges::find(t.layers, e.name, &omt::Layer::data_file) != t.layers.end(); });
    if (!read_.empty() && t == kept_) return read_;
    const auto written = omt::write(t);
    return {reinterpret_cast<const char*>(written.data()), written.size()};
}

SaveResult TextureDocument::save(bool over, std::string* error) {
    const SaveResult r = Document::save(over, error);
    if (r == SaveResult::saved) touched_ = false;
    return r;
}

SaveResult TextureDocument::save_as(const fs::path& file, std::string* error) {
    if (face_) return write_file(file, bytes(), error) ? SaveResult::saved : SaveResult::failed;  // a copy: it stays the model's
    const SaveResult r = Document::save_as(file, error);
    if (r == SaveResult::saved) touched_ = false;
    return r;
}

void TextureDocument::select(SelectionPtr s) {
    const bool other = !same(selection_, s);
    selection_ = std::move(s);
    if (other && on_select) on_select(selection_);
}

// ---- Edits

void TextureDocument::push(StepHistory::Step step) { steps().push(std::move(step)); }

bool TextureDocument::commit(const std::string& label, std::shared_ptr<Stroke> stroke) {
    if (stroke->empty()) return false;
    stroke->apply(selection_.get());
    push({label, [stroke] { stroke->undo(); }, [stroke] { stroke->redo(); }, {}});
    return true;
}

void TextureDocument::clear_selected(const std::string& label) {
    if (!has_selection()) return;
    const auto stroke = std::make_shared<Stroke>(layers_.active().pixels);
    const Box& b = selection_->bounds();
    for (int y = b.y; y < b.y + b.h; ++y) {
        for (int x = b.x; x < b.x + b.w; ++x) {
            if (canvas().has(x, y) && selection_->contains(x, y) && canvas().at(x, y) != kTransparent) stroke->record(x, y, canvas().at(x, y), kTransparent);
        }
    }
    commit(label, stroke);
}

void TextureDocument::insert_layer(const std::string& label, int at, Layer layer) {
    layers_.insert(at, layer);
    push({label, [this, at] { layers_.remove(at); }, [this, at, layer] { layers_.insert(at, layer); }, {}});
}

void TextureDocument::add_layer(const std::string& name) {
    insert_layer("Add Layer: " + name, layers_.size(), {name, std::make_shared<Pixels>(width(), height())});
}

void TextureDocument::duplicate_layer(int i) {
    insert_layer("Duplicate Layer", i + 1, layers_.at(i).copy());
}

void TextureDocument::remove_layer(int i) {
    const Layer gone = layers_.at(i);
    layers_.remove(i);
    push({"Remove Layer", [this, i, gone] { layers_.insert(i, gone); }, [this, i] { layers_.remove(i); }, {}});
}

void TextureDocument::move_layer(int from, int to) {
    layers_.move(from, to);
    push({"Move Layer", [this, from, to] { layers_.move(to, from); }, [this, from, to] { layers_.move(from, to); }, {}});
}

void TextureDocument::merge_layer_down(int i) {
    const Layer top = layers_.at(i);
    const PixelsPtr under = layers_.at(i - 1).pixels;
    const std::vector<Color> before = under->all();
    layers_.merge_down(i);
    push({"Merge Layer Down",
          [this, i, top, under, before] {
              under->replace(before);
              layers_.insert(i, top);
          },
          [this, i] { layers_.merge_down(i); },
          {}});
}

Box TextureDocument::add_picture(const std::string& name, const Pixels& picture) {
    const Box at{(width() - picture.width()) / 2, (height() - picture.height()) / 2, picture.width(), picture.height()};
    auto pixels = std::make_shared<Pixels>(width(), height());
    std::vector<Color> all(pixels->all().size());
    for (int y = std::max(0, at.y); y < std::min(height(), at.y + at.h); ++y) {
        for (int x = std::max(0, at.x); x < std::min(width(), at.x + at.w); ++x) all[pixels->index(x, y)] = picture.at(x - at.x, y - at.y);
    }
    pixels->replace(std::move(all));
    insert_layer("Import Layer: " + name, layers_.size(), {name, std::move(pixels)});
    return at;
}

void TextureDocument::add_layers(const std::string& name, const LayerStack& from, bool flattened) {
    if (from.width() != width() || from.height() != height()) {
        throw std::runtime_error(".OMT dimensions (" + size_text(from.width(), from.height()) + ") don't match canvas size (" + size_text(width(), height()) + ")");
    }
    if (flattened) return insert_layer("Import Layer: " + name, layers_.size(), {name, std::make_shared<Pixels>(*from.composite())});
    const std::vector<Layer> added = from.all();
    const int at = layers_.size();
    const auto put = [this, added] {
        for (const Layer& l : added) layers_.insert(layers_.size(), l);
    };
    const int active = layers_.active_index();
    put();
    push({"Import Layers: " + name,
          [this, at, active] {
              while (layers_.size() > at) layers_.remove(layers_.size() - 1);
              layers_.activate(active);
          },
          put,
          {}});
}

void TextureDocument::paint_face(const Pixels& picture) {
    if (!face_) return;
    const auto& uv = face_->uv;
    const auto w = static_cast<float>(width()), h = static_cast<float>(height());
    const Box at{java_round(uv[0] * w), java_round(uv[1] * h), java_round((uv[2] - uv[0]) * w), java_round((uv[3] - uv[1]) * h)};
    if (at.w <= 0 || at.h <= 0) return;
    const Pixels fitted = picture.resized(at.w, at.h);
    const auto stroke = std::make_shared<Stroke>(layers_.active().pixels);
    for (int y = 0; y < at.h; ++y) {
        for (int x = 0; x < at.w; ++x) {
            const int to_x = at.x + x, to_y = at.y + y;
            if (!canvas().editable(to_x, to_y)) continue;
            if (const Color before = canvas().at(to_x, to_y), after = fitted.at(x, y); before != after) stroke->record(to_x, to_y, before, after);
        }
    }
    commit("Import PNG to Face", stroke);
}

void TextureDocument::change_layers(const std::string& label, const std::function<void(LayerStack&)>& what) {
    // The layers keep their pixels' objects: strokes that were made before paint on those.
    struct Changed {
        PixelsPtr pixels;
        std::vector<Color> before, after;
    };
    const LayerStack before = layers_;
    std::vector<std::uint64_t> revisions;
    std::vector<Changed> changed;
    for (const Layer& l : before.all()) revisions.push_back(l.pixels->revision()), changed.push_back({l.pixels, l.pixels->all(), {}});
    const auto keep_changed = [&] {
        for (std::size_t i = changed.size(); i-- > 0;) {
            if (changed[i].pixels->revision() == revisions[i]) changed.erase(changed.begin() + static_cast<std::ptrdiff_t>(i));
            else changed[i].after = changed[i].pixels->all();
        }
    };
    const auto put = [this](const LayerStack& layers, const std::vector<Changed>& pixels, std::vector<Color> Changed::*state) {
        layers_ = layers;
        for (const Changed& c : pixels) c.pixels->replace(c.*state);
    };
    try {
        what(layers_);
    } catch (...) {
        keep_changed();
        put(before, changed, &Changed::before);
        throw;
    }
    keep_changed();
    push({label, [put, before, changed] { put(before, changed, &Changed::before); }, [put, after = layers_, changed] { put(after, changed, &Changed::after); }, {}});
}

void TextureDocument::rename_layer(int i, const std::string& name) {
    layers_.rename(i, name);
    touched_ = true;
}

void TextureDocument::show_layer(int i, bool visible) {
    layers_.show(i, visible);
    touched_ = true;
}

void TextureDocument::set_opacity(int i, float opacity) {
    layers_.set_opacity(i, opacity);
    touched_ = true;
}

}  // namespace mason::editor::paint
