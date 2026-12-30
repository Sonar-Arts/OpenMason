#include "paint/pixels.hpp"

#include <algorithm>
#include <atomic>
#include <deque>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mason::editor::paint {

Color blend(Color over, Color under) {
    const float over_a = static_cast<float>(alpha(over)) / 255.0f, under_a = static_cast<float>(alpha(under)) / 255.0f;
    const float out_a = over_a + under_a * (1.0f - over_a);
    if (out_a == 0.0f) return kTransparent;
    if (alpha(over) == 255) return over;
    if (alpha(over) == 0) return under;
    const auto mix = [&](int o, int u) {
        return java_round((static_cast<float>(o) * over_a + static_cast<float>(u) * under_a * (1.0f - over_a)) / out_a);
    };
    return pack(mix(red(over), red(under)), mix(green(over), green(under)), mix(blue(over), blue(under)), java_round(out_a * 255.0f));
}

Color blend_covered(Color paint, Color there, float coverage) {
    if (coverage <= 0.0f) return there;
    if (coverage >= 1.0f) return paint;
    if (alpha(paint) == 0) {
        const int left = java_round(static_cast<float>(alpha(there)) * (1.0f - coverage));
        return left == 0 ? kTransparent : pack(red(there), green(there), blue(there), left);
    }
    const int a = java_round(static_cast<float>(alpha(paint)) * coverage);
    return a <= 0 ? there : blend(pack(red(paint), green(paint), blue(paint), a), there);
}

