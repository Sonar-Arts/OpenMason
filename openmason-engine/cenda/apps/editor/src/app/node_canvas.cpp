#include "app/node_canvas.hpp"

#include "app/ui.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor {

namespace {

constexpr double kText = 14, kGrid = 40;           // of the canvas
constexpr float kPinReach = 9, kLinkReach = 6;    // pixels
constexpr double kSmallestText = 6;
constexpr CanvasPoint kAnywhere{-180, -120};      // where an arrow from anywhere begins, from where it leads

ImU32 fade(ImGuiCol color, float alpha = 1) { return ImGui::GetColorU32(color, alpha); }
ImU32 packed(ImVec4 c, float alpha = 1) {
    c.w *= alpha;
    return ImGui::GetColorU32(c);
}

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

void NodeCanvas::draw_grid(ImDrawList* draw, ImVec2 size) const {
    const double step = kGrid * view_.zoom();
    const CanvasPoint zero = view_.to_screen({});
    const auto first = [&](double at) { return static_cast<float>(at - std::floor(at / step) * step); };
    const ImU32 color = fade(ImGuiCol_Text, 0.04f);
    for (float x = first(zero.x); x < size.x; x += static_cast<float>(step)) draw->AddLine({origin_.x + x, origin_.y}, {origin_.x + x, origin_.y + size.y}, color);
    for (float y = first(zero.y); y < size.y; y += static_cast<float>(step)) draw->AddLine({origin_.x, origin_.y + y}, {origin_.x + size.x, origin_.y + y}, color);
}

void NodeCanvas::draw_node(ImDrawList* draw, const Node& n, const CanvasBox& b, const CanvasView::Pin& pin, int at) const {
    const float zoom = static_cast<float>(view_.zoom());
    const ImVec2 low = on_screen({b.x, b.y}), high = on_screen({b.x + b.width, b.y + b.height});
    const float rounding = n.round ? (high.y - low.y) / 2 : 6 * zoom, head = low.y + static_cast<float>(CanvasBox::kHeader) * zoom;
    const bool chosen = nodes_.contains(n.id), small = n.height > 0;
    draw->AddRectFilled(low, high, fade(ImGuiCol_PopupBg), rounding);
    draw->AddRectFilled(low, {high.x, small ? high.y : head}, packed(n.color, small ? 0.45f : 1), rounding, small ? 0 : ImDrawFlags_RoundCornersTop);
    if (n.live > 0) draw->AddRect({low.x - 3, low.y - 3}, {high.x + 3, high.y + 3}, packed(tone(Tone::success), std::min(1.f, 0.3f + n.live)), rounding + 3, 0, 2.5f);
    const ImU32 edge = chosen ? fade(ImGuiCol_CheckMark) : n.wrong ? packed(tone(Tone::error)) : n.marked ? packed(tone(Tone::warning)) : fade(ImGuiCol_Border);
    draw->AddRect(low, high, edge, rounding, 0, chosen || n.wrong || n.marked ? 2.f : 1.f);

    const float size = static_cast<float>(kText) * zoom;
    const bool readable = size >= kSmallestText;
    const ImVec4 inside{low.x, low.y, high.x - 4 * zoom, high.y};
    const auto text = [&](double x, double middle, const std::string& s, ImU32 color) {
        if (readable) draw->AddText(nullptr, size, {low.x + static_cast<float>(x) * zoom, low.y + static_cast<float>(middle - kText / 2) * zoom}, color, s.c_str(), nullptr, 0, &inside);
    };
    text(10, small && n.note.empty() ? b.height / 2 : CanvasBox::kHeader / 2, n.title, small ? fade(ImGuiCol_Text) : IM_COL32(255, 255, 255, 255));
    if (!n.note.empty()) text(10, small ? b.height - 11 : CanvasBox::kHeader + CanvasBox::kRow / 2, n.note, fade(ImGuiCol_TextDisabled));
    if (small) return;
    for (const bool output : {false, true}) {
        const auto& pins = output ? n.outputs : n.inputs;
        for (std::size_t i = 0; i < pins.size(); ++i) {
            const int k = static_cast<int>(i);
            const bool hot = pin == CanvasView::Pin{at, output, k};
            draw->AddCircleFilled(on_screen(b.pin(output, k)), (hot ? 6.5f : 4.5f) * std::max(zoom, 0.6f),
                                  hot ? fade(ImGuiCol_CheckMark) : fade(pins[i].faint ? ImGuiCol_TextDisabled : ImGuiCol_Text));
            const double middle = CanvasBox::kHeader + CanvasBox::kRow * (k + 0.5);
            const double wide = output && readable ? static_cast<double>(ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, pins[i].label.c_str()).x / zoom) : 0;
            text(output ? b.width - 12 - wide : 12, middle, pins[i].label, fade(pins[i].faint ? ImGuiCol_TextDisabled : ImGuiCol_Text));
        }
    }
}

