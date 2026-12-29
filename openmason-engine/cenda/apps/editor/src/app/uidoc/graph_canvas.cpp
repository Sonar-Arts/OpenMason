#include "app/uidoc/graph_canvas.hpp"

#include "app/cards.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uiwork {

namespace {

constexpr const char *kNodeMenu = "##graphNodeMenu", *kCommentMenu = "##graphCommentMenu";
constexpr float kPinReach = 10, kLinkReach = 7;

double unit() { return static_cast<double>(points(1)); }  // pixels of one of the canvas's own at 100 %

std::vector<author::GraphComment> comments_of(const GraphState& st) {
    std::vector<author::GraphComment> out;
    for (const author::GraphComment& c : st.session->layout().comments) {
        if (c.function == st.body) out.push_back(c);
    }
    return out;
}

const author::GraphComment* find_comment(const GraphState& st, const std::string& id) {
    const auto& all = st.session->layout().comments;
    const auto c = std::ranges::find(all, id, &author::GraphComment::id);
    return c == all.end() ? nullptr : &*c;
}

Keys with_groups(const GraphState& st, const std::string& node) {
    Keys out{node};
    for (const author::GraphGroup& g : st.session->groups_of(st.body, node)) out.insert(out.end(), g.nodes.begin(), g.nodes.end());
    return out;
}

void choose(GraphState& st, const std::string& node) {
    for (const std::string& n : with_groups(st, node)) st.add(n);
}

}  // namespace

// --- Every frame ------------------------------------------------------------------------------------------

void GraphCanvas::draw(GraphState& st, bool focused) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    size_ = {std::max(64.f, room.x), std::max(64.f, room.y)};
    origin_ = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##graphCanvas", size_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    GraphCamera& view = st.view();
    look(st);
    if (const int n = seen_.index_of(std::exchange(st.frame_node, {})); n >= 0) {
        const CanvasBox& b = seen_.boxes[static_cast<std::size_t>(n)];
        const CanvasBox around{b.x - 120, b.y - 80, b.width + 240, b.height + 160};
        view.frame(std::span(&around, 1), static_cast<double>(size_.x), static_cast<double>(size_.y), 1.25 * unit(), 20 * unit());
        st.frame_all = false;
    }
    if (std::exchange(st.frame_all, false)) frame(view, seen_.boxes);

    space_ = focused && ImGui::IsKeyDown(ImGuiKey_Space);
    input(st, hovered);
    if (focused && !ImGui::GetIO().WantTextInput) keys(st, hovered);
    look(st);
    paint(st, hovered);

    if (const std::string added = palette_.draw(st); !added.empty()) st.choose_only(added);
    node_menu(st);
    comment_menu(st);
}

void GraphCanvas::look(const GraphState& st) {
    const float letters = ImGui::GetFontSize();
    if (seen_document_ == st.session->document() && seen_graph_ == st.graph() && seen_body_ == st.body && seen_letters_ == letters) return;
    seen_ = graph_view(*st.session, st.body, [](const std::string& s) { return static_cast<double>(ImGui::CalcTextSize(s.data(), s.data() + s.size()).x) / unit(); });
    seen_document_ = st.session->document();
    seen_graph_ = st.graph();
    seen_body_ = st.body;
    seen_letters_ = letters;
}

void GraphCanvas::frame(GraphCamera& view, std::span<const CanvasBox> boxes) const {
    if (!boxes.empty()) return view.frame(boxes, static_cast<double>(size_.x), static_cast<double>(size_.y), 1.25 * unit(), 60 * unit());
    view = {};
    view.set_zoom(unit());
    view.pan(40 * unit(), 40 * unit());
}

void GraphCanvas::frame_all(GraphState& st) {
    look(st);
    frame(st.view(), seen_.boxes);
}

CanvasPoint GraphCanvas::mouse() const {
    const ImVec2 m = ImGui::GetIO().MousePos;
    return {static_cast<double>(m.x - origin_.x), static_cast<double>(m.y - origin_.y)};
}

ImVec2 GraphCanvas::on_screen(const GraphCamera& view, CanvasPoint p) const {
    const CanvasPoint s = view.to_screen(p);
    return {origin_.x + static_cast<float>(s.x), origin_.y + static_cast<float>(s.y)};
}

