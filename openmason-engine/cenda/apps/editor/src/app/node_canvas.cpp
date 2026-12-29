#include "app/node_canvas.hpp"

#include "app/cards.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor {

namespace {

constexpr double kGrid = 40;                                        // of the canvas
constexpr double kInputReach = 8, kOutputReach = 9, kLinkReach = 5;  // pixels
constexpr double kMostFramed = 1.25;
constexpr CanvasPoint kAnywhere{-180, -120};  // where an arrow from anywhere begins, from where it leads

using Links = NodeCanvas::Style::Links;

double pixels(double n) { return static_cast<double>(points(static_cast<float>(n))); }

ImU32 packed(ImVec4 c) { return ImGui::GetColorU32(c); }
ImU32 packed(ImVec4 c, float alpha) {
    c.w = alpha;
    return ImGui::GetColorU32(c);
}

std::size_t at_index(int i) { return static_cast<std::size_t>(i); }

}  // namespace

void NodeCanvas::choose(const std::string& node) {
    link_.clear();
    nodes_.clear();
    if (!node.empty()) nodes_.insert(node);
}

ImVec2 NodeCanvas::on_screen(CanvasPoint p) const {
    const CanvasPoint s = view_.to_screen(p);
    return {origin_.x + static_cast<float>(s.x), origin_.y + static_cast<float>(s.y)};
}
ImVec2 NodeCanvas::place_of(const std::string& node) const {
    const auto it = index_.find(node);
    return it == index_.end() ? ImVec2{} : on_screen(boxes_[it->second].middle());
}
ImVec2 NodeCanvas::place_of_pin(const std::string& node, bool output, int index) const {
    const auto it = index_.find(node);
    return it == index_.end() ? ImVec2{} : on_screen(boxes_[it->second].pin(output, index));
}

CanvasPoint NodeCanvas::from_mouse() const {
    const ImVec2 m = ImGui::GetIO().MousePos;
    return {static_cast<double>(m.x - origin_.x), static_cast<double>(m.y - origin_.y)};
}

std::pair<CanvasPoint, CanvasPoint> NodeCanvas::ends(const Picture& p, const Link& l) const {
    const CanvasBox& to = boxes_[at_index(l.to)];
    if (p.style.links == Links::pins) return {view_.to_screen(boxes_[at_index(l.from)].pin(true, l.output)), view_.to_screen(to.pin(false, l.input))};
    const CanvasPoint middle = to.middle();
    const CanvasPoint a = view_.to_screen(l.from >= 0 ? boxes_[at_index(l.from)].middle() : CanvasPoint{middle.x + kAnywhere.x, middle.y + kAnywhere.y});
    const CanvasPoint b = view_.to_screen(middle);
    // To its own right, so that the way there and the way back are two lines.
    const double length = std::max(1.0, std::hypot(b.x - a.x, b.y - a.y)), off = pixels(6);
    const double x = -(b.y - a.y) / length * off, y = (b.x - a.x) / length * off;
    return {{a.x + x, a.y + y}, {b.x + x, b.y + y}};
}

NodeCanvas::Under NodeCanvas::under(const Picture& p, CanvasPoint mouse) const {
    Under u;
    const bool arrows = p.style.links == Links::arrows;
    if (!arrows) {
        u.input = view_.pin_at(boxes_, mouse, pixels(p.style.zoomed ? kOutputReach : kInputReach), false);
        u.output = view_.pin_at(boxes_, mouse, pixels(kOutputReach), true);
    }
    u.box = view_.box_at(boxes_, mouse);
    // Of curves the first in the list, of arrows the last.
    for (std::size_t i = 0; i < p.links.size() && (arrows || u.link < 0); ++i) {
        const auto [a, b] = ends(p, p.links[i]);
        const double away = arrows           ? distance_to_line(mouse, a, b)
                            : p.style.zoomed ? CanvasCurve::between(view_.to_canvas(a), view_.to_canvas(b)).distance(view_.to_canvas(mouse)) * view_.zoom()
                                             : CanvasCurve::between(a, b).distance(mouse);
        if (away < pixels(kLinkReach)) u.link = static_cast<int>(i);
    }
    return u;
}

