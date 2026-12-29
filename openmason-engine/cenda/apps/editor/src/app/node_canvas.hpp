// A canvas of nodes and the links between them, to look at and to work on with the mouse. Whoever has the graph gives a picture
// of it each frame, and does what is reported back: the canvas changes nothing itself. It keeps how far it is moved and zoomed,
// and what is chosen. How it looks is the caller's too (Style): each canvas of the Java editor has colours of its own.
//
//   left        chooses, moves what is chosen, links from an output to an input
//   Ctrl, Shift and left    one more or one less, a frame around several, a link that begins at its input
//   middle, right, wheel    move and zoom; right without moving asks for a menu
//   Delete      asks to take away what is chosen
#pragma once

#include "view/canvas_view.hpp"

#include <imgui.h>

#include <map>
#include <optional>
#include <set>

namespace mason::editor {

class NodeCanvas {
public:
    struct Pin {
        std::string label;
        bool faint = false;  // of an input that is not there yet
        bool open = false;   // nothing is linked to it, and something has to be (Style::zoomed)
    };
    struct Node {
        std::string id, title;
        std::string note;  // the second line of a node without pins; with Style::zoomed what stands beside its output, or below without one
        double x = 0, y = 0, width = 190;
        double height = 0;  // 0: as its pins need. Else it has none, and is all one colour
        ImVec4 color{0.35f, 0.35f, 0.38f, 1};  // of the title, or of all of it
        std::vector<Pin> inputs, outputs;
        float live = 0;                        // how much it does right now, 0 .. 1
        bool wrong = false, marked = false, round = false;
    };
    struct Link {
        std::string id;
        int from = -1, output = 0, to = -1, input = 0;  // nodes, and their pins. Arrows: from -1 comes from anywhere
        float live = 0;
        std::string label;  // of an arrow
    };
    // What it looks like. Lengths are in pixels, whatever the zoom, and so are the texts.
    struct Style {
        enum class Links {
            pins,   // curves from the outputs of nodes to inputs
            arrows  // from node to node. Shift or Ctrl and a drag from one to another makes a new one
        } links = Links::pins;
        bool output_above = false;  // the outputs are beside the titles
        bool mouse_only = false;    // Delete counts only while the mouse is over the canvas, not whenever its window has the focus

        ImVec4 ground{0.09f, 0.1f, 0.12f, 1}, grid{1, 1, 1, 0.035f};
        ImVec4 node{0.16f, 0.17f, 0.2f, 0.97f}, edge{0.3f, 0.32f, 0.38f, 1};
        ImVec4 link{0.55f, 0.58f, 0.65f, 0.9f}, live_link{0.4f, 0.9f, 0.5f, 1};
        ImVec4 chosen{0.3f, 0.75f, 1, 1}, wrong{0.95f, 0.35f, 0.3f, 1}, marked{0.95f, 0.8f, 0.35f, 1}, live{0.4f, 0.95f, 0.5f, 1};
        ImVec4 title{1, 1, 1, 1}, label{0.8f, 0.82f, 0.88f, 1}, faint{0.5f, 0.52f, 0.58f, 1}, note{0.6f, 0.63f, 0.7f, 1};
        ImVec4 input{0.85f, 0.85f, 0.9f, 1}, output{0.95f, 0.8f, 0.35f, 1};
        float bold = 2;          // the edge of what is chosen, wrong or marked
        float link_width = 2;    // 3 when it is chosen
        double margin = 40;      // around everything, when all of it is brought into view
        double readable = 0.45;  // zoomed out further, nodes with pins have no texts
        double labelled = 0.6;   // and arrows none

        // The look of the FX graph: texts, pins and links become smaller and larger with the nodes, a link is pulled off the input it
        // leads to, and the whole stays in view while the canvas changes its size, until somebody moves something.
        bool zoomed = false;
        double most = 1.2;    // zoomed in no further to bring everything into view
        double least = 0;     // and out no further: then its upper left corner shows
        double wheel = 1.12;  // a notch
        ImVec4 hot{1, 0.85f, 0.35f, 1}, open{0.95f, 0.45f, 0.4f, 1};  // pins the mouse is on, and Pin::open
    };
    struct Picture {
        std::vector<Node> nodes;
        std::vector<Link> links;
        Style style;
        std::optional<CanvasBox> whole;  // what is to be seen of it at first; none: all nodes
    };

