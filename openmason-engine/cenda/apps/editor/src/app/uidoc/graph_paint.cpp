// How the canvas of a behaviour graph is drawn.
#include "app/cards.hpp"
#include "app/uidoc/graph_canvas.hpp"
#include "app/uidoc/panel_widgets.hpp"
#include "app/uidoc/value_fields.hpp"
#include "graph_kinds.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::editor::uiwork {

namespace {

constexpr double kGlow = 0.6;  // seconds after a node ran

ImU32 rgba(float r, float g, float b, float a) { return ImGui::ColorConvertFloat4ToU32({r, g, b, a}); }

ImU32 faded(ImU32 color, float by) {
    const int a = static_cast<int>(static_cast<float>(color >> 24) * by);
    return (color & 0x00FFFFFF) | static_cast<ImU32>(std::clamp(a, 0, 255)) << 24;
}

// Tones in the middle, to be read on light and dark themes.
ImU32 pin_color(ui::PortType t, float alpha) {
    switch (t) {
        case ui::PortType::kBool: return rgba(0.86f, 0.30f, 0.32f, alpha);
        case ui::PortType::kInt: return rgba(0.20f, 0.72f, 0.74f, alpha);
        case ui::PortType::kNumber: return rgba(0.38f, 0.74f, 0.30f, alpha);
        case ui::PortType::kString: return rgba(0.82f, 0.38f, 0.78f, alpha);
        case ui::PortType::kColor: return rgba(0.94f, 0.58f, 0.18f, alpha);
        case ui::PortType::kAsset: return rgba(0.88f, 0.76f, 0.20f, alpha);
        case ui::PortType::kList: return rgba(0.58f, 0.46f, 0.88f, alpha);
        case ui::PortType::kObject: return rgba(0.30f, 0.56f, 0.92f, alpha);
        case ui::PortType::kAny:
        case ui::PortType::kExec: break;
    }
    return rgba(0.60f, 0.62f, 0.66f, alpha);
}

// One for each category, by the hash Java has of its name.
ImU32 category_color(const std::string& category, bool event) {
    std::uint32_t hash = 0;
    for (const char c : category) hash = hash * 31 + static_cast<unsigned char>(c);
    const std::int64_t mixed = static_cast<std::int64_t>(static_cast<std::int32_t>(hash)) * 2654435761LL;
    const float hue = static_cast<float>((mixed % 360 + 360) % 360) / 360;
    float r = 0, g = 0, b = 0;
    ImGui::ColorConvertHSVtoRGB(hue, event ? 0.62f : 0.45f, event ? 0.62f : 0.50f, r, g, b);
    return rgba(r, g, b, 1);
}

float unit() { return points(1); }

}  // namespace

ImU32 graph_hex(const std::string& hex) {
    if (!author::accepts_literal(ui::PortType::kColor, ui::Value(hex))) return 0;
    const fields::Rgba c = fields::parse_hex(hex);
    return rgba(c.r, c.g, c.b, c.a);
}

void GraphCanvas::paint_text(ImDrawList* dl, const GraphCamera& view, ImVec2 at, ImU32 color, const std::string& s, float size) const {
    const float zoom = static_cast<float>(view.zoom()) / unit() * size;
    dl->AddText(ImGui::GetFont(), std::max(6.f, std::floor(ImGui::GetFontSize() * zoom + 0.5f)), at, color, s.data(), s.data() + s.size());
}

void GraphCanvas::paint_curve(ImDrawList* dl, const GraphCamera& view, const CanvasCurve& c, ImU32 color, float width) const {
    dl->AddBezierCubic(on_screen(view, c.points[0]), on_screen(view, c.points[1]), on_screen(view, c.points[2]), on_screen(view, c.points[3]), color, points(width));
}