ImVec2 GraphCanvas::place_of(GraphState& st, const std::string& node) const {
    const int n = seen_.index_of(node);
    return n < 0 ? ImVec2() : on_screen(st.view(), seen_.boxes[static_cast<std::size_t>(n)].middle());
}

ImVec2 GraphCanvas::place_of_pin(GraphState& st, const std::string& node, bool output, const std::string& port) const {
    const int n = seen_.index_of(node);
    if (n < 0) return {};
    const GraphView::Node& at = seen_.nodes[static_cast<std::size_t>(n)];
    const int pin = pin_index(output ? at.outputs : at.inputs, port);
    return pin < 0 ? ImVec2() : on_screen(st.view(), seen_.boxes[static_cast<std::size_t>(n)].pin(output, pin));
}

int GraphCanvas::link_at(const GraphCamera& view, CanvasPoint at) const { return view.curve_at(seen_.curves(), at, static_cast<double>(points(kLinkReach))); }

// --- The mouse --------------------------------------------------------------------------------------------

void GraphCanvas::input(GraphState& st, bool hovered) {
    const CanvasPoint at = mouse();
    if (drag_ == Drag::none && hovered) {
        if (const float wheel = ImGui::GetIO().MouseWheel; wheel != 0) st.view().zoom_about(at, std::pow(1.1, static_cast<double>(wheel)));
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) begin(Drag::pan, ImGuiMouseButton_Middle);
        else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press(st, at);
        else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) press_right(st, at);
    }
    if (drag_ == Drag::none) return;
    if (ImGui::IsMouseDown(button_)) drag(st, at);
    else release(st, at, std::exchange(drag_, Drag::none));
}

void GraphCanvas::begin(Drag what, int button) {
    drag_ = what;
    button_ = button;
    drags_++;
    rest_ = {};
}

void GraphCanvas::press(GraphState& st, CanvasPoint at) {
    const ImGuiIO& io = ImGui::GetIO();
    const GraphCamera& view = st.view();
    if (space_) return begin(Drag::pan, ImGuiMouseButton_Left);
    if (const GraphCamera::Pin pin = view.pin_at(seen_.boxes, at, static_cast<double>(points(kPinReach))); pin.box >= 0) {
        const std::string& node = seen_.nodes[static_cast<std::size_t>(pin.box)].id;
        const author::Port& port = seen_.pin(pin).port;
        if (io.KeyAlt) return st.session->edit([&](Graphs& e) { e.disconnect_port(st.body, node, port.name); });
        link_ = {node, port, pin.output};
        return begin(Drag::link, ImGuiMouseButton_Left);
    }
    if (const int box = view.box_at(seen_.boxes, at); box >= 0) {
        const std::string& node = seen_.nodes[static_cast<std::size_t>(box)].id;
        st.comment.clear();
        if (io.KeyCtrl && st.is_chosen(node)) {
            const Keys gone = with_groups(st, node);
            std::erase_if(st.chosen, [&](const std::string& n) { return std::ranges::find(gone, n) != gone.end(); });
            return;
        }
        if (!st.is_chosen(node)) {
            if (!io.KeyCtrl) st.chosen.clear();
            choose(st, node);
        }
        return begin(Drag::nodes, ImGuiMouseButton_Left);
    }
    const std::vector<author::GraphComment> comments = comments_of(st);
    if (const CommentHit hit = comment_at(view, comments, at); hit.comment >= 0) {
        st.chosen.clear();
        st.comment = comment_ = comments[static_cast<std::size_t>(hit.comment)].id;
        return begin(hit.grip ? Drag::comment_size : Drag::comment, ImGuiMouseButton_Left);
    }
    if (io.KeyAlt) {
        if (const int l = link_at(view, at); l >= 0) return st.session->edit([&](Graphs& e) { e.disconnect(st.body, seen_.links[static_cast<std::size_t>(l)].edge); });
    }
    if (!io.KeyCtrl) {
        st.chosen.clear();
        st.comment.clear();
    }
    chosen_before_ = st.chosen;
    corner_ = at;
    begin(Drag::area, ImGuiMouseButton_Left);
}