    // What somebody did.
    struct NewLink {
        int from = -1, output = 0, to = -1, input = 0;
    };
    struct Done {
        std::vector<std::pair<std::string, CanvasPoint>> moved;  // where these are now. It goes on until the mouse is let go
        std::optional<NewLink> linked;
        std::string pulled;                // the link that was just pulled off (Style::zoomed). It may be linked anew at the end
        std::string opened;                // a double click on it
        std::optional<CanvasPoint> menu;  // for this place, or for what is chosen
        std::string under;                 // the node the mouse is on
        bool chose = false;                // something else, or nothing
        bool remove = false;
    };
    Done draw(const char* id, const Picture& picture, ImVec2 size);

    void frame() { framed_ = moved_ = false; }                    // everything into view, as soon as there is something
    void show(const std::string& node) { show_ = node; }  // into the middle, when it is out of view
    void choose(const std::string& node);                 // "" = nothing
    const std::set<std::string>& chosen() const { return nodes_; }
    std::string chosen_node() const { return nodes_.size() == 1 ? *nodes_.begin() : ""; }  // the only one
    const std::string& chosen_link() const { return link_; }
    void choose_link(const std::string& link) { nodes_.clear(), link_ = link; }

    // Where things were on screen in the last picture; {0, 0} for what is not there.
    ImVec2 place_of(const std::string& node) const;
    ImVec2 place_of_pin(const std::string& node, bool output, int index) const;
    ImVec2 on_screen(CanvasPoint p) const;

private:
    enum class Drag { none, pan, nodes, link, area };
    CanvasPoint from_mouse() const;  // on screen, from the canvas's corner
    // What the mouse is on: nodes and links by their place in the picture, -1 for none.
    struct Under {
        CanvasView::Pin input, output;
        int box = -1, link = -1;
    };
    Under under(const Picture& p, CanvasPoint mouse) const;
    // From where to where a link goes, on screen.
    std::pair<CanvasPoint, CanvasPoint> ends(const Picture& p, const Link& l) const;
    void bring_into_view(const Picture& p, ImVec2 size);
    void draw_grid(ImDrawList* draw, ImVec2 size, const Style& style) const;
    void draw_curve(ImDrawList* draw, const Picture& p, const Link& l) const;
    void draw_arrow(ImDrawList* draw, const Picture& p, const Link& l) const;
    void draw_node(ImDrawList* draw, const Node& n, const CanvasBox& b, const Style& style) const;
    void draw_pins(ImDrawList* draw, const Node& n, int at, const Style& style, const Under& hot) const;
    void draw_zoomed_curve(ImDrawList* draw, CanvasPoint from, CanvasPoint to, const ImVec4& color, float width) const;  // points of the canvas
    void draw_zoomed_node(ImDrawList* draw, const Node& n, int at, const Style& style, const Under& hot) const;
    void press(const Picture& p, const Under& at, Done& done);
    void release(const Picture& p, const Under& at, Done& done);

    CanvasView view_;
    bool framed_ = false, moved_ = false;  // moved_: by somebody
    ImVec2 framed_for_{};  // the canvas's size then, while it may still change: a panel that just opened gets its own in the next frame
    std::set<std::string> nodes_, before_;  // before_: what was chosen when an area was begun
    std::string link_, only_, show_;

    Drag drag_ = Drag::none;
    CanvasPoint pressed_;                         // on screen
    std::map<std::string, CanvasPoint> started_;  // where the nodes were that are moved
    CanvasView::Pin link_from_;

    ImVec2 origin_{};
    std::vector<CanvasBox> boxes_;
    std::map<std::string, std::size_t> index_;
};

}  // namespace mason::editor