float smooth_step(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float distance_to_segment(float px, float py, float ax, float ay, float bx, float by) {
    const float abx = bx - ax, aby = by - ay, apx = px - ax, apy = py - ay;
    const float length = abx * abx + aby * aby;
    const auto root = [](float x, float y) { return static_cast<float>(std::sqrt(static_cast<double>(x * x + y * y))); };
    if (length < 1e-10f) return root(apx, apy);
    const float t = std::clamp((apx * abx + apy * aby) / length, 0.0f, 1.0f);
    return root(px - (ax + t * abx), py - (ay + t * aby));
}

// ---- Masks

MaskPtr CubeNetMask::for_size(int width, int height) {
    return is_net(width, height) ? std::make_shared<const CubeNetMask>() : nullptr;
}

bool CubeNetMask::editable(int x, int y) const {
    return std::ranges::any_of(kFaces, [&](const Face& f) { return Box{f.x, f.y, kFace, kFace}.contains(x, y); });
}

PolygonMask::PolygonMask(int width, int height, std::vector<float> xs, std::vector<float> ys)
    : width_(width), height_(height), xs_(std::move(xs)), ys_(std::move(ys)) {
    if (width <= 0 || height <= 0) throw std::invalid_argument("a mask needs a size");
    if (xs_.size() != ys_.size() || xs_.size() < 3) throw std::invalid_argument("a polygon needs three points");
    inside_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    // Not zero, as Java had it: it matters for a polygon at the very edge.
    float low_x = std::numeric_limits<float>::max(), low_y = low_x, high_x = std::numeric_limits<float>::denorm_min(), high_y = high_x;
    for (std::size_t i = 0; i < xs_.size(); ++i) {
        low_x = std::min(low_x, xs_[i]), high_x = std::max(high_x, xs_[i]);
        low_y = std::min(low_y, ys_[i]), high_y = std::max(high_y, ys_[i]);
    }
    for (std::size_t i = 0; i < xs_.size(); ++i) {
        const std::size_t j = (i + 1) % xs_.size();
        walk(xs_[i], ys_[i], xs_[j], ys_[j]);
    }
    const int to_y = std::min(height - 1, static_cast<int>(std::ceil(high_y))), to_x = std::min(width - 1, static_cast<int>(std::ceil(high_x)));
    for (int y = std::max(0, static_cast<int>(std::floor(low_y))); y <= to_y; ++y) {
        for (int x = std::max(0, static_cast<int>(std::floor(low_x))); x <= to_x; ++x) {
            if (!inside_[at(x, y)] && within(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f)) inside_[at(x, y)] = 1;
        }
    }
}

std::shared_ptr<const PolygonMask> PolygonMask::of_region(int width, int height, const std::array<float, 4>& uv, const std::vector<float>& xs, const std::vector<float>& ys) {
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    const float x = uv[0] * w, y = uv[1] * h, across = (uv[2] - uv[0]) * w, down = (uv[3] - uv[1]) * h;
    std::vector<float> to_x(xs.size()), to_y(ys.size());
    for (std::size_t i = 0; i < xs.size(); ++i) to_x[i] = std::clamp(x + xs[i] * across, 0.0f, w - 0.001f);
    for (std::size_t i = 0; i < ys.size(); ++i) to_y[i] = std::clamp(y + ys[i] * down, 0.0f, h - 0.001f);
    return std::make_shared<const PolygonMask>(width, height, std::move(to_x), std::move(to_y));
}

void PolygonMask::walk(float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0, length = std::max(std::abs(dx), std::abs(dy));
    if (length < 1e-6f) return touch(x0, y0);
    const int steps = static_cast<int>(std::ceil(length * 2.0f));
    const float step_x = dx / static_cast<float>(steps), step_y = dy / static_cast<float>(steps);
    for (int s = 0; s <= steps; ++s) {
        touch(x0, y0);
        x0 += step_x, y0 += step_y;
    }
}

// An edge that runs along the border of two pixels belongs to the one inside.
void PolygonMask::touch(float x, float y) {
    const auto cells = [](float v) -> std::pair<int, int> {
        const int nearest = java_round(v);
        if (std::abs(v - static_cast<float>(nearest)) < 1e-4f) return {nearest - 1, nearest};
        const int cell = static_cast<int>(std::floor(v));
        return {cell, cell};
    };
    const auto [x0, x1] = cells(x);
    const auto [y0, y1] = cells(y);
    if (x0 == x1 && y0 == y1) return mark(x0, y0);
    for (int cy = y0; cy <= y1; ++cy) {
        for (int cx = x0; cx <= x1; ++cx) {
            if (within(static_cast<float>(cx) + 0.5f, static_cast<float>(cy) + 0.5f)) mark(cx, cy);
        }
    }
}

void PolygonMask::mark(int x, int y) {
    if (x >= 0 && y >= 0 && x < width_ && y < height_) inside_[at(x, y)] = 1;
}

bool PolygonMask::within(float x, float y) const {
    bool in = false;
    for (std::size_t i = 0, j = xs_.size() - 1; i < xs_.size(); j = i++) {
        if ((ys_[i] > y) != (ys_[j] > y) && x < xs_[i] + (y - ys_[i]) / (ys_[j] - ys_[i]) * (xs_[j] - xs_[i])) in = !in;
    }
    return in;
}

float BothMasks::coverage(int x, int y) const {
    const float a = a_->coverage(x, y);
    if (a <= 0.0f) return 0.0f;
    const float b = b_->coverage(x, y);
    return b <= 0.0f ? 0.0f : std::min(1.0f, std::min(a, b));
}

// ---- Selections

SelectionPtr Selection::rectangle(int x0, int y0, int x1, int y1) {
    auto s = std::make_shared<Selection>();
    s->bounds_ = {std::min(x0, x1), std::min(y0, y1), std::abs(x1 - x0) + 1, std::abs(y1 - y0) + 1};
    s->count_ = static_cast<int>(std::min<std::int64_t>(std::int64_t{s->bounds_.w} * s->bounds_.h, std::numeric_limits<int>::max()));
    return s;
}

SelectionPtr Selection::of_points(const std::vector<Point>& points) {
    if (points.empty()) return of_mask(Kind::painted, {}, {});
    const auto [left, right] = std::ranges::minmax(points, {}, &Point::x);
    const auto [top, bottom] = std::ranges::minmax(points, {}, &Point::y);
    const Box box{left.x, top.y, right.x - left.x + 1, bottom.y - top.y + 1};
    std::vector<char> mask(static_cast<std::size_t>(box.w) * static_cast<std::size_t>(box.h));
    for (const Point& p : points) mask[static_cast<std::size_t>((p.y - box.y) * box.w + (p.x - box.x))] = 1;
    return of_mask(Kind::painted, box, std::move(mask));
}

SelectionPtr Selection::of_mask(Kind kind, const Box& bounds, std::vector<char> mask) {
    auto s = std::make_shared<Selection>();
    s->kind_ = kind;
    s->bounds_ = bounds;
    s->count_ = static_cast<int>(std::ranges::count_if(mask, [](char c) { return c != 0; }));
    s->mask_ = std::move(mask);
    return s;
}

bool same(const SelectionPtr& a, const SelectionPtr& b) { return a == b || (a && b && *a == *b); }

// ---- Pixels

Pixels::Pixels(int width, int height, Color fill) : width_(width), height_(height) {
    if (width <= 0 || height <= 0) throw std::invalid_argument("a canvas needs a size");
    data_.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), fill);
    touch();
}