void NodeCanvas::bring_into_view(const Picture& p, ImVec2 size) {
    const auto width = static_cast<double>(size.x), height = static_cast<double>(size.y);
    const Style& style = p.style;
    if (style.zoomed && !moved_ && (std::abs(size.x - framed_for_.x) > 1 || std::abs(size.y - framed_for_.y) > 1)) framed_ = false;
    const bool settled = framed_for_.x == size.x && framed_for_.y == size.y;
    if (!boxes_.empty() && (!framed_ || (!style.zoomed && framed_for_.x > 0 && !settled))) {
        const std::span<const CanvasBox> shown = p.whole ? std::span(&*p.whole, 1) : std::span<const CanvasBox>(boxes_);
        view_.frame(shown, width, height, pixels(kMostFramed), pixels(style.margin));
        // As the Java editor: a graph this small ends up a little beside the middle.
        if (view_.zoom() > pixels(style.most)) view_.set_zoom(pixels(style.most));
        if (view_.zoom() < pixels(style.least)) {
            CanvasPoint low{boxes_.front().x, boxes_.front().y};
            for (const CanvasBox& b : boxes_) low = {std::min(low.x, b.x), std::min(low.y, b.y)};
            view_.set_zoom(pixels(style.least));
            const CanvasPoint at = view_.to_screen(low);
            view_.pan(pixels(24) - at.x, pixels(24) - at.y);
        }
        framed_ = true;
        framed_for_ = size;
    } else if (settled && !style.zoomed) {
        framed_for_ = {};  // from here on it stays as it is
    }
    if (const auto it = index_.find(std::exchange(show_, {})); it != index_.end()) {
        const CanvasPoint at = view_.to_screen(boxes_[it->second].middle());
        if (at.x < 0 || at.y < 0 || at.x > width || at.y > height) view_.pan(width / 2 - at.x, height / 2 - at.y);
    }
}

// --- What it looks like ---

void NodeCanvas::draw_grid(ImDrawList* draw, ImVec2 size, const Style& style) const {
    const double step = kGrid * view_.zoom();
    if (step < 8) return;
    const CanvasPoint zero = view_.to_screen({});
    const auto first = [&](double at) { return at - std::floor(at / step) * step; };
    const ImU32 color = packed(style.grid);
    for (double x = first(zero.x); x < static_cast<double>(size.x); x += step) {
        const float at = origin_.x + static_cast<float>(x);
        draw->AddLine({at, origin_.y}, {at, origin_.y + size.y}, color);
    }
    for (double y = first(zero.y); y < static_cast<double>(size.y); y += step) {
        const float at = origin_.y + static_cast<float>(y);
        draw->AddLine({origin_.x, at}, {origin_.x + size.x, at}, color);
    }
}

void NodeCanvas::draw_curve(ImDrawList* draw, const Picture& p, const Link& l) const {
    const auto [from, to] = ends(p, l);
    const ImVec2 a{origin_.x + static_cast<float>(from.x), origin_.y + static_cast<float>(from.y)};
    const ImVec2 b{origin_.x + static_cast<float>(to.x), origin_.y + static_cast<float>(to.y)};
    const bool chosen = l.id == link_;
    const float bend = std::max(points(40), std::abs(b.x - a.x) * 0.5f);
    const ImU32 color = chosen ? packed(p.style.chosen) : l.live > 0 ? packed(p.style.live_link, std::min(1.f, 0.5f + 0.5f * l.live)) : packed(p.style.link);
    draw->AddBezierCubic(a, {a.x + bend, a.y}, {b.x - bend, b.y}, b, color, points(chosen ? 3 : p.style.link_width));
}

void NodeCanvas::draw_zoomed_curve(ImDrawList* draw, CanvasPoint from, CanvasPoint to, const ImVec4& color, float width) const {
    const CanvasCurve c = CanvasCurve::between(from, to);
    draw->AddBezierCubic(on_screen(c.points[0]), on_screen(c.points[1]), on_screen(c.points[2]), on_screen(c.points[3]), packed(color), points(width));
}

void NodeCanvas::draw_arrow(ImDrawList* draw, const Picture& p, const Link& l) const {
    const auto [a, b] = ends(p, l);
    const auto place = [&](double x, double y) { return ImVec2{origin_.x + static_cast<float>(x), origin_.y + static_cast<float>(y)}; };
    const bool chosen = l.id == link_;
    const ImU32 color = packed(chosen ? p.style.chosen : p.style.link);
    draw->AddLine(place(a.x, a.y), place(b.x, b.y), color, points(chosen ? 3 : p.style.link_width));
    const double length = std::max(1.0, std::hypot(b.x - a.x, b.y - a.y)), dx = (b.x - a.x) / length, dy = (b.y - a.y) / length;
    const CanvasPoint m{(a.x + b.x) / 2, (a.y + b.y) / 2};
    const double tip = pixels(7), back = pixels(5);
    draw->AddTriangleFilled(place(m.x + dx * tip, m.y + dy * tip), place(m.x - dx * back - dy * back, m.y - dy * back + dx * back),
                            place(m.x - dx * back + dy * back, m.y - dy * back - dx * back), color);
    if (!l.label.empty() && view_.zoom() > pixels(p.style.labelled)) draw->AddText(place(m.x + pixels(6), m.y - pixels(14)), packed(p.style.note), l.label.c_str());
}

