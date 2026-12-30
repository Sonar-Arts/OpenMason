// The pixels of a layer, what may be painted on them, and how colours mix. As the Java editor did it, to the last bit: the same strokes
// give the same pixels.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor::paint {

// 0xAABBGGRR, straight alpha: its bytes in memory are r, g, b, a.
using Color = std::uint32_t;
inline constexpr Color kTransparent = 0;
inline constexpr Color kBlack = 0xFF000000u;

constexpr Color pack(int r, int g, int b, int a) {
    return static_cast<Color>(a) << 24 | static_cast<Color>(b) << 16 | static_cast<Color>(g) << 8 | static_cast<Color>(r);
}
constexpr int red(Color c) { return static_cast<int>(c & 0xFF); }
constexpr int green(Color c) { return static_cast<int>(c >> 8 & 0xFF); }
constexpr int blue(Color c) { return static_cast<int>(c >> 16 & 0xFF); }
constexpr int alpha(Color c) { return static_cast<int>(c >> 24); }

// java.lang.Math.round.
inline int java_round(float v) { return static_cast<int>(std::floor(static_cast<double>(v) + 0.5)); }
inline double java_round(double v) {
    const double low = std::floor(v);
    return v - low >= 0.5 ? low + 1 : low;
}

Color blend(Color over, Color under);
// `paint` on `there` where only this much of the pixel is covered. Paint without alpha takes away.
Color blend_covered(Color paint, Color there, float coverage);
float smooth_step(float from, float to, float x);
float distance_to_segment(float px, float py, float ax, float ay, float bx, float by);

struct Point {
    int x = 0, y = 0;
    friend bool operator==(const Point&, const Point&) = default;
};
struct Box {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    friend bool operator==(const Box&, const Box&) = default;
};

// ---- Where a layer may be painted
class Mask {
public:
    virtual ~Mask() = default;
    virtual bool editable(int x, int y) const = 0;
    virtual float coverage(int x, int y) const { return editable(x, y) ? 1.0f : 0.0f; }
};
using MaskPtr = std::shared_ptr<const Mask>;

// The six faces of a 64 x 48 cube net.
class CubeNetMask final : public Mask {
public:
    static constexpr int kWidth = 64, kHeight = 48, kFace = 16;
    struct Face {
        const char* name;
        int x, y;
    };
    static constexpr Face kFaces[] = {{"TOP", 16, 0}, {"LEFT", 0, 16}, {"FRONT", 16, 16}, {"RIGHT", 32, 16}, {"BACK", 48, 16}, {"BOTTOM", 16, 32}};
    static constexpr bool is_net(int width, int height) { return width == kWidth && height == kHeight; }
    static MaskPtr for_size(int width, int height);  // null unless it is one
    bool editable(int x, int y) const override;
};

// The pixels a polygon touches.
class PolygonMask final : public Mask {
public:
    PolygonMask(int width, int height, std::vector<float> xs, std::vector<float> ys);  // in pixels; at least three points
    // The points go from 0 to 1 over this part of the texture (u0, v0, u1, v1).
    static std::shared_ptr<const PolygonMask> of_region(int width, int height, const std::array<float, 4>& uv, const std::vector<float>& xs, const std::vector<float>& ys);

    bool editable(int x, int y) const override { return x >= 0 && y >= 0 && x < width_ && y < height_ && inside_[at(x, y)]; }
    const std::vector<float>& xs() const { return xs_; }
    const std::vector<float>& ys() const { return ys_; }

private:
    std::size_t at(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x); }
    void walk(float x0, float y0, float x1, float y1);
    void touch(float x, float y);
    void mark(int x, int y);
    bool within(float x, float y) const;

    int width_, height_;
    std::vector<float> xs_, ys_;
    std::vector<char> inside_;
};

// Both of them.
class BothMasks final : public Mask {
public:
    BothMasks(MaskPtr a, MaskPtr b) : a_(std::move(a)), b_(std::move(b)) {}
    bool editable(int x, int y) const override { return a_->editable(x, y) && b_->editable(x, y); }
    float coverage(int x, int y) const override;
    const MaskPtr& first() const { return a_; }
    const MaskPtr& second() const { return b_; }

private:
    MaskPtr a_, b_;
};

// ---- What is selected
class Selection {
public:
    // Two of different kinds are never the same, whatever they contain.
    enum class Kind { rectangle, painted, transformed };

    static std::shared_ptr<const Selection> rectangle(int x0, int y0, int x1, int y1);  // both corners belong to it, in any order
    static std::shared_ptr<const Selection> of_points(const std::vector<Point>& points);
    static std::shared_ptr<const Selection> of_mask(Kind kind, const Box& bounds, std::vector<char> mask);