void Pixels::touch() {
    static std::atomic<std::uint64_t> last{0};
    revision_ = ++last;
}

void Pixels::put(std::size_t i, Color c) {
    data_[i] = c;
    touch();
}

void Pixels::fill(Color c) {
    std::ranges::fill(data_, c);
    touch();
}

void Pixels::replace(std::vector<Color> all) {
    if (all.size() != data_.size()) throw std::invalid_argument("another size");
    data_ = std::move(all);
    touch();
}

Pixels Pixels::resized(int width, int height) const {
    Pixels out(width, height);
    const float across = static_cast<float>(width_) / static_cast<float>(width), down = static_cast<float>(height_) / static_cast<float>(height);
    for (int y = 0; y < height; ++y) {
        const int from_y = std::min(static_cast<int>(static_cast<float>(y) * down), height_ - 1);
        for (int x = 0; x < width; ++x) {
            out.data_[out.index(x, y)] = data_[index(std::min(static_cast<int>(static_cast<float>(x) * across), width_ - 1), from_y)];
        }
    }
    return out;
}

// ---- Strokes

void Stroke::record(int x, int y, Color before, Color after) {
    if (where_.empty()) where_.resize(pixels_->all().size());
    const std::size_t at = pixels_->index(x, y);
    if (std::uint32_t& entry = where_[at]) {
        entries_[entry - 1].after = after;
    } else {
        entries_.push_back({at, before, after});
        entry = static_cast<std::uint32_t>(entries_.size());
    }
}

void Stroke::apply(const Selection* selection) {
    const Surface on{*pixels_, selection};
    const auto width = static_cast<std::size_t>(pixels_->width());
    for (const Entry& e : entries_) on.put(static_cast<int>(e.at % width), static_cast<int>(e.at / width), e.after);
    where_ = {};
    entries_.shrink_to_fit();
}

void Stroke::undo() {
    if (!settled_) {
        std::erase_if(entries_, [&](const Entry& e) { return pixels_->at(e.at) != e.after; });
        settled_ = true;
    }
    for (const Entry& e : entries_) pixels_->put(e.at, e.before);
}

void Stroke::redo() {
    for (const Entry& e : entries_) pixels_->put(e.at, e.after);
}

void Surface::paint(int x, int y, Color c, float coverage) const {
    const float covered = coverage * pixels.coverage(x, y);
    if (covered <= 0.0f) return;
    const Color before = pixels.at(x, y), after = covered >= 1.0f ? c : blend_covered(c, before, covered);
    if (after == before) return;
    if (stroke) stroke->record(x, y, before, after);
    put(x, y, after);
}

// ---- Shapes for scripts

namespace {

// Where two boxes meet: from, and the first beyond.
struct Part {
    int x, y, right, bottom;
};
Part part_of(const Box& a, const Box& b) {
    const auto end = [](int from, int size, int other, int other_size) {
        return static_cast<int>(std::min(std::int64_t{from} + size, std::int64_t{other} + other_size));
    };
    return {std::max(a.x, b.x), std::max(a.y, b.y), end(a.x, a.w, b.x, b.w), end(a.y, a.h, b.y, b.h)};
}

}  // namespace