void GraphCanvas::paint(GraphState& st, bool hovered) {
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    const GraphCamera& view = st.view();
    const CanvasPoint at = mouse();
    const ImVec2 end{origin_.x + size_.x, origin_.y + size_.y};
    dl->PushClipRect(origin_, end, true);
    dl->AddRectFilled(origin_, end, widgets::frame(1));
    paint_grid(dl, view);

    Problems problems;
    for (const author::GraphDiagnostic& d : st.session->diagnostics()) {
        if (d.function == st.body && !d.node.empty()) problems[d.node].push_back(&d);
    }
    Names paused;
    for (const Screen::GraphDebug::Paused& p : st.debug.paused) paused.insert(p.graph + "#" + p.node);

    paint_comments(dl, st, view);
    paint_groups(dl, st, view);
    const bool idle = hovered && drag_ == Drag::none;
    const GraphCamera::Pin pin = idle ? view.pin_at(seen_.boxes, at, static_cast<double>(points(10))) : GraphCamera::Pin{};
    const int box = idle && pin.box < 0 ? view.box_at(seen_.boxes, at) : -1;
    paint_links(dl, st, view, idle && pin.box < 0 && box < 0 ? link_at(view, at) : -1);
    for (std::size_t i = 0; i < seen_.nodes.size(); i++) paint_node(dl, st, view, i, problems, paused);
    if (drag_ == Drag::link) {
        paint_new_link(dl, st, view);
    } else if (drag_ == Drag::area) {
        const auto place = [&](double x, double y) { return ImVec2{origin_.x + static_cast<float>(x), origin_.y + static_cast<float>(y)}; };
        const ImVec2 low = place(std::min(corner_.x, at.x), std::min(corner_.y, at.y)), high = place(std::max(corner_.x, at.x), std::max(corner_.y, at.y));
        dl->AddRectFilled(low, high, widgets::color(ImGuiCol_CheckMark, 0.15f));
        dl->AddRect(low, high, widgets::color(ImGuiCol_CheckMark, 0.8f));
    }
    dl->PopClipRect();

    if (pin.box >= 0) return pin_tooltip(st, pin);
    const auto wrong = box < 0 ? problems.end() : problems.find(seen_.nodes[static_cast<std::size_t>(box)].id);
    if (wrong == problems.end()) return;
    std::string text;
    for (const author::GraphDiagnostic* const d : wrong->second) text += (text.empty() ? "" : "\n") + std::string(severity_name(*d)) + ": " + d->message;
    ImGui::SetTooltip("%s", text.c_str());
}

void GraphCanvas::paint_grid(ImDrawList* dl, const GraphCamera& view) const {
    double step = 32 * view.zoom();
    if (step < static_cast<double>(points(8))) step *= 5;
    const CanvasPoint zero = view.to_screen({});
    const ImU32 thin = widgets::border(0.18f), strong = widgets::border(0.35f);
    const auto lines = [&](double pan, float room, auto&& line) {
        for (double v = pan - std::floor(pan / step) * step; v < static_cast<double>(room); v += step) {
            line(static_cast<float>(v), std::llround((v - pan) / step) % 5 == 0 ? strong : thin);
        }
    };
    lines(zero.x, size_.x, [&](float x, ImU32 color) { dl->AddLine({origin_.x + x, origin_.y}, {origin_.x + x, origin_.y + size_.y}, color); });
    lines(zero.y, size_.y, [&](float y, ImU32 color) { dl->AddLine({origin_.x, origin_.y + y}, {origin_.x + size_.x, origin_.y + y}, color); });
}

