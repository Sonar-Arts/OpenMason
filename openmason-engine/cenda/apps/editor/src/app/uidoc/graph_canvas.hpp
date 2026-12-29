// The canvas of a behaviour graph: pins with the colour of what they carry, comment frames that take their nodes along, groups, breakpoints and what the
// running graph does. Java: GraphCanvasPanel, GraphPalettePopup. Its geometry is the one of every canvas here (view/canvas_view.hpp); what the mouse does and
// how it is drawn is its own: hardly anything of NodeCanvas (app/node_canvas.hpp) is the same.
//
//   left        a pin: links; a node: chooses and moves; a comment's title or corner: moves and resizes it; else an area
//   Ctrl        one more or one less; an area adds to what is chosen
//   Alt         a click on a pin or a link takes links away
//   middle, or Space and left, wheel    move and zoom
//   right       what there is to do with a node or comment; else the palette
#pragma once

#include "app/uidoc/graph_state.hpp"

namespace mason::editor::uiwork {

// The nodes one can add, found by typing. Opened by a right click, or by a pin that is let go over nothing: then only those it can be linked to.
class GraphPalette {
public:
    struct Source {  // the pin that was dragged
        std::string node;
        author::Port port;
        bool output = false;
    };
    void open(CanvasPoint at, std::optional<Source> from = std::nullopt);
    std::string draw(GraphState& st);  // the node that was just added, else ""

private:
    void look(const GraphState& st);
    std::string add(GraphState& st, const author::PaletteEntry& entry);

    std::string query_;
    std::optional<std::string> looked_for_;  // none: look again
    std::string looked_in_;
    LitRow lit_;
    std::vector<author::PaletteEntry> found_;
    CanvasPoint at_;
    std::optional<Source> from_;
    bool open_ = false, focus_ = false;
};

class GraphCanvas {
public:
    void draw(GraphState& st, bool focused);  // into the room there is. focused: keys go to its window
    void frame_all(GraphState& st);

    // Where things were on screen in the last picture; {0, 0} for what is not there.
    ImVec2 place_of(GraphState& st, const std::string& node) const;
    ImVec2 place_of_pin(GraphState& st, const std::string& node, bool output, const std::string& port) const;
    ImVec2 on_screen(const GraphCamera& view, CanvasPoint p) const;

private:
    enum class Drag { none, nodes, area, pan, link, comment, comment_size };

    void look(const GraphState& st);  // at the graph as it is now
    void frame(GraphCamera& view, std::span<const CanvasBox> boxes) const;
    CanvasPoint mouse() const;
    int link_at(const GraphCamera& view, CanvasPoint mouse) const;

    void input(GraphState& st, bool hovered);
    void begin(Drag what, int button);
    void press(GraphState& st, CanvasPoint at);
    void press_right(GraphState& st, CanvasPoint at);
    void drag(GraphState& st, CanvasPoint at);
    void release(GraphState& st, CanvasPoint at, Drag what);
    void keys(GraphState& st, bool hovered);
    void remove_chosen(GraphState& st);
    void duplicate(GraphState& st);
    void node_menu(GraphState& st);
    void comment_menu(GraphState& st);

    using Problems = std::map<std::string, std::vector<const author::GraphDiagnostic*>, std::less<>>;  // by node
    void paint(GraphState& st, bool hovered);
    void paint_grid(ImDrawList* dl, const GraphCamera& view) const;
    void paint_comments(ImDrawList* dl, const GraphState& st, const GraphCamera& view) const;
    void paint_groups(ImDrawList* dl, const GraphState& st, const GraphCamera& view) const;
    void paint_links(ImDrawList* dl, const GraphState& st, const GraphCamera& view, int hot) const;
    void paint_new_link(ImDrawList* dl, const GraphState& st, const GraphCamera& view) const;
    void paint_node(ImDrawList* dl, const GraphState& st, const GraphCamera& view, std::size_t node, const Problems& problems, const Names& paused) const;
    void paint_pins(ImDrawList* dl, const GraphCamera& view, std::size_t node) const;
    void paint_curve(ImDrawList* dl, const GraphCamera& view, const CanvasCurve& c, ImU32 color, float width) const;
    void paint_text(ImDrawList* dl, const GraphCamera& view, ImVec2 at, ImU32 color, const std::string& s, float size = 1) const;
    void pin_tooltip(const GraphState& st, const GraphCamera::Pin& at) const;

    GraphPalette palette_;
    // The graph as it is drawn, and what it was made from.
    GraphView seen_;
    ArchivePtr seen_document_;
    std::string seen_graph_, seen_body_;
    float seen_letters_ = 0;
    ImVec2 origin_{}, size_{};

    Drag drag_ = Drag::none;
    int button_ = 0, drags_ = 0;
    CanvasPoint rest_;     // of a movement that is no whole unit yet
    CanvasPoint corner_;   // of an area
    Keys chosen_before_;   // an area adds to these
    GraphPalette::Source link_;
    std::string comment_, menu_node_, menu_comment_;
    bool space_ = false;
};

ImU32 graph_hex(const std::string& hex);  // "#RRGGBB" or "#RRGGBBAA"; 0 for anything else, and for no colour at all

}  // namespace mason::editor::uiwork