void GraphCanvas::press_right(GraphState& st, CanvasPoint at) {
    const GraphCamera& view = st.view();
    if (const int box = view.box_at(seen_.boxes, at); box >= 0) {
        menu_node_ = seen_.nodes[static_cast<std::size_t>(box)].id;
        if (!st.is_chosen(menu_node_)) {
            st.chosen.clear();
            choose(st, menu_node_);
        }
        st.comment.clear();
        ImGui::OpenPopup(kNodeMenu);
        return;
    }
    const std::vector<author::GraphComment> comments = comments_of(st);
    if (const CommentHit hit = comment_at(view, comments, at); hit.comment >= 0) {
        st.chosen.clear();
        st.comment = menu_comment_ = comments[static_cast<std::size_t>(hit.comment)].id;
        ImGui::OpenPopup(kCommentMenu);
        return;
    }
    palette_.open(view.to_canvas(at));
}

void GraphCanvas::drag(GraphState& st, CanvasPoint at) {
    GraphCamera& view = st.view();
    const ImVec2 by = ImGui::GetIO().MouseDelta;
    const std::string token = "d" + std::to_string(drags_);
    // Nodes and comments move by whole units, all of them by the same.
    const auto whole = [&](auto&& move) {
        rest_ = {rest_.x + static_cast<double>(by.x) / view.zoom(), rest_.y + static_cast<double>(by.y) / view.zoom()};
        const double x = std::floor(rest_.x + 0.5), y = std::floor(rest_.y + 0.5);
        if (x == 0 && y == 0) return;
        st.session->edit([&](Graphs& e) { move(e, x, y); }, token);
        rest_ = {rest_.x - x, rest_.y - y};
    };
    switch (drag_) {
        case Drag::pan: view.pan(static_cast<double>(by.x), static_cast<double>(by.y)); break;
        case Drag::nodes: whole([&](Graphs& e, double x, double y) { e.move_nodes(st.body, st.chosen_set(), x, y); }); break;
        case Drag::comment:
            if (find_comment(st, comment_) != nullptr) whole([&](Graphs& e, double x, double y) { e.move_comment(comment_, x, y); });
            break;
        case Drag::comment_size:
            if (const author::GraphComment* const found = find_comment(st, comment_)) {
                const author::GraphComment c = *found;
                const CanvasPoint to = view.to_canvas(at);
                st.session->edit([&](Graphs& e) { e.edit_comment(c.id, c.x, c.y, to.x - c.x, to.y - c.y, c.text, c.color); }, token);
            }
            break;
        case Drag::area:
            st.chosen = chosen_before_;
            for (const int box : view.boxes_in(seen_.boxes, corner_, at)) choose(st, seen_.nodes[static_cast<std::size_t>(box)].id);
            break;
        case Drag::link:
        case Drag::none: break;
    }
}

void GraphCanvas::release(GraphState& st, CanvasPoint at, Drag what) {
    if (what == Drag::nodes || what == Drag::comment || what == Drag::comment_size) return st.session->end_drag();
    if (what != Drag::link) return;
    const GraphCamera& view = st.view();
    if (const GraphCamera::Pin to = view.pin_at(seen_.boxes, at, static_cast<double>(points(kPinReach))); to.box >= 0) {
        const std::string& node = seen_.nodes[static_cast<std::size_t>(to.box)].id;
        if (node == link_.node && to.output == link_.output) return;
        st.status = st.session->edit([&](Graphs& e) { return e.connect(st.body, link_.node, link_.port.name, node, seen_.pin(to).port.name); });
    } else if (view.box_at(seen_.boxes, at) < 0) {
        palette_.open(view.to_canvas(at), link_);
    }
}

// --- Keys and menus ---------------------------------------------------------------------------------------