void GraphCanvas::paint_comments(ImDrawList* dl, const GraphState& st, const GraphCamera& view) const {
    const float zoom = static_cast<float>(view.zoom()), title = static_cast<float>(kCommentTitle) * zoom, grip = static_cast<float>(kCommentGrip) * zoom * 0.8f;
    for (const author::GraphComment& c : st.session->layout().comments) {
        if (c.function != st.body) continue;
        const ImVec2 low = on_screen(view, {c.x, c.y}), high = on_screen(view, {c.x + c.width, c.y + c.height});
        const ImU32 own = graph_hex(c.color), color = own != 0 ? own : widgets::color(ImGuiCol_Header, 1);
        dl->AddRectFilled(low, high, faded(color, 0.16f), 6 * zoom);
        dl->AddRectFilled(low, {high.x, low.y + title}, faded(color, 0.38f), 6 * zoom, ImDrawFlags_RoundCornersTop);
        const bool chosen = c.id == st.comment;
        dl->AddRect(low, high, chosen ? widgets::color(ImGuiCol_CheckMark, 1) : faded(color, 0.6f), 6 * zoom, 0, points(chosen ? 2.5f : 1.2f));
        if (zoom / unit() >= 0.35f) paint_text(dl, view, {low.x + points(8), low.y + (title - ImGui::GetFontSize() * zoom / unit()) / 2}, widgets::text(0.95f), c.text);
        dl->AddTriangleFilled({high.x - grip, high.y - points(2)}, {high.x - points(2), high.y - points(2)}, {high.x - points(2), high.y - grip}, widgets::text(0.4f));
    }
}

void GraphCanvas::paint_groups(ImDrawList* dl, const GraphState& st, const GraphCamera& view) const {
    const float zoom = static_cast<float>(view.zoom()), pad = points(10);
    for (const author::GraphGroup& g : st.session->layout().groups) {
        if (g.function != st.body) continue;
        constexpr double far = std::numeric_limits<double>::max();
        CanvasPoint from{far, far}, to{-far, -far};
        for (const std::string& id : g.nodes) {
            const int n = seen_.index_of(id);
            if (n < 0) continue;
            const CanvasBox& b = seen_.boxes[static_cast<std::size_t>(n)];
            from = {std::min(from.x, b.x), std::min(from.y, b.y)};
            to = {std::max(to.x, b.x + b.width), std::max(to.y, b.y + b.height)};
        }
        if (from.x > to.x) continue;
        const ImVec2 low = on_screen(view, from), high = on_screen(view, to);
        const ImU32 color = widgets::color(ImGuiCol_CheckMark, 0.55f);
        dl->AddRect({low.x - pad, low.y - pad - points(14)}, {high.x + pad, high.y + pad}, color, 8 * zoom, 0, points(1.5f));
        if (zoom / unit() >= 0.4f) paint_text(dl, view, {low.x - pad + points(6), low.y - pad - points(12)}, color, g.title);
    }
}

void GraphCanvas::paint_links(ImDrawList* dl, const GraphState& st, const GraphCamera& view, int hot) const {
    const float zoom = std::clamp(static_cast<float>(view.zoom()) / unit(), 0.7f, 1.5f);
    for (std::size_t i = 0; i < seen_.links.size(); i++) {
        const GraphView::Link& l = seen_.links[i];
        const bool under = static_cast<int>(i) == hot, touched = st.is_chosen(l.edge.from_node) || st.is_chosen(l.edge.to_node);
        const ImU32 color = l.exec() ? widgets::text(touched || under ? 1.f : 0.7f) : pin_color(l.type, touched || under ? 1.f : 0.8f);
        paint_curve(dl, view, l.curve, color, (l.exec() ? 3.f : 2.f) * zoom + (under ? 1.5f : touched ? 0.8f : 0));
    }
}

void GraphCanvas::paint_new_link(ImDrawList* dl, const GraphState& st, const GraphCamera& view) const {
    const int node = seen_.index_of(link_.node);
    if (node < 0) return;
    const auto box = [&](int n) -> const CanvasBox& { return seen_.boxes[static_cast<std::size_t>(n)]; };
    const GraphView::Node& from = seen_.nodes[static_cast<std::size_t>(node)];
    const int index = pin_index(link_.output ? from.outputs : from.inputs, link_.port.name);
    if (index < 0) return;
    const CanvasPoint start = box(node).pin(link_.output, index), at = mouse();
    CanvasPoint end = view.to_canvas(at);
    std::string why;
    if (const GraphCamera::Pin to = view.pin_at(seen_.boxes, at, static_cast<double>(points(10))); to.box >= 0) {
        end = box(to.box).pin(to.output, to.index);
        why = st.ask().link_problem(st.body, link_.node, link_.port.name, seen_.nodes[static_cast<std::size_t>(to.box)].id, seen_.pin(to).port.name);
    }
    const bool exec = link_.port.is_exec();
    paint_curve(dl, view, link_.output ? CanvasCurve::between(start, end) : CanvasCurve::between(end, start),
                !why.empty() ? packed(Tone::error, 1) : exec ? widgets::text(0.9f) : pin_color(link_.port.type, 0.9f), exec ? 3.2f : 2.2f);
    if (!why.empty()) ImGui::SetTooltip("%s", why.c_str());
}

