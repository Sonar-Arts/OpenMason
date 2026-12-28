// A canvas of nodes and the links between them, to look at and to work on with the mouse. Whoever has the graph gives a picture
// of it each frame, and does what is reported back: the canvas changes nothing itself. It keeps how far it is moved and zoomed,
// and what is chosen.
//
//   left        chooses, moves what is chosen, draws a frame around several, links from pin to pin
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
    };
    struct Node {
        std::string id, title;
        std::string note;  // under the title; there must be room: a node without inputs has it
        double x = 0, y = 0, width = 190;
        double height = 0;  // 0: as its pins need
        ImVec4 color{0.35f, 0.35f, 0.38f, 1};  // of the title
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
    enum class Style {
        pins,   // curves from the outputs of nodes to inputs
        arrows  // from node to node. Shift or Ctrl and a drag from one to another makes a new one
    };
    struct Picture {
        std::vector<Node> nodes;
        std::vector<Link> links;
        Style style = Style::pins;
    };

    // What somebody did.
    struct NewLink {
        int from = -1, output = 0, to = -1, input = 0;
    };
    struct Done {
        std::vector<std::pair<std::string, CanvasPoint>> moved;  // where these are now. It goes on until the mouse is let go
        std::optional<NewLink> linked;
        std::string opened;                // a double click on it
        std::optional<CanvasPoint> menu;  // for this place, or for what is chosen
        bool chose = false;                // something else, or nothing
        bool remove = false;
    };
    Done draw(const char* id, const Picture& picture, ImVec2 size);

    void frame() { framed_ = ImVec2{}; }                 // everything into view, until somebody moves or zooms it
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
    void draw_grid(ImDrawList* draw, ImVec2 size) const;
    void draw_node(ImDrawList* draw, const Node& n, const CanvasBox& b, const CanvasView::Pin& pin, int at) const;
    // The line of an arrow, on screen; several between the same two lie side by side.
    std::pair<CanvasPoint, CanvasPoint> arrow(const Picture& p, std::size_t link) const;
    void press(const Picture& p, const CanvasView::Pin& pin, int box, const std::string& link, Done& done);
    void release(const Picture& p, const CanvasView::Pin& pin, int box, Done& done);

    CanvasView view_;
    std::optional<ImVec2> framed_ = ImVec2{};  // for this size; none: it is where somebody put it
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
