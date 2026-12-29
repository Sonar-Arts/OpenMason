// What a behaviour graph looks like on its canvas, and what is typed for its values: without ImGui. Boxes with their pins, links, what is
// under the mouse beyond that (canvas_view.hpp). Java: uiPreview/graph GraphScene, GraphCanvasView, GraphValues, PinConnectPicker, PaletteSelection.
#pragma once

#include "uidoc/graph_session.hpp"
#include "view/canvas_view.hpp"

#include <algorithm>
#include <functional>

namespace mason::editor::uidoc {

struct GraphView {
    enum class Role { event, statement, pure, unknown };
    struct Pin {
        author::Port port;
        std::string label;  // of an input that nothing leads to with its value: "text = \"hi\""
        bool connected = false;
    };
    struct Node {
        std::string id, title, category;
        Role role = Role::unknown;
        std::vector<Pin> inputs = {}, outputs = {};
    };
    struct Link {
        author::GraphEdge edge;
        CanvasCurve curve;
        ui::PortType type = ui::PortType::kAny;  // of what it carries
        bool exec() const { return type == ui::PortType::kExec; }
    };
    std::vector<Node> nodes;
    std::vector<CanvasBox> boxes;  // of the nodes
    std::vector<Link> links;       // broken ones are not there: the checks tell of them

    int index_of(std::string_view node) const;  // -1: not there
    const Node* find(std::string_view node) const;
    const Pin& pin(const CanvasView::Pin& at) const;
    std::vector<CanvasCurve> curves() const;
};
// `measure`: how wide a text is, in units of the canvas.
GraphView graph_view(const GraphSession& s, const std::string& body, const std::function<double(const std::string&)>& measure);
int pin_index(const std::vector<GraphView::Pin>& pins, std::string_view name);  // -1: not there

// --- Comments: frames that are taken by their title or the grip in their corner, so that what is in them stays within reach ---
inline constexpr double kCommentTitle = 24, kCommentGrip = 16;
struct CommentHit {
    int comment = -1;  // in the list; -1: none
    bool grip = false;
};
CommentHit comment_at(const CanvasView& view, const std::vector<author::GraphComment>& comments, CanvasPoint screen);  // the last of several

// --- Values ---
std::string short_text(const ui::Value& v);  // beside a pin, on one line
std::string edit_text(const ui::Value& v);   // in a field
std::optional<ui::Value> parse_literal(ui::PortType type, const std::string& text);  // none: it does not fit

// --- "Drag a pin into empty space" ---
// The port of a new node that a dragged pin is linked to: of its type rather than one it converts to. "": none fits.
std::string port_for(const author::Port& dragged, bool dragged_output, const author::Ports& candidate);

// Which row of a list that is filtered while somebody types is lit. It stops at both ends.
class LitRow {
public:
    bool set_count(int count);  // true, and the first one again, when that is another number than before
    void set(int row) { row_ = count_ == 0 ? 0 : std::clamp(row, 0, count_ - 1); }
    void move(int by) { set(row_ + by); }
    int row() const { return row_; }
    bool lit(int row) const { return count_ > 0 && row == row_; }

private:
    int count_ = 0, row_ = 0;
};

}  // namespace mason::editor::uidoc