void GraphCanvas::paint_node(ImDrawList* dl, const GraphState& st, const GraphCamera& view, std::size_t node, const Problems& problems, const Names& paused) const {
    const GraphView::Node& n = seen_.nodes[node];
    const CanvasBox& b = seen_.boxes[node];
    const ImVec2 low = on_screen(view, {b.x, b.y}), high = on_screen(view, {b.x + b.width, b.y + b.height});
    if (high.x < origin_.x - 10 || high.y < origin_.y - 30 || low.x > origin_.x + size_.x + 10 || low.y > origin_.y + size_.y + 10) return;
    const float zoom = static_cast<float>(view.zoom()), scale = zoom / unit(), letters = ImGui::GetFontSize() * scale;
    const float round = 6 * zoom, head = static_cast<float>(CanvasBox::kHeader) * zoom;
    const auto around = [&](float by, ImU32 color, float rounding, float width) {
        by = points(by);
        dl->AddRect({low.x - by, low.y - by}, {high.x + by, high.y + by}, color, rounding, 0, points(width));
    };
    const std::string place = st.place(n.id);
    const auto found = problems.find(n.id);
    const bool troubled = found != problems.end(), wrong = troubled && std::ranges::any_of(found->second, [](const auto* d) { return d->is_error(); });

    // What the graph did here a moment ago glows.
    const auto ran = st.debug.hits.find(place);
    const bool hit = ran != st.debug.hits.end();
    if (const double age = hit ? st.time - ran->second.time : -1; age >= 0 && age <= kGlow) {
        const float strength = static_cast<float>(1 - age / kGlow), off = points(6);
        dl->AddRectFilled({low.x - off, low.y - off}, {high.x + off, high.y + off}, packed(Tone::success, 0.28f * strength), round + points(5));
        around(3, packed(Tone::success, 0.9f * strength), round + points(3), 2.5f);
    }
    dl->AddRectFilled({low.x + points(2), low.y + points(3)}, {high.x + points(2), high.y + points(3)}, rgba(0, 0, 0, 0.2f), round);
    dl->AddRectFilled(low, high, widgets::color(ImGuiCol_PopupBg, 0.97f), round);
    const ImU32 color = n.role == GraphView::Role::unknown ? rgba(0.40f, 0.42f, 0.46f, 1)
                        : n.role == GraphView::Role::pure  ? faded(category_color(n.category, false), 0.85f)
                                                           : category_color(n.category, n.role == GraphView::Role::event);
    dl->AddRectFilled(low, {high.x, low.y + head}, color, round, ImDrawFlags_RoundCornersTop);
    around(0, wrong ? packed(Tone::error, 1) : widgets::border(0.9f), round, wrong ? 2.5f : 1);
    if (st.is_chosen(n.id)) around(2, widgets::color(ImGuiCol_CheckMark, 1), round + points(2), 2.5f);
    if (scale >= 0.3f) paint_text(dl, view, {low.x + 10 * zoom, low.y + (head - letters) / 2}, rgba(0.97f, 0.97f, 0.98f, 1), n.title);
    paint_pins(dl, view, node);

    // Badges: what is wrong, how often it ran, a breakpoint, that it waits there.
    const float middle = low.y + head / 2;
    if (troubled) {
        const float r = std::max(points(4), 8 * zoom);
        const ImVec2 at{high.x - r - points(4), middle};
        dl->AddCircleFilled(at, r, packed(wrong ? Tone::error : Tone::warning, 1));
        if (scale >= 0.5f) paint_text(dl, view, {at.x - 3 * zoom, middle - letters * 0.9f / 2}, rgba(0.08f, 0.08f, 0.1f, 1), "!", 0.9f);
    }
    if (hit && scale >= 0.45f) {
        const std::string count = "x" + std::to_string(ran->second.count);
        const float width = ImGui::CalcTextSize(count.c_str()).x * scale * 0.85f + points(8);
        const ImVec2 corner{high.x - points(2), low.y - points(3)};
        const ImVec4 under = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), green = tone(Tone::success);
        dl->AddRectFilled({corner.x - width, corner.y - 14 * zoom}, corner, rgba((under.x + green.x) / 2, (under.y + green.y) / 2, (under.z + green.z) / 2, 0.95f), 7 * zoom);
        paint_text(dl, view, {corner.x - width + points(4), corner.y - 13 * zoom}, widgets::text(1), count, 0.85f);
    }
    if (st.has_breakpoint(n.id)) {
        const float r = std::max(points(4), 5.5f * zoom);
        dl->AddCircleFilled({low.x - points(2), middle}, r, packed(Tone::error, 1));
        dl->AddCircle({low.x - points(2), middle}, r, rgba(1, 1, 1, 0.8f), 0, points(1.2f));
    }
    if (paused.contains(place)) {
        around(4, packed(Tone::warning, 1), 8 * zoom, 3);
        paint_text(dl, view, {low.x, low.y - 18 * zoom - points(2)}, packed(Tone::warning, 1), "PAUSED HERE");
    }
}