int draw_ellipse_on(const Box& canvas, const Writer& write, const Box& in, Color c, bool filled) {
    if (in.w <= 0 || in.h <= 0) return 0;
    const double rx = in.w / 2.0, ry = in.h / 2.0, cx = in.x + rx, cy = in.y + ry;
    const auto inside = [&](int x, int y) {
        const double nx = (x + 0.5 - cx) / rx, ny = (y + 0.5 - cy) / ry;
        return nx * nx + ny * ny <= 1.0;
    };
    int changed = 0;
    const Part part = part_of(in, canvas);
    for (int y = part.y; y < part.bottom; ++y) {
        for (int x = part.x; x < part.right; ++x) {
            if (!inside(x, y)) continue;
            if (!filled && inside(x + 1, y) && inside(x - 1, y) && inside(x, y + 1) && inside(x, y - 1)) continue;
            changed += write(x, y, c);
        }
    }
    return changed;
}

int draw_rectangle_on(const Box& canvas, const Writer& write, const Box& at, Color c, bool filled) {
    int changed = 0;
    const Part part = part_of(at, canvas);
    const std::int64_t right = std::int64_t{at.x} + at.w - 1, bottom = std::int64_t{at.y} + at.h - 1;
    for (int y = part.y; y < part.bottom; ++y) {
        for (int x = part.x; x < part.right; ++x) {
            if (filled || x == at.x || y == at.y || x == right || y == bottom) changed += write(x, y, c);
        }
    }
    return changed;
}

int draw_ellipse(const Writer& write, const Box& in, Color c, bool filled) { return draw_ellipse_on(in, write, in, c, filled); }
int draw_rectangle(const Writer& write, const Box& at, Color c, bool filled) { return draw_rectangle_on(at, write, at, c, filled); }

int draw_line(const Writer& write, Point from, Point to, Color c) {
    const int dx = std::abs(to.x - from.x), dy = -std::abs(to.y - from.y), sx = from.x < to.x ? 1 : -1, sy = from.y < to.y ? 1 : -1;
    int off = dx + dy, changed = 0;
    for (;;) {
        changed += write(from.x, from.y, c);
        if (from == to) return changed;
        const int twice = 2 * off;
        if (twice >= dy) off += dy, from.x += sx;
        if (twice <= dx) off += dx, from.y += sy;
    }
}

int draw_flood(const Pixels& pixels, const Writer& write, const std::function<bool(int, int)>& passable, Point from, Color c) {
    if (!pixels.has(from.x, from.y)) return 0;
    const Color target = pixels.at(from.x, from.y);
    if (target == c) return 0;
    std::vector<char> seen(pixels.all().size());
    std::deque<Point> open{from};
    int changed = 0;
    while (!open.empty()) {
        const Point p = open.front();
        open.pop_front();
        if (!pixels.has(p.x, p.y) || std::exchange(seen[pixels.index(p.x, p.y)], 1)) continue;
        if (!passable(p.x, p.y) || pixels.at(p.x, p.y) != target) continue;
        changed += write(p.x, p.y, c);
        for (const Point next : {Point{p.x + 1, p.y}, Point{p.x - 1, p.y}, Point{p.x, p.y + 1}, Point{p.x, p.y - 1}}) open.push_back(next);
    }
    return changed;
}

int draw_outline(const Pixels& pixels, const Writer& write, bool inside, std::optional<Color> c) {
    const Pixels before = pixels;
    int changed = 0;
    for (int y = 0; y < before.height(); ++y) {
        for (int x = 0; x < before.width(); ++x) {
            const Color self = before.at(x, y);
            if ((alpha(self) != 0) != inside) continue;
            bool edge = false;
            Color beside = 0;
            for (const Point n : {Point{x + 1, y}, Point{x - 1, y}, Point{x, y + 1}, Point{x, y - 1}}) {
                const Color there = before.at(n.x, n.y);  // nothing beyond the edge
                if ((alpha(there) == 0) == inside) {
                    edge = true, beside = there;
                    break;
                }
            }
            if (edge) changed += write(x, y, c ? *c : outline_of(inside ? self : beside));
        }
    }
    return changed;
}

Color outline_of(Color c) {
    const auto to = [](double v) { return static_cast<int>(std::clamp(java_round(v), 0.0, 255.0)); };
    return pack(to(red(c) * 0.42 + 8), to(green(c) * 0.38 + 6), to(blue(c) * 0.48 + 22), 255);
}

}  // namespace mason::editor::paint
