#include "paint/tools.hpp"

#include <algorithm>
#include <deque>
#include <limits>

namespace mason::editor::paint {
namespace {

constexpr float kEdge = 0.1f;  // a brush is a little smaller than its circle, so that it has no single pixels at its sides

// Every pixel between two, both of them too.
template <typename Each>
void walk(Point from, Point to, const Each& each) {
    const int dx = std::abs(to.x - from.x), dy = std::abs(to.y - from.y), sx = from.x < to.x ? 1 : -1, sy = from.y < to.y ? 1 : -1;
    int off = dx - dy;
    for (;;) {
        each(from);
        if (from == to) return;
        const int twice = 2 * off;
        if (twice > -dy) off -= dy, from.x += sx;
        if (twice < dx) off += dx, from.y += sy;
    }
}

int down_to(float v) { return static_cast<int>(std::floor(v)); }
int up_to(float v) { return static_cast<int>(std::ceil(v)); }

}  // namespace

// ---- Pencil and eraser

Pencil::Pencil(ToolId id, const Symmetry& symmetry) : Tool(id, id == ToolId::eraser ? "Eraser" : "Pencil"), symmetry_(symmetry) {}

void Pencil::dab(const Surface& on, Point at, Color c) const {
    if (size_ <= 1) return on.paint(at.x, at.y, c, 1.0f);
    const float radius = static_cast<float>(size_) / 2.0f, reach = radius - kEdge;
    // An even brush has its middle between pixels.
    const float mx = size_ % 2 == 1 ? static_cast<float>(at.x) : static_cast<float>(at.x) - 0.5f;
    const float my = size_ % 2 == 1 ? static_cast<float>(at.y) : static_cast<float>(at.y) - 0.5f;
    for (int y = down_to(my - radius); y <= up_to(my + radius); ++y) {
        for (int x = down_to(mx - radius); x <= up_to(mx + radius); ++x) {
            const float dx = static_cast<float>(x) - mx, dy = static_cast<float>(y) - my;
            if (dx * dx + dy * dy <= reach * reach) on.paint(x, y, c, 1.0f);
        }
    }
}

void Pencil::line(const Surface& on, Point from, Point to, Color c) const {
    walk(from, to, [&](Point p) { dab(on, p, c); });
}

void Pencil::down(const Surface& on, Point at, Color c) {
    if (id() == ToolId::eraser) c = kTransparent;
    dab(on, at, c);
    if (mirrors()) {
        for (const Point p : mirrored(symmetry_, at, on.pixels.width(), on.pixels.height())) dab(on, p, c);
    }
    last_ = at;
}

void Pencil::drag(const Surface& on, Point at, Color c) {
    if (id() == ToolId::eraser) c = kTransparent;
    line(on, last_, at, c);
    if (mirrors()) {
        for (const auto& [from, to] : mirrored(symmetry_, last_, at, on.pixels.width(), on.pixels.height())) line(on, from, to, c);
    }
    last_ = at;
}

// ---- Fill

void Bucket::down(const Surface& on, Point at, Color c) {
    const Color target = on.pixels.at(at.x, at.y);
    draw_flood(on.pixels, [&](int x, int y, Color fill) {
        if (on.stroke) on.stroke->record(x, y, target, fill);
        on.put(x, y, fill);
        return 1;
    }, [&](int x, int y) { return on.allows(x, y); }, at, c);
}

// ---- Lines and shapes

void Spanning::keep(const Surface& on, int x, int y) const {
    if (on.pixels.has(x, y) && kept_.insert(on.pixels.index(x, y)).second) before_.push_back({{x, y}, on.pixels.at(x, y)});
}

void Spanning::take_back(const Surface& on) {
    for (const auto& [p, c] : before_) on.put(p.x, p.y, c);
    before_.clear();
    kept_.clear();
}

void Spanning::cover(const Surface& on, int x, int y, Color c, float coverage) const {
    if (!on.stroke) {
        if (coverage * on.pixels.coverage(x, y) <= 0.0f) return;
        keep(on, x, y);
    }
    on.paint(x, y, c, coverage);
}

void Spanning::down(const Surface& on, Point at, Color c) {
    from_ = to_ = at;
    before_.clear();
    kept_.clear();
    keep(on, at.x, at.y);
    on.put(at.x, at.y, c);
}

void Spanning::drag(const Surface& on, Point at, Color c) {
    if (at == to_) return;
    to_ = at;
    take_back(on);
    draw({on.pixels, on.selection, nullptr}, from_, to_, c);
}

void Spanning::up(const Surface& on, Color c) {
    take_back(on);
    if (from_.x != -1 && from_.y != -1 && to_.x != -1 && to_.y != -1) draw(on, from_, to_, c);
    reset();
}

void Spanning::reset() {
    from_ = to_ = {-1, -1};
    before_.clear();
    kept_.clear();
}

// Wu's line, with the corners of its steps filled so that it has no gaps.
void Line::draw(const Surface& on, Point from, Point to, Color c) const {
    if (from == to) return cover(on, from.x, from.y, c, 1.0f);
    const bool steep = std::abs(to.y - from.y) > std::abs(to.x - from.x);
    if (steep) std::swap(from.x, from.y), std::swap(to.x, to.y);
    if (from.x > to.x) std::swap(from, to);
    const auto plot = [&](int along, int across, float coverage) {
        if (coverage > 0.01f) cover(on, steep ? across : along, steep ? along : across, c, coverage);
    };
    const auto dx = static_cast<float>(to.x - from.x), dy = static_cast<float>(to.y - from.y);
    const float slope = dx == 0.0f ? 1.0f : dy / dx;
    plot(from.x, from.y, 1.0f);
    plot(to.x, to.y, 1.0f);
    float at = static_cast<float>(from.y) + slope;
    int before = from.y;
    for (int x = from.x + 1; x < to.x; ++x) {
        const float part = at - std::floor(at);
        const int y = down_to(at);
        if (y != before) plot(x - 1, y, 1.0f);
        plot(x, y, 1.0f - part);
        plot(x, y + 1, part);
        before = y;
        at += slope;
    }
}

void Shapes::draw(const Surface& on, Point from, Point to, Color c) const {
    const Box in{std::min(from.x, to.x), std::min(from.y, to.y), std::abs(to.x - from.x), std::abs(to.y - from.y)};  // to its last pixel
    if (shape == Shape::ellipse) return ellipse(on, in, c);
    if (shape == Shape::triangle) return triangle(on, in, c);
    const int right = in.x + in.w, bottom = in.y + in.h;
    if (filled_) {
        for (int y = in.y; y <= bottom; ++y) {
            for (int x = in.x; x <= right; ++x) cover(on, x, y, c, 1.0f);
        }
        return;
    }
    for (int x = in.x; x <= right; ++x) cover(on, x, in.y, c, 1.0f), cover(on, x, bottom, c, 1.0f);
    for (int y = in.y + 1; y < bottom; ++y) cover(on, in.x, y, c, 1.0f), cover(on, right, y, c, 1.0f);
}

void Shapes::ellipse(const Surface& on, const Box& in, Color c) const {
    const float mx = static_cast<float>(in.x + in.x + in.w) / 2.0f, my = static_cast<float>(in.y + in.y + in.h) / 2.0f;
    const float across = static_cast<float>(in.w) / 2.0f, down = static_cast<float>(in.h) / 2.0f;
    if (across < 0.5f && down < 0.5f) return cover(on, static_cast<int>(mx), static_cast<int>(my), c, 1.0f);
    const float rx = std::max(across, 0.5f), ry = std::max(down, 0.5f), rim = 0.7f / std::max(rx, ry);
    for (int y = std::max(0, in.y - 1); y <= std::min(on.pixels.height() - 1, in.y + in.h + 1); ++y) {
        for (int x = std::max(0, in.x - 1); x <= std::min(on.pixels.width() - 1, in.x + in.w + 1); ++x) {
            const float dx = static_cast<float>(x) - mx, dy = static_cast<float>(y) - my;
            const auto far = static_cast<float>(std::sqrt(static_cast<double>((dx * dx) / (rx * rx) + (dy * dy) / (ry * ry))));
            const float coverage = filled_ ? smooth_step(1.0f + rim, 1.0f - rim, far) : std::clamp(1.0f - std::abs(far - 1.0f) / rim, 0.0f, 1.0f);
            if (coverage > 0.01f) cover(on, x, y, c, coverage);
        }
    }
}

void Shapes::triangle(const Surface& on, const Box& in, Color c) const {
    const auto left = static_cast<float>(in.x), right = static_cast<float>(in.x + in.w), top = static_cast<float>(in.y), bottom = static_cast<float>(in.y + in.h);
    const std::array xs{static_cast<float>(in.x + in.x + in.w) / 2.0f, left, right}, ys{top, bottom, bottom};
    for (int y = std::max(0, in.y - 1); y <= std::min(on.pixels.height() - 1, in.y + in.h + 1); ++y) {
        for (int x = std::max(0, in.x - 1); x <= std::min(on.pixels.width() - 1, in.x + in.w + 1); ++x) {
            const auto px = static_cast<float>(x), py = static_cast<float>(y);
            float nearest = std::numeric_limits<float>::max();
            bool minus = false, plus = false;
            for (std::size_t i = 0; i < 3; ++i) {
                const std::size_t j = (i + 1) % 3;
                nearest = std::min(nearest, distance_to_segment(px, py, xs[i], ys[i], xs[j], ys[j]));
                const float side = (px - xs[j]) * (ys[i] - ys[j]) - (xs[i] - xs[j]) * (py - ys[j]);
                minus |= side < 0, plus |= side > 0;
            }
            const bool inside = !(minus && plus);
            const float coverage = !filled_ ? smooth_step(1.0f, 0.0f, nearest)
                                   : inside ? smooth_step(0.0f, 1.0f, nearest + 0.5f)
                                            : smooth_step(1.0f, 0.0f, nearest + 0.5f);
            if (coverage > 0.01f) cover(on, x, y, c, coverage);
        }
    }
}

// ---- Selecting

void RectangleSelect::up(const Surface&, Color) {
    if (!std::exchange(held_, false)) return;
    if (from_.x == -1 || from_.y == -1) return;
    // A click selects nothing.
    made_ = from_ == to_ ? nullptr : Selection::rectangle(from_.x, from_.y, to_.x, to_.y);
}

void SelectionBrush::down(const Surface& on, Point at, Color) {
    held_ = true;
    made_.reset();
    now_ = way;
    points_.clear();
    if (now_ != Way::replace && on.selection) {
        const Box& b = on.selection->bounds();
        for (int y = b.y; y < b.y + b.h; ++y) {
            for (int x = b.x; x < b.x + b.w; ++x) {
                if (on.selection->contains(x, y)) points_.insert({x, y});
            }
        }
    }
    dab(at);
    last_ = at;
}

void SelectionBrush::drag(const Surface&, Point at, Color) {
    if (!held_ || at == last_) return;
    walk(last_, at, [&](Point p) { dab(p); });
    last_ = at;
}

void SelectionBrush::up(const Surface&, Color) {
    if (!std::exchange(held_, false)) return;
    made_ = points_.empty() ? nullptr : Selection::of_points(points());
}

SelectionPtr SelectionBrush::shown() const { return held_ && !points_.empty() ? Selection::of_points(points()) : nullptr; }

void SelectionBrush::dab(Point at) {
    const auto take = [&](Point p) {
        if (now_ == Way::subtract) points_.erase(p);
        else points_.insert(p);
    };
    if (size_ == 1) return take(at);
    const float radius = static_cast<float>(size_ - 1) / 2.0f, mx = static_cast<float>(at.x), my = static_cast<float>(at.y);
    for (int y = down_to(my - radius); y <= up_to(my + radius); ++y) {
        for (int x = down_to(mx - radius); x <= up_to(mx + radius); ++x) {
            const float dx = static_cast<float>(x) - mx, dy = static_cast<float>(y) - my;
            if (dx * dx + dy * dy <= radius * radius) take({x, y});
        }
    }
}

// ---- Moving

void Move::lift(const Pixels& canvas, const SelectionPtr& selection, bool pasted) {
    session_ = Session{Lifted::of(canvas, selection), pasted, {}};
    placed_ = {};
    last_ = selection;
}

void Move::selected(const SelectionPtr& now) {
    if (same(last_, now)) return;
    reset();
    last_ = now;
}

void Move::down(const Surface& on, Point at, Color) {
    const Selection* selection = on.selection;
    if (!selection || selection->empty()) {
        drag_.reset(), session_.reset();
        placed_ = {};
        hovered = Grip::none;
        return;
    }
    // Pasted pixels, or what was moved and not confirmed, stay lifted.
    if (!session_ || !last_ || !(*last_ == *selection)) lift(on.pixels, std::make_shared<const Selection>(*selection), false);
    const Spot start{at.x + 0.5, at.y + 0.5};
    const Box& box = session_->lifted.bounds;
    if (hovered != Grip::none) {
        const double w = box.w, h = box.h;
        const auto anchor = [&]() -> Spot {
            switch (hovered) {
                case Grip::north_west: return {w, h};
                case Grip::north_east: return {0, h};
                case Grip::south_east: return {0, 0};
                case Grip::south_west: return {w, 0};
                case Grip::north: return {w / 2, h};
                case Grip::east: return {0, h / 2};
                case Grip::south: return {w / 2, 0};
                case Grip::west: return {w, h / 2};
                default: return {w / 2, h / 2};
            }
        }();
        drag_ = Drag{hovered, session_->placement, start, anchor, to_canvas(anchor, box, session_->placement)};
        if (hovered == Grip::rotate) turning_ = true, turned_ = 0;
        return;
    }
    const auto on_placed = [&] {
        const Box& b = placed_.bounds;
        return b.contains(at.x, at.y) && placed_.inside[static_cast<std::size_t>((at.y - b.y) * b.w + (at.x - b.x))] != 0;
    };
    // What was moved out of the canvas altogether can still be taken where it was.
    const bool moved = !session_->placement.is_identity();
    if (moved ? on_placed() : selection->contains(at.x, at.y)) drag_ = Drag{Grip::none, session_->placement, start, {}, {}};
    else drag_.reset();
}

void Move::drag(const Surface&, Point at, Color) {
    if (!drag_ || !session_ || drag_->grip == Grip::rotate) return;
    const Spot to{at.x + 0.5, at.y + 0.5};
    if (drag_->grip != Grip::none) return place_at(scaled(to));
    double dx = to.x - drag_->start.x, dy = to.y - drag_->start.y;
    if (constrained) (std::abs(dx) > std::abs(dy) ? dy : dx) = 0;
    const Placement& from = drag_->before;
    place_at(Placement::of(from.x + dx, from.y + dy, from.scale_x, from.scale_y, from.degrees));
}

void Move::turn(float dx) {
    if (!drag_ || !session_ || !turning_) return;
    turned_ += dx;
    double angle = drag_->before.degrees + static_cast<double>(-turned_) * static_cast<double>(options_.turn_speed);
    if (constrained) {
        angle = java_round(angle / 15.0) * 15.0;
    } else {
        double positive = std::fmod(angle, 360.0);
        if (positive < 0) positive += 360.0;
        for (const double quarter : {0.0, 360.0, 90.0, 180.0, 270.0}) {
            if (std::abs(positive - quarter) < 5.0) {
                angle = quarter == 360.0 ? 0.0 : quarter > 180.0 ? quarter - 360.0 : quarter;
                break;
            }
        }
    }
    const Placement& from = drag_->before;
    place_at(Placement::of(from.x, from.y, from.scale_x, from.scale_y, angle));
}

Placement Move::scaled(Spot to) const {
    const Drag& d = *drag_;
    const Box& box = session_->lifted.bounds;
    const double width = std::max(box.w, 1), height = std::max(box.h, 1);
    const Grip g = d.grip;
    const bool sideways = g != Grip::north && g != Grip::south && g != Grip::pivot, upright = g != Grip::east && g != Grip::west && g != Grip::pivot;
    const auto whole = [](double v) {
        double size = java_round(v);
        if (std::isinf(size)) size = 1.0;
        return std::abs(size) < 1.0 ? std::copysign(1.0, size == 0.0 ? 1.0 : size) : size;
    };
    double w = sideways ? whole(std::abs(to.x - d.anchor_on_canvas.x)) : width * d.before.scale_x;
    double h = upright ? whole(std::abs(to.y - d.anchor_on_canvas.y)) : height * d.before.scale_y;
    const bool both = constrained && (sideways || upright);
    if (both) w = h = std::max(w, h);
    const auto usable = [](double scale, double otherwise) {
        if (!std::isfinite(scale)) return otherwise;
        return std::abs(scale) < 0.01 ? std::copysign(0.01, scale == 0.0 ? 1.0 : scale) : scale;
    };
    const Placement& from = d.before;
    const Placement p = Placement::of(from.x, from.y, sideways || both ? usable(w / width, from.scale_x) : from.scale_x,
                                      upright || both ? usable(h / height, from.scale_y) : from.scale_y, from.degrees);
    const Spot moved = to_canvas(d.anchor, box, p);
    return Placement::of(from.x + (d.anchor_on_canvas.x - moved.x), from.y + (d.anchor_on_canvas.y - moved.y), p.scale_x, p.scale_y, p.degrees);
}

void Move::place_at(const Placement& p) {
    session_->placement = p;
    placed_ = p.is_identity() ? Placed{} : place(session_->lifted, p);
}

void Move::up(const Surface& on, Color) {
    turning_ = false;
    if (!drag_ || !session_) return;
    if (floats()) {
        Pending p{session_->lifted, session_->placement, placed_, std::vector<Color>(placed_.pixels.size()), options_.skip_transparent, session_->pasted};
        const Box& b = placed_.bounds;
        std::size_t i = 0;
        for (int y = b.y; y < b.y + b.h; ++y) {
            for (int x = b.x; x < b.x + b.w; ++x, ++i) {
                if (placed_.inside[i]) p.covered[i] = on.pixels.at(x, y);
            }
        }
        pending_ = std::move(p);
    }
    drag_.reset();
    hovered = Grip::none;
}

void Move::reset() {
    turning_ = false;
    turned_ = 0;
    session_.reset();
    placed_ = {};
    drag_.reset();
    hovered = Grip::none;
}

void Move::let_go() {
    if (!std::exchange(turning_, false)) return;
    drag_.reset();
    session_.reset();
    placed_ = {};
}

Pixels Move::preview(const Pixels& below, const Pixels& layer) const {
    Pixels out = below;
    out.mask.reset();
    if (!session_) return out;
    const Lifted& from = session_->lifted;
    const Box &hole = from.bounds, &to = placed_.bounds;
    for (int y = 0; y < layer.height(); ++y) {
        for (int x = 0; x < layer.width(); ++x) {
            if (!from.may_show(x, y)) continue;
            Color c = out.at(x, y);
            const bool lifted = hole.contains(x, y) && from.inside[static_cast<std::size_t>((y - hole.y) * hole.w + (x - hole.x))] != 0;
            if (const Color there = layer.at(x, y); (session_->pasted || !lifted) && alpha(there) != 0) c = blend(there, c);
            if (to.contains(x, y)) {
                const auto i = static_cast<std::size_t>((y - to.y) * to.w + (x - to.x));
                if (placed_.inside[i] && alpha(placed_.pixels[i]) != 0) c = blend(placed_.pixels[i], c);
            }
            if (c != out.at(x, y)) out.put(x, y, c);
        }
    }
    return out;
}

}  // namespace mason::editor::paint
