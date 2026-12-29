#include "paint/painter.hpp"

#include <algorithm>
#include <utility>

namespace mason::editor::paint {

Painter::Painter() {
    tools_.push_back(std::make_unique<Grabber>());
    tools_.push_back(std::make_unique<Move>(move_options));
    tools_.push_back(std::make_unique<Pencil>(ToolId::pencil, symmetry));
    tools_.push_back(std::make_unique<Pencil>(ToolId::eraser, symmetry));
    tools_.push_back(std::make_unique<Bucket>());
    tools_.push_back(std::make_unique<Picker>());
    tools_.push_back(std::make_unique<Line>());
    tools_.push_back(std::make_unique<Shapes>(fill_shapes));
    tools_.push_back(std::make_unique<RectangleSelect>());
    tools_.push_back(std::make_unique<SelectionBrush>());
    tool_ = tools_.front().get();
}

void Painter::show(TextureDocument* texture) {
    if (texture == texture_) return;
    if (texture_) {
        settle();
        texture_->on_select = {};
    }
    texture_ = texture;
    stroke_.reset();
    was_down_ = false;
    if (texture_) texture_->on_select = [this](const SelectionPtr& now) { moving().selected(now); };
}

void Painter::take(ToolId id) {
    tool_->reset();
    tool_ = tools_[static_cast<std::size_t>(id)].get();
}

void Painter::mouse(const Mouse& m) {
    if (!texture_) return;
    const bool selecting = tool_->id() == ToolId::selection_brush;
    if (!was_down_) button_ = m.left ? 0 : m.right && selecting ? 1 : -1;
    const bool down = (button_ == 0 && m.left) || (button_ == 1 && m.right);
    if (down && !m.panning) {
        if (tool_->id() == ToolId::move) moving().constrained = m.shift;
        if (selecting) {
            get<SelectionBrush>(ToolId::selection_brush).way = button_ == 1 || m.alt ? SelectionBrush::Way::subtract
                                                               : m.ctrl              ? SelectionBrush::Way::replace
                                                                                     : SelectionBrush::Way::add;
        }
        if (tool_->id() == ToolId::move || texture_->canvas().has(m.at.x, m.at.y)) {
            if (!stroke_) {
                stroke_ = std::make_shared<Stroke>(texture_->layers().active().pixels);
                tool_->down(texture_->surface(stroke_.get()), m.at, color);
            } else {
                tool_->drag(texture_->surface(stroke_.get()), m.at, color);
            }
        }
    }
    if (was_down_ && !down) {
        const auto stroke = stroke_ ? std::exchange(stroke_, nullptr) : std::make_shared<Stroke>(texture_->layers().active().pixels);
        tool_->up(texture_->surface(stroke.get()), color);
        if (tool_->id() == ToolId::move) moved_ = texture_->layers().active().pixels;
        if (tool_->id() == ToolId::picker) {
            color = get<Picker>(ToolId::picker).picked();
            if (on_picked) on_picked(color);
        } else if (tool_->id() == ToolId::rectangle || selecting) {
            if (auto made = static_cast<Selecting&>(*tool_).take()) texture_->select(std::move(*made));
        } else if (texture_->commit(tool_->name(), stroke) && on_used) {
            on_used(color);
        }
    }
    was_down_ = down;
    if (!down) stroke_.reset();
}

std::shared_ptr<const Pixels> Painter::shown() const {
    if (!texture_) return nullptr;
    const LayerStack& layers = texture_->layers();
    if (tool_->id() != ToolId::move || !moving().floats()) return layers.composite();
    return std::make_shared<const Pixels>(moving().preview(layers.composite_without(layers.active_index()), *layers.active().pixels));
}

SelectionPtr Painter::shown_selection() const {
    if (!texture_) return nullptr;
    if (tool_->id() == ToolId::move && texture_->selection()) return nullptr;
    if (tool_->id() == ToolId::selection_brush) {
        if (auto s = static_cast<const Selecting&>(*tool_).shown()) return s;
    }
    return texture_->selection();
}

// ---- Clipboard

void Painter::copy() {
    if (!texture_ || !texture_->has_selection()) return;
    const Selection& s = *texture_->selection();
    const Box& b = s.bounds();
    Pixels out(b.w, b.h);
    const Pixels& from = texture_->canvas();
    for (int y = 0; y < b.h; ++y) {
        for (int x = 0; x < b.w; ++x) {
            if (from.has(b.x + x, b.y + y) && s.contains(b.x + x, b.y + y)) out.put(x, y, from.at(b.x + x, b.y + y));
        }
    }
    clipboard_ = Copied{std::move(out), b.x, b.y};
}

void Painter::cut() {
    if (!texture_ || !texture_->has_selection()) return;
    copy();
    texture_->clear_selected("Cut Selection");
}

void Painter::erase_selected() {
    if (texture_) texture_->clear_selected("Delete Selection");
}

void Painter::paste() {
    if (!texture_ || !clipboard_) return;
    const auto& [pixels, x, y] = *clipboard_;
    const auto stroke = std::make_shared<Stroke>(texture_->layers().active().pixels);
    const Surface on = texture_->surface();
    for (int py = 0; py < pixels.height(); ++py) {
        for (int px = 0; px < pixels.width(); ++px) {
            const Color c = pixels.at(px, py);
            if (!on.pixels.has(x + px, y + py) || (move_options.skip_transparent && alpha(c) == 0) || !on.allows(x + px, y + py)) continue;
            stroke->record(x + px, y + py, on.pixels.at(x + px, y + py), c);
        }
    }
    stroke->apply(texture_->selection().get());
    // Also when it put nothing there: cancelling takes this step back.
    texture_->push({"Paste", [stroke] { stroke->undo(); }, [stroke] { stroke->redo(); }, {}});
    const SelectionPtr there = Selection::rectangle(x, y, x + pixels.width() - 1, y + pixels.height() - 1);
    texture_->select(there);
    before_paste_ = tool_;
    pasting_ = true;
    take(ToolId::move);
    moving().lift(texture_->canvas(), there, true);
}

void Painter::end_paste() {
    if (before_paste_) take(std::exchange(before_paste_, nullptr)->id());
    pasting_ = false;
}

// ---- What is moved

void Painter::put_down() {
    Move& move = moving();
    const auto p = std::make_shared<const Move::Pending>(*move.pending());
    const PixelsPtr pixels = moved_;
    const SelectionPtr after = Selection::of_mask(Selection::Kind::transformed, p->placed.bounds, p->placed.inside);
    // The mask holds here, but not the selection: that is what moves.
    const auto each = [](const Box& b, const std::vector<char>& inside, const auto& what) {
        std::size_t i = 0;
        for (int y = b.y; y < b.y + b.h; ++y) {
            for (int x = b.x; x < b.x + b.w; ++x, ++i) {
                if (inside[i]) what(x, y, i);
            }
        }
    };
    const auto redo = [texture = texture_, p, pixels, after, each] {
        const Surface on{*pixels};
        if (!p->pasted) each(p->lifted.bounds, p->lifted.inside, [&](int x, int y, std::size_t) { on.put(x, y, kTransparent); });
        each(p->placed.bounds, p->placed.inside, [&](int x, int y, std::size_t i) {
            if (!p->skip_transparent || alpha(p->placed.pixels[i]) > 0) on.put(x, y, p->placed.pixels[i]);
        });
        texture->select(after);
    };
    const auto undo = [texture = texture_, p, pixels, each] {
        const Surface on{*pixels};
        each(p->placed.bounds, p->placed.inside, [&](int x, int y, std::size_t i) { on.put(x, y, p->covered[i]); });
        if (!p->pasted) each(p->lifted.bounds, p->lifted.inside, [&](int x, int y, std::size_t i) { on.put(x, y, p->lifted.pixels[i]); });
        texture->select(p->lifted.selection);
    };
    redo();
    texture_->push({"Transform selection - " + p->placement.describe(), undo, redo, {}});
    move.forget_pending();
    move.reset();
}

void Painter::confirm() {
    if (!texture_ || tool_->id() != ToolId::move || !moving().active() || !moving().pending()) return;
    put_down();
    if (pasting_) end_paste();
    else take(ToolId::grabber);
}

void Painter::settle() {
    if (!texture_) return;
    const bool move = tool_->id() == ToolId::move;
    if (move) moving().let_go();
    if (pasting_) {
        if (moving().active() && moving().pending()) put_down();
        end_paste();
    } else if (move && moving().active()) {
        if (moving().pending()) confirm();
        else moving().cancel();
    }
}

void Painter::deselect() {
    if (!texture_ || (tool_->id() == ToolId::move && moving().turning())) return;
    settle();
    texture_->select(nullptr);
}

void Painter::cancel() {
    if (!texture_) return;
    if (tool_->id() == ToolId::move) {
        if (moving().turning()) return moving().let_go();
        if (moving().active()) {
            moving().cancel();
            if (!pasting_) return texture_->select(nullptr);
            texture_->history().undo();
            texture_->select(nullptr);
            return end_paste();
        }
    }
    texture_->select(nullptr);
}

void Painter::lift_imported(const Box& at) {
    const SelectionPtr there = Selection::rectangle(at.x, at.y, at.x + at.w - 1, at.y + at.h - 1);
    texture_->select(there);
    take(ToolId::move);
    moving().lift(texture_->canvas(), there, false);
}

void Painter::drop_pictures(const std::vector<std::pair<std::string, Pixels>>& pictures) {
    if (!texture_ || pictures.empty()) return;
    Box at;
    for (const auto& [name, picture] : pictures) at = texture_->add_picture(name, picture);
    lift_imported(at);
}

// ---- Noise

void NoisePreview::take_back(TextureDocument& t) {
    const Surface on{*pixels_, t.selection().get()};
    for (int y = 0; y < pixels_->height(); ++y) {
        for (int x = 0; x < pixels_->width(); ++x) {
            if (!selection_ || selection_->contains(x, y)) on.put(x, y, before_[pixels_->index(x, y)]);
        }
    }
}

void NoisePreview::start(const std::shared_ptr<TextureDocument>& texture, const NoiseSettings& s) {
    on_ = texture;
    pixels_ = texture->layers().active().pixels;
    selection_ = texture->selection();
    before_ = pixels_->all();
    update(s);
}

void NoisePreview::update(const NoiseSettings& s) {
    const auto t = texture();
    if (!pixels_ || !t) return pixels_.reset();
    take_back(*t);
    apply_noise({*pixels_, t->selection().get()}, s);
}

void NoisePreview::accept() {
    const auto t = texture();
    const PixelsPtr pixels = std::exchange(pixels_, nullptr);
    if (!pixels || !t) return;
    const auto stroke = std::make_shared<Stroke>(pixels);
    for (int y = 0; y < pixels->height(); ++y) {
        for (int x = 0; x < pixels->width(); ++x) {
            if (!selection_ || selection_->contains(x, y)) stroke->record(x, y, before_[pixels->index(x, y)], pixels->at(x, y));
        }
    }
    t->commit("Apply Noise", stroke);
}

void NoisePreview::cancel() {
    if (const auto t = texture(); pixels_ && t) take_back(*t);
    pixels_.reset();
}

}  // namespace mason::editor::paint
