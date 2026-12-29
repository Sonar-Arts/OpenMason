// What somebody paints and selects with. A tool gets the mouse in pixels of the canvas: down, any number of drags, up.
#pragma once

#include "paint/symmetry.hpp"
#include "paint/transform.hpp"

#include <unordered_set>

namespace mason::editor::paint {

enum class ToolId { grabber, move, pencil, eraser, fill, picker, line, shapes, rectangle, selection_brush };

class Tool {
public:
    Tool(ToolId id, const char* name) : id_(id), name_(name) {}
    virtual ~Tool() = default;
    Tool(const Tool&) = delete;
    Tool& operator=(const Tool&) = delete;

    ToolId id() const { return id_; }
    const char* name() const { return name_; }
    virtual void down(const Surface& on, Point at, Color c) = 0;
    virtual void drag(const Surface& on, Point at, Color c) = 0;
    virtual void up(const Surface& on, Color c) = 0;
    virtual void reset() {}  // it was put away
    virtual int* brush() { return nullptr; }  // its size, for one that has any

private:
    ToolId id_;
    const char* name_;
};

inline constexpr int kMostBrush = 20;

// Moves the canvas under the mouse, which is the panel's to do.
class Grabber final : public Tool {
public:
    Grabber() : Tool(ToolId::grabber, "Grabber") {}
    void down(const Surface&, Point, Color) override { held_ = true; }
    void drag(const Surface&, Point, Color) override {}
    void up(const Surface&, Color) override { held_ = false; }
    void reset() override { held_ = false; }
    bool held() const { return held_; }

private:
    bool held_ = false;
};

class Pencil final : public Tool {
public:
    // The eraser is one that paints nothing.
    Pencil(ToolId id, const Symmetry& symmetry);
    void down(const Surface& on, Point at, Color c) override;
    void drag(const Surface& on, Point at, Color c) override;
    void up(const Surface&, Color) override { last_ = {-1, -1}; }
    int* brush() override { return &size_; }

private:
    void dab(const Surface& on, Point at, Color c) const;
    void line(const Surface& on, Point from, Point to, Color c) const;
    bool mirrors() const { return symmetry_.active() && symmetry_.is_on_for(id() == ToolId::eraser ? "EraserTool" : "PencilTool"); }

    const Symmetry& symmetry_;
    Point last_{-1, -1};
    int size_ = 1;
};

class Bucket final : public Tool {
public:
    Bucket() : Tool(ToolId::fill, "Fill") {}
    void down(const Surface& on, Point at, Color c) override;
    void drag(const Surface&, Point, Color) override {}
    void up(const Surface&, Color) override {}
};

class Picker final : public Tool {
public:
    Picker() : Tool(ToolId::picker, "Color Picker") {}
    void down(const Surface& on, Point at, Color) override { picked_ = on.pixels.at(at.x, at.y); }
    void drag(const Surface& on, Point at, Color) override { picked_ = on.pixels.at(at.x, at.y); }
    void up(const Surface&, Color) override {}
    Color picked() const { return picked_; }

private:
    Color picked_ = kBlack;
};

// From where the mouse went down to where it is. Until it is let go it is painted without being recorded, and taken back for each new end.
class Spanning : public Tool {
public:
    using Tool::Tool;
    void down(const Surface& on, Point at, Color c) override;
    void drag(const Surface& on, Point at, Color c) override;
    void up(const Surface& on, Color c) override;
    void reset() override;

protected:
    virtual void draw(const Surface& on, Point from, Point to, Color c) const = 0;
    void cover(const Surface& on, int x, int y, Color c, float coverage) const;

private:
    void keep(const Surface& on, int x, int y) const;
    void take_back(const Surface& on);

    Point from_{-1, -1}, to_{-1, -1};
    mutable std::vector<std::pair<Point, Color>> before_;
    mutable std::unordered_set<std::size_t> kept_;
};

class Line final : public Spanning {
public:
    Line() : Spanning(ToolId::line, "Line") {}

private:
    void draw(const Surface& on, Point from, Point to, Color c) const override;
};

class Shapes final : public Spanning {
public:
    enum class Shape { rectangle, ellipse, triangle };
    static constexpr std::array<const char*, 3> kNames{"Rectangle", "Ellipse", "Triangle"};