void NodeCanvas::draw_node(ImDrawList* draw, const Node& n, const CanvasBox& b, const Style& style) const {
    const ImVec2 low = on_screen({b.x, b.y}), high = on_screen({b.x + b.width, b.y + b.height});
    const float rounding = points(n.round ? 16 : 6);
    const bool chosen = nodes_.contains(n.id), small = n.height > 0;
    draw->AddRectFilled(low, high, packed(small ? n.color : style.node), rounding);
    if (!small) draw->AddRectFilled(low, {high.x, low.y + static_cast<float>(CanvasBox::kHeader * view_.zoom())}, packed(n.color), rounding);
    if (n.live > 0) {
        const float off = points(2);
        draw->AddRect({low.x - off, low.y - off}, {high.x + off, high.y + off}, packed(style.live, std::min(1.f, 0.3f + n.live)), points(7), 0, points(2.5f));
    }
    const bool bold = chosen || n.wrong || n.marked;
    draw->AddRect(low, high, packed(chosen ? style.chosen : n.wrong ? style.wrong : n.marked ? style.marked : style.edge), rounding, 0, points(bold ? style.bold : 1));

    const auto text = [&](float x, float y, const ImVec4& color, const std::string& s) { draw->AddText({low.x + points(x), y}, packed(color), s.c_str()); };
    if (small) {
        text(8, low.y + points(5), style.title, n.title);
        text(8, low.y + points(21), style.note, n.note);
    } else if (view_.zoom() > pixels(style.readable)) {
        text(8, low.y + points(5), style.title, n.title);
        for (std::size_t i = 0; i < n.inputs.size(); ++i) {
            text(14, on_screen(b.pin(false, static_cast<int>(i))).y - points(7), n.inputs[i].faint ? style.faint : style.label, n.inputs[i].label);
        }
    }
}

void NodeCanvas::draw_pins(ImDrawList* draw, const Node& n, int at, const Style& style, const Under& hot) const {
    const CanvasBox& b = boxes_[at_index(at)];
    for (int i = 0; i < b.inputs; ++i) {
        draw->AddCircleFilled(on_screen(b.pin(false, i)), points(hot.input == CanvasView::Pin{at, false, i} ? 6 : 4.5f), packed(style.input));
    }
    for (int i = 0; i < static_cast<int>(n.outputs.size()); ++i) {
        draw->AddCircleFilled(on_screen(b.pin(true, i)), points(hot.output == CanvasView::Pin{at, true, i} ? 7 : 5.5f), packed(style.output));
    }
}

void NodeCanvas::draw_zoomed_node(ImDrawList* draw, const Node& n, int at, const Style& style, const Under& hot) const {
    const CanvasBox& b = boxes_[at_index(at)];
    const ImVec2 low = on_screen({b.x, b.y}), high = on_screen({b.x + b.width, b.y + b.height});
    const auto zoom = static_cast<float>(view_.zoom()), size = std::min(1.f, zoom / points(1));  // of the letters, never larger than usual
    const float head = static_cast<float>(CanvasBox::kHeader) * zoom, pin = 6 * zoom, rounding = points(5);
    const bool chosen = nodes_.contains(n.id);
    draw->AddRectFilled(low, high, packed(style.node), rounding);
    draw->AddRectFilled(low, {high.x, low.y + head}, packed(n.color), rounding);
    draw->AddRect(low, high, packed(n.wrong ? style.wrong : chosen ? style.chosen : style.edge), rounding, 0, points(n.wrong || chosen ? 2 : 1));
    const auto text = [&](ImVec2 place, const ImVec4& color, const std::string& s) {
        if (view_.zoom() < pixels(style.readable)) return;
        draw->AddText(ImGui::GetFont(), std::max(1.f, std::round(ImGui::GetFontSize() * size)), place, packed(color), s.c_str());
    };
    text({low.x + points(6), low.y + points(5)}, style.title, n.title);
    for (int i = 0; i < b.inputs; ++i) {
        const ImVec2 p = on_screen(b.pin(false, i));
        const Pin& input = n.inputs[at_index(i)];
        draw->AddCircleFilled(p, pin, packed(hot.input == CanvasView::Pin{at, false, i} ? style.hot : input.open ? style.open : style.input));
        text({p.x + points(9), p.y - points(7) * size}, style.label, input.label);
    }
    if (n.outputs.empty()) {
        if (!n.note.empty()) text({low.x + points(6), low.y + head + 26 * zoom}, style.label, n.note);
        return;
    }
    const ImVec2 p = on_screen(b.pin(true, 0));
    draw->AddCircleFilled(p, pin, packed(hot.output.box == at ? style.hot : style.output));
    if (!n.note.empty()) text({p.x - points(9) - ImGui::CalcTextSize(n.note.c_str()).x * size, p.y - points(7) * size}, style.label, n.note);
}