std::pair<CanvasPoint, CanvasPoint> NodeCanvas::arrow(const Picture& p, std::size_t link) const {
    const Link& l = p.links[link];
    const auto side_by_side = std::count_if(p.links.begin(), p.links.begin() + static_cast<std::ptrdiff_t>(link),
                                            [&](const Link& o) { return o.from == l.from && o.to == l.to; });
    const CanvasPoint to = boxes_[static_cast<std::size_t>(l.to)].middle();
    const CanvasPoint a = view_.to_screen(l.from >= 0 ? boxes_[static_cast<std::size_t>(l.from)].middle() : CanvasPoint{to.x + kAnywhere.x, to.y + kAnywhere.y});
    const CanvasPoint b = view_.to_screen(to);
    // To its own right, so that the way there and the way back are two lines.
    const double length = std::max(1.0, std::hypot(b.x - a.x, b.y - a.y)), off = 6 + 12 * static_cast<double>(side_by_side);
    const double x = -(b.y - a.y) / length * off, y = (b.x - a.x) / length * off;
    return {{a.x + x, a.y + y}, {b.x + x, b.y + y}};
}

void NodeCanvas::press(const Picture& p, const CanvasView::Pin& pin, int box, const std::string& link, Done& done) {
    const ImGuiIO& io = ImGui::GetIO();
    pressed_ = from_mouse();
    if (pin.box >= 0) {
        drag_ = Drag::link;
        link_from_ = pin;
        return;
    }
    if (box >= 0) {
        const std::string& id = p.nodes[static_cast<std::size_t>(box)].id;
        if (p.style == Style::arrows && (io.KeyShift || io.KeyCtrl)) {
            drag_ = Drag::link;
            link_from_ = {box, true, 0};
            return;
        }
        done.chose = true;
        link_.clear();
        if (io.KeyCtrl || io.KeyShift) {
            if (nodes_.erase(id) > 0) return;
        } else if (!nodes_.contains(id)) {
            nodes_.clear();
        }
        nodes_.insert(id);
        only_ = id;
        drag_ = Drag::nodes;
        started_.clear();
        for (const Node& n : p.nodes) {
            if (nodes_.contains(n.id)) started_[n.id] = {n.x, n.y};
        }
        return;
    }
    done.chose = true;
    if (!link.empty()) return choose_link(link);
    if (!io.KeyCtrl && !io.KeyShift) choose("");
    before_ = nodes_;
    drag_ = Drag::area;
}

void NodeCanvas::release(const Picture& p, const CanvasView::Pin& pin, int box, Done& done) {
    const Drag was = std::exchange(drag_, Drag::none);
    const ImGuiIO& io = ImGui::GetIO();
    // A click on one of several chooses it alone; a drag moved them all.
    if (was == Drag::nodes && io.MouseDragMaxDistanceSqr[0] < 9 && !io.KeyCtrl && !io.KeyShift && nodes_.size() > 1) return choose(only_);
    if (was != Drag::link || static_cast<std::size_t>(link_from_.box) >= p.nodes.size()) return;
    if (p.style == Style::arrows) {
        if (box >= 0 && box != link_from_.box) done.linked = NewLink{link_from_.box, 0, box, 0};
    } else if (pin.box >= 0 && pin.output != link_from_.output) {
        const auto& [from, to] = pin.output ? std::pair{pin, link_from_} : std::pair{link_from_, pin};
        done.linked = NewLink{from.box, from.index, to.box, to.index};
    }
}