    explicit Shapes(const bool& filled) : Spanning(ToolId::shapes, "Shapes"), filled_(filled) {}
    Shape shape = Shape::rectangle;
    const char* shape_name() const { return kNames[static_cast<std::size_t>(shape)]; }

private:
    void draw(const Surface& on, Point from, Point to, Color c) const override;
    void ellipse(const Surface& on, const Box& in, Color c) const;
    void triangle(const Surface& on, const Box& in, Color c) const;
    const bool& filled_;
};

// Ends in something selected, or in nothing being selected.
class Selecting : public Tool {
public:
    using Tool::Tool;
    // What it made since the mouse went down, once. None: it made nothing; null: nothing is to be selected.
    std::optional<SelectionPtr> take() { return std::exchange(made_, std::nullopt); }
    virtual SelectionPtr shown() const = 0;  // while the mouse is down; may be null

protected:
    std::optional<SelectionPtr> made_;
};

class RectangleSelect final : public Selecting {
public:
    RectangleSelect() : Selecting(ToolId::rectangle, "Rectangle Selection") {}
    void down(const Surface&, Point at, Color) override { from_ = to_ = at, held_ = true, made_.reset(); }
    void drag(const Surface&, Point at, Color) override { to_ = held_ ? at : to_; }
    void up(const Surface&, Color) override;
    void reset() override { from_ = to_ = {-1, -1}, held_ = false, made_.reset(); }
    SelectionPtr shown() const override { return held_ ? Selection::rectangle(from_.x, from_.y, to_.x, to_.y) : nullptr; }

private:
    Point from_{-1, -1}, to_{-1, -1};
    bool held_ = false;
};

class SelectionBrush final : public Selecting {
public:
    enum class Way { add, subtract, replace };
    SelectionBrush() : Selecting(ToolId::selection_brush, "Selection Brush") {}
    void down(const Surface& on, Point at, Color) override;
    void drag(const Surface&, Point at, Color) override;
    void up(const Surface&, Color) override;
    void reset() override { held_ = false, made_.reset(), points_.clear(); }
    int* brush() override { return &size_; }
    SelectionPtr shown() const override;
    Way way = Way::add;  // of the next stroke

private:
    struct Hash {
        std::size_t operator()(const Point& p) const {
            return std::hash<std::uint64_t>{}(static_cast<std::uint64_t>(static_cast<std::uint32_t>(p.y)) << 32 | static_cast<std::uint32_t>(p.x));
        }
    };
    void dab(Point at);
    std::vector<Point> points() const { return {points_.begin(), points_.end()}; }

    std::unordered_set<Point, Hash> points_;
    Way now_ = Way::add;
    Point last_;
    bool held_ = false;
    int size_ = 1;
};

// Moves, scales and turns what is selected. The layer stays as it is until somebody confirms: until then `placed` floats over it.
class Move final : public Tool {
public:
    // What a transform does to the layer when it is confirmed.
    struct Pending {
        Lifted lifted;
        Placement placement;
        Placed placed;
        std::vector<Color> covered;  // what is under `placed`
        bool skip_transparent = true, pasted = false;
    };
    struct Options {
        bool skip_transparent = true;
        float turn_speed = 0.5f;  // degrees a pixel
    };

    explicit Move(const Options& options) : Tool(ToolId::move, "Move"), options_(options) {}
    void down(const Surface& on, Point at, Color) override;
    void drag(const Surface& on, Point at, Color) override;
    void up(const Surface& on, Color) override;
    void reset() override;

    Grip hovered = Grip::none;  // which the next `down` takes
    bool constrained = false;   // Shift: one direction, one scale for both sides, steps of 15 degrees

    // While the grip that turns is held the mouse is caught, and only how far it went sideways counts.
    bool turning() const { return turning_; }
    void turn(float dx);
    void let_go();  // of the mouse, and of what was moved
    void cancel() { reset(), pending_.reset(); }

    void selected(const SelectionPtr& now);  // something else is selected
    void lift(const Pixels& canvas, const SelectionPtr& selection, bool pasted);

    bool active() const { return drag_ || floats(); }
    bool floats() const { return !placed_.empty(); }
    Placement placement() const { return session_ ? session_->placement : Placement{}; }
    Grip held() const { return drag_ ? drag_->grip : Grip::none; }
    const std::optional<Pending>& pending() const { return pending_; }
    void forget_pending() { pending_.reset(); }
    // The layer with a hole where it was, over what is below, and what floats over both.
    Pixels preview(const Pixels& below, const Pixels& layer) const;

private:
    struct Session {
        Lifted lifted;
        bool pasted = false;
        Placement placement;
    };
    struct Drag {
        Grip grip = Grip::none;  // none: all of it is moved
        Placement before;
        Spot start, anchor, anchor_on_canvas;  // anchor: what stays where it is while it is scaled
    };
    void place_at(const Placement& p);
    Placement scaled(Spot to) const;

    const Options& options_;
    std::optional<Session> session_;
    std::optional<Drag> drag_;
    Placed placed_;
    std::optional<Pending> pending_;
    SelectionPtr last_;
    bool turning_ = false;
    float turned_ = 0;
};

}  // namespace mason::editor::paint