    Kind kind() const { return kind_; }
    const Box& bounds() const { return bounds_; }
    bool empty() const { return count_ == 0; }
    bool contains(int x, int y) const {
        if (!bounds_.contains(x, y)) return false;
        return mask_.empty() || mask_[static_cast<std::size_t>((y - bounds_.y) * bounds_.w + (x - bounds_.x))];
    }
    friend bool operator==(const Selection&, const Selection&) = default;

private:
    Kind kind_ = Kind::rectangle;
    Box bounds_;
    std::vector<char> mask_;  // empty: all of the bounds
    int count_ = 0;
};
using SelectionPtr = std::shared_ptr<const Selection>;  // null: nothing is selected
bool same(const SelectionPtr& a, const SelectionPtr& b);

// ---- Pixels
class Pixels {
public:
    Pixels(int width, int height, Color fill = kTransparent);  // throws std::invalid_argument when a side is not positive

    int width() const { return width_; }
    int height() const { return height_; }
    bool has(int x, int y) const { return x >= 0 && y >= 0 && x < width_ && y < height_; }
    Color at(int x, int y) const { return has(x, y) ? data_[index(x, y)] : kTransparent; }
    Color at(std::size_t i) const { return data_[i]; }
    const std::vector<Color>& all() const { return data_; }
    std::size_t index(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x); }

    // Whatever is masked or selected; outside it does nothing.
    void put(int x, int y, Color c) {
        if (has(x, y)) data_[index(x, y)] = c, touch();
    }
    void put(std::size_t i, Color c);
    void fill(Color c);
    void replace(std::vector<Color> all);  // of the same size

    MaskPtr mask;  // null: everything may be painted
    bool editable(int x, int y) const { return has(x, y) && (!mask || mask->editable(x, y)); }
    float coverage(int x, int y) const { return !has(x, y) ? 0.0f : mask ? mask->coverage(x, y) : 1.0f; }

    Pixels resized(int width, int height) const;  // the nearest pixel; without the mask
    std::uint64_t revision() const { return revision_; }  // another one after every change, and never one that other pixels had

private:
    void touch();

    int width_, height_;
    std::vector<Color> data_;
    std::uint64_t revision_ = 0;
};
using PixelsPtr = std::shared_ptr<Pixels>;

// ---- An edit of pixels: what was there, and what is there now
class Stroke {
public:
    explicit Stroke(PixelsPtr pixels) : pixels_(std::move(pixels)) {}

    const PixelsPtr& pixels() const { return pixels_; }
    void record(int x, int y, Color before, Color after);  // the first `before` counts, and the last `after`
    bool empty() const { return entries_.empty(); }
    std::size_t size() const { return entries_.size(); }
    // Puts it there, but only where the mask and the selection let it.
    void apply(const Selection* selection);
    void undo();
    void redo();

private:
    struct Entry {
        std::size_t at;
        Color before, after;
    };
    PixelsPtr pixels_;
    std::vector<Entry> entries_;
    std::vector<std::uint32_t> where_;  // by pixel: its entry + 1; while it is painted
    bool settled_ = false;  // undone once: what never landed is gone from it
};

// Pixels as somebody paints on them: nothing happens beyond the mask or the selection.
struct Surface {
    Pixels& pixels;
    const Selection* selection = nullptr;
    Stroke* stroke = nullptr;  // where it is recorded; null: only for now

    bool allows(int x, int y) const {
        return pixels.editable(x, y) && (!selection || selection->empty() || selection->contains(x, y));
    }
    void put(int x, int y, Color c) const {
        if (allows(x, y)) pixels.put(x, y, c);
    }
    // Mixed in by how much of the pixel is covered, and recorded.
    void paint(int x, int y, Color c, float coverage) const;
};

// ---- Shapes drawn pixel by pixel, for scripts (tex_*). Each returns the sum of what `write` returned.
using Writer = std::function<int(int x, int y, Color c)>;
int draw_ellipse(const Writer& write, const Box& in, Color c, bool filled);
int draw_rectangle(const Writer& write, const Box& at, Color c, bool filled);
// Only what of it lies in `canvas`: for a shape that may be far larger than that.
int draw_ellipse_on(const Box& canvas, const Writer& write, const Box& in, Color c, bool filled);
int draw_rectangle_on(const Box& canvas, const Writer& write, const Box& at, Color c, bool filled);
int draw_line(const Writer& write, Point from, Point to, Color c);
int draw_flood(const Pixels& pixels, const Writer& write, const std::function<bool(int x, int y)>& passable, Point from, Color c);
// Around what is opaque, or its own rim. Without a colour: a darker one of what is beside it.
int draw_outline(const Pixels& pixels, const Writer& write, bool inside, std::optional<Color> c);
Color outline_of(Color c);

}  // namespace mason::editor::paint