NodeCanvas::Done NodeCanvas::draw(const char* id, const Picture& p, ImVec2 size) {
    Done done;
    size = {std::max(size.x, 1.f), std::max(size.y, 1.f)};
    origin_ = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();

    boxes_.clear();
    index_.clear();
    for (const Node& n : p.nodes) {
        index_[n.id] = boxes_.size();
        boxes_.push_back(n.height > 0 ? CanvasBox{n.x, n.y, n.width, n.height}
                                      : CanvasBox::of(n.x, n.y, n.width, static_cast<int>(n.inputs.size()), static_cast<int>(n.outputs.size())));
    }
    std::erase_if(nodes_, [&](const std::string& n) { return !index_.contains(n); });
    if (!link_.empty() && std::ranges::find(p.links, link_, &Link::id) == p.links.end()) link_.clear();
    if (framed_ && (framed_->x != size.x || framed_->y != size.y)) {
        view_.frame(boxes_, static_cast<double>(size.x), static_cast<double>(size.y), 1.2, 40);
        framed_ = size;
    }
    if (const auto it = index_.find(std::exchange(show_, {})); it != index_.end()) {
        const CanvasPoint at = view_.to_screen(boxes_[it->second].middle());
        const auto width = static_cast<double>(size.x), height = static_cast<double>(size.y);
        if (at.x < 0 || at.y < 0 || at.x > width || at.y > height) view_.pan(width / 2 - at.x, height / 2 - at.y), framed_.reset();
    }

    // The mouse moves the canvas first, so that the picture follows it at once.
    const float moved_x = io.MouseDelta.x, moved_y = io.MouseDelta.y;
    const bool pans = ImGui::IsItemActive() && (ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4));
    if (pans && drag_ == Drag::none) view_.pan(static_cast<double>(moved_x), static_cast<double>(moved_y));
    const CanvasPoint mouse = from_mouse();
    if (pans || (hovered && (io.MouseWheel != 0 || ImGui::IsMouseClicked(ImGuiMouseButton_Left)))) framed_.reset();
    if (hovered && io.MouseWheel != 0) view_.zoom_about(mouse, std::pow(1.12, static_cast<double>(io.MouseWheel)));

    // What is under it.
    const bool arrows = p.style == Style::arrows;
    std::vector<CanvasCurve> curves;
    std::vector<std::pair<CanvasPoint, CanvasPoint>> lines;
    for (std::size_t i = 0; i < p.links.size(); ++i) {
        const Link& l = p.links[i];
        if (arrows) lines.push_back(arrow(p, i));
        else curves.push_back(CanvasCurve::between(boxes_[static_cast<std::size_t>(l.from)].pin(true, l.output), boxes_[static_cast<std::size_t>(l.to)].pin(false, l.input)));
    }
    const CanvasView::Pin pin = hovered && !arrows ? view_.pin_at(boxes_, mouse, static_cast<double>(kPinReach)) : CanvasView::Pin{};
    const int box = hovered && pin.box < 0 ? view_.box_at(boxes_, mouse) : -1;
    int link = -1;
    if (hovered && pin.box < 0 && box < 0) {
        if (!arrows) link = view_.curve_at(curves, mouse, static_cast<double>(kLinkReach));
        for (std::size_t i = 0; i < lines.size() && link < 0; ++i) {
            if (distance_to_line(mouse, lines[i].first, lines[i].second) < static_cast<double>(kLinkReach)) link = static_cast<int>(i);
        }
    }
    const std::string link_id = link >= 0 ? p.links[static_cast<std::size_t>(link)].id : "";

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press(p, pin, box, link_id, done);
    if (hovered && box >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) done.opened = p.nodes[static_cast<std::size_t>(box)].id;
    if (drag_ == Drag::nodes && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3) && (moved_x != 0 || moved_y != 0)) {
        for (const auto& [node, at] : started_) {
            if (index_.contains(node)) done.moved.emplace_back(node, CanvasPoint{at.x + (mouse.x - pressed_.x) / view_.zoom(), at.y + (mouse.y - pressed_.y) / view_.zoom()});
        }
    }
    if (drag_ == Drag::area) {
        nodes_ = before_;
        for (const int b : view_.boxes_in(boxes_, pressed_, mouse)) nodes_.insert(p.nodes[static_cast<std::size_t>(b)].id);
        if (nodes_ != before_) link_.clear();
    }
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[1] < 16) {
        if (box >= 0 && !nodes_.contains(p.nodes[static_cast<std::size_t>(box)].id)) choose(p.nodes[static_cast<std::size_t>(box)].id), done.chose = true;
        else if (link >= 0) choose_link(link_id), done.chose = true;
        done.menu = view_.to_canvas(mouse);
    }
    done.remove = ImGui::IsWindowFocused() && !io.WantTextInput && drag_ == Drag::none && (!nodes_.empty() || !link_.empty()) && ImGui::IsKeyPressed(ImGuiKey_Delete, false);

    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImVec2 end{origin_.x + size.x, origin_.y + size.y};
    draw->PushClipRect(origin_, end, true);
    draw->AddRectFilled(origin_, end, fade(ImGuiCol_FrameBg, 0.6f));
    draw_grid(draw, size);
    const auto color_of = [&](std::size_t i) {
        const Link& l = p.links[i];
        if (l.id == link_) return fade(ImGuiCol_CheckMark);
        if (l.live > 0) return packed(tone(Tone::success), 0.5f + 0.5f * std::min(1.f, l.live));
        return fade(ImGuiCol_Text, static_cast<int>(i) == link ? 0.9f : 0.5f);
    };
    const auto place = [&](CanvasPoint s) { return ImVec2{origin_.x + static_cast<float>(s.x), origin_.y + static_cast<float>(s.y)}; };
    for (std::size_t i = 0; i < curves.size(); ++i) {
        const auto& q = curves[i].points;
        draw->AddBezierCubic(on_screen(q[0]), on_screen(q[1]), on_screen(q[2]), on_screen(q[3]), color_of(i), p.links[i].id == link_ ? 3.f : 2.f);
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& [a, b] = lines[i];
        const ImU32 color = color_of(i);
        const double length = std::max(1.0, std::hypot(b.x - a.x, b.y - a.y)), dx = (b.x - a.x) / length, dy = (b.y - a.y) / length;
        const CanvasPoint m{(a.x + b.x) / 2, (a.y + b.y) / 2};
        draw->AddLine(place(a), place(b), color, p.links[i].id == link_ ? 3.f : 1.6f);
        draw->AddTriangleFilled(place({m.x + dx * 8, m.y + dy * 8}), place({m.x - dx * 5 - dy * 5, m.y - dy * 5 + dx * 5}), place({m.x - dx * 5 + dy * 5, m.y - dy * 5 - dx * 5}), color);
        const float text = static_cast<float>(kText * view_.zoom()) * 0.9f;
        if (static_cast<double>(text) < kSmallestText) continue;
        if (p.links[i].from < 0) draw->AddText(nullptr, text, place({a.x - 10, a.y - static_cast<double>(text) - 4}), fade(ImGuiCol_TextDisabled), "Any State");
        draw->AddText(nullptr, text, place({m.x + 8, dx > 0 ? m.y + 2 : m.y - static_cast<double>(text) - 2}), fade(ImGuiCol_TextDisabled), p.links[i].label.c_str());
    }
    for (std::size_t i = 0; i < p.nodes.size(); ++i) draw_node(draw, p.nodes[i], boxes_[i], pin, static_cast<int>(i));
    if (drag_ == Drag::link && static_cast<std::size_t>(link_from_.box) < boxes_.size()) {
        const CanvasBox& b = boxes_[static_cast<std::size_t>(link_from_.box)];
        draw->AddLine(on_screen(arrows ? b.middle() : b.pin(link_from_.output, link_from_.index)), io.MousePos, packed(tone(Tone::warning)), 2);
    }
    if (drag_ == Drag::area) {
        draw->AddRectFilled(place(pressed_), io.MousePos, fade(ImGuiCol_CheckMark, 0.12f));
        draw->AddRect(place(pressed_), io.MousePos, fade(ImGuiCol_CheckMark, 0.7f));
    }
    draw->PopClipRect();
    // Let go also when that was outside.
    if (drag_ != Drag::none && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) release(p, pin, box, done);
    return done;
}

}  // namespace mason::editor