void GraphCanvas::paint_pins(ImDrawList* dl, const GraphCamera& view, std::size_t node) const {
    const GraphView::Node& n = seen_.nodes[node];
    const CanvasBox& b = seen_.boxes[node];
    const float zoom = static_cast<float>(view.zoom()), scale = zoom / unit(), r = std::max(points(3), 6 * zoom * 0.85f), letters = ImGui::GetFontSize() * scale;
    const auto draw = [&](const std::vector<GraphView::Pin>& pins, bool output) {
        for (std::size_t i = 0; i < pins.size(); i++) {
            const GraphView::Pin& p = pins[i];
            const ImVec2 at = on_screen(view, b.pin(output, static_cast<int>(i)));
            if (p.port.is_exec()) {
                const ImVec2 up{at.x - r * 0.8f, at.y - r}, down{at.x - r * 0.8f, at.y + r}, tip{at.x + r, at.y};
                if (p.connected) dl->AddTriangleFilled(up, down, tip, widgets::text(0.95f));
                else dl->AddTriangle(up, down, tip, widgets::text(0.95f), points(1.6f));
            } else if (p.connected) {
                dl->AddCircleFilled(at, r, pin_color(p.port.type, 1));
            } else {
                dl->AddCircle(at, r, pin_color(p.port.type, 1), 0, points(1.8f));
            }
            if (scale < 0.45f) continue;
            const float width = output ? ImGui::CalcTextSize(p.label.data(), p.label.data() + p.label.size()).x * scale : 0;
            paint_text(dl, view, {output ? at.x - 12 * zoom - width : at.x + 12 * zoom, at.y - letters / 2}, widgets::text(0.9f), p.label);
        }
    };
    draw(n.inputs, false);
    draw(n.outputs, true);
}

void GraphCanvas::pin_tooltip(const GraphState& st, const GraphCamera::Pin& at) const {
    const author::Port& port = seen_.pin(at).port;
    std::string text = port.name + " : " + std::string(ui::word(port.type));
    if (!port.doc.empty()) text += "\n" + port.doc;
    if (at.output && !port.is_exec() && st.running != nullptr) {
        const auto v = st.debug.values.find(st.place(seen_.nodes[static_cast<std::size_t>(at.box)].id) + "." + port.name);
        text += "\nlast value: ";
        if (v == st.debug.values.end()) text += "(not run yet)";
        else text += edit_text(v->second).empty() ? short_text(v->second) : edit_text(v->second);
    }
    ImGui::SetTooltip("%s", text.c_str());
}

}  // namespace mason::editor::uiwork
