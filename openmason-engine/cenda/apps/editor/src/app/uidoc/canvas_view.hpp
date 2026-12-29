// The canvas of the designer: the running document as the engine paints it, moved and zoomed, with what the editor draws over it. In design
// the mouse works on the document's elements; in a preview it, the wheel and the keys are the document's own. Java: CanvasView.
#pragma once

#include "app/key_tap.hpp"
#include "app/uidoc/shared.hpp"
#include "uidoc/drop_targets.hpp"
#include "uidoc/snap.hpp"
#include "view/ui_surface.hpp"

namespace mason::editor::uiwork {

class CanvasView {
public:
    explicit CanvasView(Shared& shared) : s_(shared) {}

    void draw(float width, float height, bool window_focused, float seconds);  // of the document in front, at the cursor
    void let_go();  // no key goes to a preview any more
    bool dragging() const { return drag_ != Drag::none && moved_; }
    bool preview_has_keyboard() const { return preview_has_keyboard_; }
    std::optional<ImVec2> pointer() const;  // in logical pixels of the document; none: it is not over the canvas

private:
    enum class Drag { none, marquee, move, move_in_flow, resize };
    struct Now {  // this frame's
        UiDocument& doc;
        Stage& stage;
        DocumentView& view;
        CanvasTransform& at;  // the view's
        ImDrawList& dl;
        bool hovered;
        ImVec2 mouse;
    };
    struct Held {  // an element that is dragged, as it was at the start
        std::string key;
        Box box;
        ImVec2 offset;
    };

    // The picture and what is around it: canvas_view.cpp
    void draw_backdrop(const Now& n, ImVec2 from, ImVec2 to) const;
    void draw_document(const Now& n, float seconds);
    void draw_rulers(const Now& n, ImVec2 at, ImVec2 size) const;
    void pan_and_zoom(const Now& n);
    void run_preview(const Now& n, bool window_focused);
    void frame_selection(const Now& n, ImVec2 room) const;
    ImVec2 screen(const Now& n, float x, float y) const { return {n.at.to_screen_x(x), n.at.to_screen_y(y)}; }

    // The mouse on the elements: canvas_design.cpp
    void design(const Now& n, Screen& ui);
    bool press(const Now& n, Screen& ui, const std::string& hit);  // false: nothing begins
    void begin_drag(const Now& n, Screen& ui);
    void update_drag(const Now& n, Screen& ui, float dx, float dy);
    void drag_marquee(const Now& n, Screen& ui);
    void drag_elements(const Now& n, Screen& ui, float dx, float dy, const SnapSettings& snap);
    void drag_handle(const Now& n, Screen& ui, float dx, float dy, const SnapSettings& snap);
    void end_drag(const Now& n);
    void cancel_drag(const Now& n);
    void reset_drag(const Now& n);
    std::string pick(const Now& n, Screen& ui, bool deep) const;  // "": nothing
    std::optional<ResizeHandle> handle_under(const Now& n, Screen& ui) const;
    std::vector<Box> snap_targets(Screen& ui, const Names& moving) const;
    CanvasElements elements(Screen& ui) const;
    void drop_from_palette(const Now& n, Screen& ui);
    bool is_held(std::string_view key) const;

    // Over the picture: canvas_overlays.cpp
    void draw_overlays(const Now& n, Screen& ui) const;
    void draw_selection(const Now& n, Screen& ui) const;
    void draw_drag(const Now& n, Screen& ui) const;
    void draw_drop(const Now& n, Screen& ui, const Drop& drop) const;
    void draw_size(const Now& n, const Box& box) const;
    void draw_tag(const Now& n, Screen& ui, const Element& el, bool selected) const;
    void draw_spacing(const Now& n, const Element& el) const;
    void draw_flex(const Now& n, const Element& el) const;
    void draw_anchors(const Now& n, const Element& el) const;

    Shared& s_;
    struct Surface {
        std::weak_ptr<UiDocument> document;
        std::unique_ptr<UiSurface> picture;
    };
    std::map<const UiDocument*, Surface> surfaces_;

    Drag drag_ = Drag::none;
    bool moved_ = false;  // far enough to be a drag
    bool edited_ = false;
    std::uint64_t revision_at_start_ = 0;
    ImVec2 pressed_at_;
    std::string pressed_;  // the element
    std::vector<Held> held_;
    ResizeHandle handle_;
    std::vector<Guide> guides_;
    std::optional<Drop> drop_;
    Keys marquee_base_;
    bool right_drag_ = false;  // the right button moved the canvas: letting it go opens no menu

    ImVec2 last_room_;
    std::optional<ImVec2> pointer_;  // in device pixels of the document

    std::optional<KeyTap> keys_;  // while a preview shows
    bool preview_had_focus_ = false, preview_has_keyboard_ = false;
    std::optional<ImVec2> last_mouse_;  // what the preview was told
    bool last_over_ = false;
};

// 1, 1.25, 0.5: with at most two digits behind the point.
std::string short_number(float v);
// Java's Math.round.
inline int whole(float v) { return static_cast<int>(std::floor(static_cast<double>(v) + 0.5)); }

}  // namespace mason::editor::uiwork
