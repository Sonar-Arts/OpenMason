// The hand that paints: the tools, the colour, the symmetry and the clipboard, which stay the same whatever texture is in front. Without a
// window: the canvas panel tells it where the mouse is, and tests and scripts do the same.
#pragma once

#include "paint/texture_document.hpp"
#include "paint/tools.hpp"

namespace mason::editor::paint {

class Painter {
public:
    Painter();
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    // ---- What it paints on
    TextureDocument* texture() const { return texture_; }
    // Null: nothing is open. What was moved and not confirmed is settled first, so call this while the one before is still there.
    void show(TextureDocument* texture);

    // ---- What it paints with
    const std::vector<std::unique_ptr<Tool>>& tools() const { return tools_; }  // in the order of the strip
    Tool& tool() const { return *tool_; }
    void take(ToolId id);
    template <typename T>
    T& get(ToolId id) const { return static_cast<T&>(*tools_[static_cast<std::size_t>(id)]); }
    Move& moving() const { return get<Move>(ToolId::move); }
    Shapes& shapes() const { return get<Shapes>(ToolId::shapes); }

    Color color = kBlack;
    Symmetry symmetry;
    bool fill_shapes = true;
    Move::Options move_options;
    std::function<void(Color)> on_picked;  // from the canvas
    std::function<void(Color)> on_used;    // something was painted with it

    // ---- The mouse, each frame it is over the canvas
    struct Mouse {
        Point at;  // the pixel, also beside the canvas
        bool left = false, right = false, panning = false;
        bool shift = false, ctrl = false, alt = false;
    };
    void mouse(const Mouse& m);
    bool painting() const { return stroke_ != nullptr; }

    // The picture as it is now, with what floats over it.
    std::shared_ptr<const Pixels> shown() const;
    // What is drawn as selected: while somebody selects that, and nothing while it is moved, which has its own frame.
    SelectionPtr shown_selection() const;

    // ---- Commands. Each does nothing when there is nothing for it to do.
    void copy();
    void cut();
    void paste();
    void erase_selected();
    void deselect();
    void confirm();  // Enter
    void cancel();   // Escape
    void settle();   // confirms what is moved, before something else happens
    bool can_paste() const { return clipboard_.has_value(); }
    bool pasting() const { return pasting_; }
    // A picture somebody dropped as a new layer on top, to be moved into place.
    void drop_pictures(const std::vector<std::pair<std::string, Pixels>>& pictures);
    void lift_imported(const Box& at);

private:
    void end_paste();  // back to the tool before
    void put_down();   // what is moved, as a step

    std::vector<std::unique_ptr<Tool>> tools_;
    Tool* tool_ = nullptr;
    TextureDocument* texture_ = nullptr;
    std::shared_ptr<Stroke> stroke_;
    bool was_down_ = false;
    int button_ = -1;  // which one paints: 0 left, 1 right
    PixelsPtr moved_;  // the layer that was active when the mouse let go of what is moved
    struct Copied {
        Pixels pixels;
        int x, y;
    };
    std::optional<Copied> clipboard_;
    bool pasting_ = false;
    Tool* before_paste_ = nullptr;
    mutable std::shared_ptr<const Pixels> floating_;
};

// The noise filter while somebody tries it: the layer shows it, and only accepting makes it a step.
class NoisePreview {
public:
    bool active() const { return pixels_ != nullptr; }
    const std::weak_ptr<Document>& on() const { return on_; }
    void start(const std::shared_ptr<TextureDocument>& texture, const NoiseSettings& s);
    void update(const NoiseSettings& s);
    void accept();
    void cancel();

private:
    std::shared_ptr<TextureDocument> texture() const { return std::static_pointer_cast<TextureDocument>(on_.lock()); }
    void take_back(TextureDocument& t);
    std::weak_ptr<Document> on_;
    PixelsPtr pixels_;
    SelectionPtr selection_;  // when it began
    std::vector<Color> before_;
};

}  // namespace mason::editor::paint