// --- The mouse ---

void NodeCanvas::press(const Picture& p, const Under& at, Done& done) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool more = io.KeyCtrl || io.KeyShift;
    pressed_ = from_mouse();
    if (at.output.box >= 0 || (more && at.input.box >= 0)) {
        drag_ = Drag::link;
        link_from_ = at.output.box >= 0 ? at.output : at.input;
        return;
    }
    if (p.style.zoomed && at.input.box >= 0) {
        const auto link = std::ranges::find_if(p.links, [&](const Link& l) { return l.to == at.input.box && l.input == at.input.index; });
        if (link == p.links.end()) return;
        done.pulled = link->id;
        drag_ = Drag::link;
        link_from_ = {link->from, true, link->output};
        return;
    }
    if (at.box >= 0) {
        const std::string& id = p.nodes[at_index(at.box)].id;
        if (p.style.links == Links::arrows && more) {
            drag_ = Drag::link;
            link_from_ = {at.box, true, 0};
            return;
        }
        done.chose = true;
        link_.clear();
        if (more) {
            if (nodes_.erase(id) > 0) return;
        } else if (!nodes_.contains(id)) {
            nodes_.clear();
        }
        nodes_.insert(id);
        only_ = id;
        drag_ = Drag::nodes;
        moved_ = true;
        started_.clear();
        for (const Node& n : p.nodes) {
            if (nodes_.contains(n.id)) started_[n.id] = {n.x, n.y};
        }
        return;
    }
    done.chose = true;
    if (at.link >= 0) return choose_link(p.links[at_index(at.link)].id);
    if (!more) return choose("");
    before_ = nodes_;
    drag_ = Drag::area;
}

void NodeCanvas::release(const Picture& p, const Under& at, Done& done) {
    const Drag was = std::exchange(drag_, Drag::none);
    const ImGuiIO& io = ImGui::GetIO();
    // A click on one of several chooses it alone; a drag moved them all.
    if (was == Drag::nodes && io.MouseDragMaxDistanceSqr[0] < 4 && !io.KeyCtrl && !io.KeyShift && nodes_.size() > 1) return choose(only_);
    if (was != Drag::link || at_index(link_from_.box) >= p.nodes.size()) return;
    if (p.style.links == Links::arrows) {
        if (at.box >= 0 && at.box != link_from_.box) done.linked = NewLink{link_from_.box, 0, at.box, 0};
    } else if (const CanvasView::Pin& other = link_from_.output ? at.input : at.output; other.box >= 0) {
        const auto& [from, to] = link_from_.output ? std::pair{link_from_, other} : std::pair{other, link_from_};
        done.linked = NewLink{from.box, from.index, to.box, to.index};
    }
}