void GraphCanvas::keys(GraphState& st, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    const auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k); };
    GraphSession& s = *st.session;
    if (pressed(ImGuiKey_Delete) || pressed(ImGuiKey_Backspace)) remove_chosen(st);
    if (io.KeyCtrl && pressed(ImGuiKey_Z)) {
        io.KeyShift ? st.redo() : st.undo();
    } else if (io.KeyCtrl && pressed(ImGuiKey_Y)) {
        st.redo();
    } else if (io.KeyCtrl && pressed(ImGuiKey_C) && !st.chosen.empty()) {
        ImGui::SetClipboardText(st.ask().copy(st.body, st.chosen_set()).c_str());
    } else if (io.KeyCtrl && pressed(ImGuiKey_V)) {
        const CanvasPoint to = st.view().to_canvas(hovered ? mouse() : CanvasPoint{static_cast<double>(size_.x) / 2, static_cast<double>(size_.y) / 2});
        const char* const text = ImGui::GetClipboardText();
        const Keys fresh = s.edit([&](Graphs& e) { return e.paste(st.body, text == nullptr ? "" : text, to.x, to.y); });
        if (!fresh.empty()) st.chosen = fresh;
    } else if (io.KeyCtrl && pressed(ImGuiKey_D) && !st.chosen.empty()) {
        duplicate(st);
    } else if (io.KeyCtrl && pressed(ImGuiKey_A)) {
        st.chosen.clear();
        for (const author::GraphNode& n : s.nodes(st.body)) st.chosen.push_back(n.id);
    } else if (!io.KeyCtrl && pressed(ImGuiKey_F9) && !st.only().empty()) {
        st.toggle_breakpoint(st.only());
    } else if (!io.KeyCtrl && pressed(ImGuiKey_F)) {
        std::vector<CanvasBox> boxes;
        for (const std::string& id : st.chosen) {
            if (const int n = seen_.index_of(id); n >= 0) boxes.push_back(seen_.boxes[static_cast<std::size_t>(n)]);
        }
        frame(st.view(), boxes.empty() ? seen_.boxes : boxes);
    }
    if (pressed(ImGuiKey_F9) && st.chosen.size() > 1) {
        for (const std::string& id : st.chosen) st.toggle_breakpoint(id);
    }
}

void GraphCanvas::remove_chosen(GraphState& st) {
    if (!st.comment.empty()) st.session->edit([&](Graphs& e) { e.remove_comment(std::exchange(st.comment, {})); });
    if (!st.chosen.empty()) st.session->edit([&](Graphs& e) { e.remove_nodes(st.body, st.chosen_set()); });
    st.chosen.clear();
}

void GraphCanvas::duplicate(GraphState& st) {
    const Keys fresh = st.session->edit([&](Graphs& e) { return e.duplicate(st.body, st.chosen_set()); });
    if (!fresh.empty()) st.chosen = fresh;
}

void GraphCanvas::node_menu(GraphState& st) {
    if (!ImGui::BeginPopup(kNodeMenu)) return;
    GraphSession& s = *st.session;
    if (ImGui::MenuItem("Delete", "Del")) remove_chosen(st);
    if (ImGui::MenuItem("Duplicate", "Ctrl+D")) duplicate(st);
    if (ImGui::MenuItem("Copy", "Ctrl+C")) ImGui::SetClipboardText(st.ask().copy(st.body, st.chosen_set()).c_str());
    ImGui::Separator();
    if (ImGui::MenuItem("Group selection") && !st.chosen.empty()) s.edit([&](Graphs& e) { return e.group(st.body, st.chosen, "Group"); });
    if (ImGui::MenuItem("Ungroup")) {
        for (const author::GraphGroup& g : s.groups_of(st.body, menu_node_)) s.edit([&](Graphs& e) { e.ungroup(g.id); });
    }
    if (s.node(st.body, menu_node_) != nullptr) {
        const std::vector<std::string> elements = st.ask().targets(st.body, menu_node_);
        if (!elements.empty()) ImGui::Separator();
        for (const std::string& path : elements) {
            if (ImGui::MenuItem(("Jump to element " + path).c_str())) st.jump(path);
        }
        ImGui::Separator();
        if (ImGui::MenuItem(st.has_breakpoint(menu_node_) ? "Remove breakpoint" : "Toggle breakpoint", "F9")) st.toggle_breakpoint(menu_node_);
    }
    ImGui::EndPopup();
}

void GraphCanvas::comment_menu(GraphState& st) {
    if (!ImGui::BeginPopup(kCommentMenu)) return;
    if (ImGui::MenuItem("Delete comment")) {
        st.session->edit([&](Graphs& e) { e.remove_comment(menu_comment_); });
        st.comment.clear();
    }
    ImGui::TextDisabled("Edit the text in the Inspector");
    ImGui::EndPopup();
}

}  // namespace mason::editor::uiwork