NodeCanvas::Done NodeCanvas::draw(const char* id, const Picture& p, ImVec2 size) {
    Done done;
    origin_ = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, {std::max(size.x, 10.f), std::max(size.y, 10.f)});
    const bool hovered = ImGui::IsItemHovered(), arrows = p.style.links == Links::arrows;
    const ImGuiIO& io = ImGui::GetIO();

    boxes_.clear();
    index_.clear();
    for (const Node& n : p.nodes) {
        index_[n.id] = boxes_.size();
        boxes_.push_back(n.height > 0 ? CanvasBox{n.x, n.y, n.width, n.height}
                                      : CanvasBox::of(n.x, n.y, n.width, static_cast<int>(n.inputs.size()), static_cast<int>(n.outputs.size())));
        boxes_.back().output_above = p.style.output_above;
    }
    std::erase_if(nodes_, [&](const std::string& n) { return !index_.contains(n); });
    if (!link_.empty() && std::ranges::find(p.links, link_, &Link::id) == p.links.end()) link_.clear();
    bring_into_view(p, size);

    // The mouse moves the canvas first, so that the picture follows it at once.
    if (hovered && drag_ == Drag::none && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4))) {
        view_.pan(static_cast<double>(io.MouseDelta.x), static_cast<double>(io.MouseDelta.y));
        moved_ = true;
    }
    const CanvasPoint mouse = from_mouse();
    if (hovered && io.MouseWheel != 0) {
        view_.zoom_about(mouse, std::pow(p.style.wheel, static_cast<double>(io.MouseWheel)));
        moved_ = true;
    }
    const Under at = hovered ? under(p, mouse) : Under{};
    if (at.box >= 0) done.under = p.nodes[at_index(at.box)].id;

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press(p, at, done);
    if (hovered && at.box >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) done.opened = p.nodes[at_index(at.box)].id;
    if (drag_ == Drag::nodes && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        for (const auto& [node, from] : started_) {
            if (index_.contains(node)) done.moved.emplace_back(node, CanvasPoint{from.x + (mouse.x - pressed_.x) / view_.zoom(), from.y + (mouse.y - pressed_.y) / view_.zoom()});
        }
    }
    if (drag_ == Drag::area) {
        nodes_ = before_;
        for (const int b : view_.boxes_in(boxes_, pressed_, mouse)) nodes_.insert(p.nodes[at_index(b)].id);
        if (nodes_ != before_) link_.clear();
    }
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[1] < 16) done.menu = view_.to_canvas(mouse);
    done.remove = (hovered || (!p.style.mouse_only && ImGui::IsWindowFocused())) && !io.WantTextInput && drag_ == Drag::none && (!nodes_.empty() || !link_.empty()) &&
                  ImGui::IsKeyPressed(ImGuiKey_Delete, false);

    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImVec2 end{origin_.x + size.x, origin_.y + size.y};
    draw->PushClipRect(origin_, end, true);
    draw->AddRectFilled(origin_, end, packed(p.style.ground));
    draw_grid(draw, size, p.style);
    const auto pin = [&](const CanvasView::Pin& at_pin) { return boxes_[at_index(at_pin.box)].pin(at_pin.output, at_pin.index); };
    const bool linking = drag_ == Drag::link && at_index(link_from_.box) < boxes_.size();
    if (p.style.zoomed) {
        for (const Link& l : p.links) {
            const bool chosen = l.id == link_;
            draw_zoomed_curve(draw, pin({l.from, true, l.output}), pin({l.to, false, l.input}), chosen ? p.style.chosen : p.style.link, chosen ? 3 : p.style.link_width);
        }
        if (linking) {
            const CanvasPoint fixed = pin(link_from_), free = view_.to_canvas(mouse);
            draw_zoomed_curve(draw, link_from_.output ? fixed : free, link_from_.output ? free : fixed, p.style.marked, 2);
        }
        for (std::size_t i = 0; i < p.nodes.size(); ++i) draw_zoomed_node(draw, p.nodes[i], static_cast<int>(i), p.style, at);
    } else {
        for (const Link& l : p.links) arrows ? draw_arrow(draw, p, l) : draw_curve(draw, p, l);
        for (std::size_t i = 0; i < p.nodes.size(); ++i) {
            draw_node(draw, p.nodes[i], boxes_[i], p.style);
            draw_pins(draw, p.nodes[i], static_cast<int>(i), p.style, at);
        }
    }
    if (linking && !p.style.zoomed) {
        const CanvasBox& b = boxes_[at_index(link_from_.box)];
        draw->AddLine(on_screen(arrows ? b.middle() : pin(link_from_)), io.MousePos, packed(p.style.marked), points(2));
    }
    if (drag_ == Drag::area) {
        const ImVec2 from{origin_.x + static_cast<float>(pressed_.x), origin_.y + static_cast<float>(pressed_.y)};
        draw->AddRectFilled(from, io.MousePos, packed(p.style.chosen, 0.12f));
        draw->AddRect(from, io.MousePos, packed(p.style.chosen, 0.7f));
    }
    draw->PopClipRect();
    // Let go also when that was outside.
    if (drag_ != Drag::none && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) release(p, at, done);
    return done;
}

}  // namespace mason::editor
