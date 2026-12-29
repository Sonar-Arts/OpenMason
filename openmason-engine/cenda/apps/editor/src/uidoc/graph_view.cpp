#include "uidoc/graph_view.hpp"

#include "graph_kinds.hpp"
#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mason::editor::uidoc {

namespace {

constexpr double kLabelGap = 36, kTitlePad = 30;
constexpr std::size_t kShort = 16;  // letters

std::string number_text(double n) { return ui::is_integral(n) ? std::to_string(static_cast<long long>(n)) : ui::java_text(n); }

std::string_view stripped(std::string_view s) {
    const std::size_t from = s.find_first_not_of(" \t\n\v\f\r");
    return from == std::string_view::npos ? std::string_view() : s.substr(from, s.find_last_not_of(" \t\n\v\f\r") - from + 1);
}

template <typename T>
std::optional<T> parsed(std::string_view s) {
    if (s.starts_with('+') && !s.starts_with("+-")) s.remove_prefix(1);
    T n{};
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
    return s.empty() || error != std::errc() || end != s.data() + s.size() ? std::nullopt : std::optional(n);
}

std::optional<ui::Value> number_value(std::string_view s) {
    const std::optional<double> n = parsed<double>(s);
    return n && std::isfinite(*n) ? std::optional(ui::Value(*n)) : std::nullopt;
}

std::optional<ui::Value> bool_value(std::string_view s) {
    std::string low(s);
    for (char& c : low) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return low == "true" ? std::optional(ui::Value(true)) : low == "false" ? std::optional(ui::Value(false)) : std::nullopt;
}

std::optional<ui::Value> json_value(std::string_view s) {
    ui::Findings findings;
    std::optional<ui::Value> v = author::parse_json(s, "literal", findings);
    return findings.has_errors() ? std::nullopt : v;
}

std::optional<ui::Value> if_fits(ui::PortType type, std::optional<ui::Value> v) { return v && author::accepts_literal(type, *v) ? v : std::nullopt; }

}  // namespace

// --- The picture ------------------------------------------------------------------------------------------

int GraphView::index_of(std::string_view node) const {
    const auto n = std::ranges::find(nodes, node, &Node::id);
    return n == nodes.end() ? -1 : static_cast<int>(n - nodes.begin());
}

const GraphView::Node* GraphView::find(std::string_view node) const {
    const int i = index_of(node);
    return i < 0 ? nullptr : &nodes[static_cast<std::size_t>(i)];
}

const GraphView::Pin& GraphView::pin(const CanvasView::Pin& at) const {
    const Node& n = nodes[static_cast<std::size_t>(at.box)];
    return (at.output ? n.outputs : n.inputs)[static_cast<std::size_t>(at.index)];
}

std::vector<CanvasCurve> GraphView::curves() const {
    std::vector<CanvasCurve> out;
    for (const Link& l : links) out.push_back(l.curve);
    return out;
}

int pin_index(const std::vector<GraphView::Pin>& pins, std::string_view name) {
    const auto p = std::ranges::find_if(pins, [&](const GraphView::Pin& pin) { return pin.port.name == name; });
    return p == pins.end() ? -1 : static_cast<int>(p - pins.begin());
}

GraphView graph_view(const GraphSession& s, const std::string& body, const std::function<double(const std::string&)>& measure) {
    GraphView out;
    const std::vector<author::GraphEdge>& edges = s.edges(body);
    std::set<std::pair<std::string_view, std::string_view>> read, fed;  // outputs and inputs with a link
    for (const author::GraphEdge& e : edges) {
        read.emplace(e.from_node, e.from_port);
        fed.emplace(e.to_node, e.to_port);
    }
    for (const author::GraphNode& n : s.nodes(body)) {
        const author::NodeKind* const kind = author::node_kind(n.kind);
        const author::Ports ports = s.ask().ports(body, n.id);
        GraphView::Node node{.id = n.id, .title = kind == nullptr ? n.kind : std::string(kind->title), .category = kind == nullptr ? "" : std::string(kind->category)};
        if (kind != nullptr) {
            node.role = kind->is_event() ? GraphView::Role::event : ports.runs() || ports.leads_on() ? GraphView::Role::statement : GraphView::Role::pure;
        }
        double left = 0, right = 0;
        for (const author::Port& p : ports.inputs) {
            GraphView::Pin pin{p, p.name, fed.contains({n.id, p.name})};
            if (!p.is_exec() && !pin.connected) {
                const auto literal = n.inputs.find(p.name);
                if (literal != n.inputs.end()) pin.label += " = " + short_text(literal->second);
                else if (p.default_value) pin.label += " = " + short_text(*p.default_value);
            }
            left = std::max(left, measure(pin.label));
            node.inputs.push_back(std::move(pin));
        }
        for (const author::Port& p : ports.outputs) {
            right = std::max(right, measure(p.name));
            node.outputs.push_back({p, p.name, read.contains({n.id, p.name})});
        }
        const double width = std::max(measure(node.title) + kTitlePad, left + right + kLabelGap);
        out.boxes.push_back(CanvasBox::of(n.x, n.y, width, static_cast<int>(node.inputs.size()), static_cast<int>(node.outputs.size())));
        out.nodes.push_back(std::move(node));
    }
    for (const author::GraphEdge& e : edges) {
        const int from = out.index_of(e.from_node), to = out.index_of(e.to_node);
        if (from < 0 || to < 0) continue;
        const auto a = static_cast<std::size_t>(from), b = static_cast<std::size_t>(to);
        const int output = pin_index(out.nodes[a].outputs, e.from_port), input = pin_index(out.nodes[b].inputs, e.to_port);
        if (output < 0 || input < 0) continue;
        out.links.push_back({e, CanvasCurve::between(out.boxes[a].pin(true, output), out.boxes[b].pin(false, input)), out.nodes[a].outputs[static_cast<std::size_t>(output)].port.type});
    }
    return out;
}

CommentHit comment_at(const CanvasView& view, const std::vector<author::GraphComment>& comments, CanvasPoint screen) {
    const CanvasPoint p = view.to_canvas(screen);
    const double grip = kCommentGrip / view.zoom();
    for (std::size_t i = comments.size(); i-- > 0;) {
        const author::GraphComment& c = comments[i];
        if (!c.contains(p.x, p.y)) continue;
        if (p.x >= c.x + c.width - grip && p.y >= c.y + c.height - grip) return {static_cast<int>(i), true};
        if (p.y <= c.y + kCommentTitle) return {static_cast<int>(i), false};
    }
    return {};
}

// --- Values -----------------------------------------------------------------------------------------------

std::string short_text(const ui::Value& v) {
    std::string s = "nil";
    if (const bool* const b = v.boolean()) s = *b ? "true" : "false";
    else if (const double* const n = v.number()) s = number_text(*n);
    else if (const std::string* const text = v.string()) s = '"' + *text + '"';
    else if (const ui::Array* const a = v.array()) s = "[" + std::to_string(a->size()) + "]";
    else if (const ui::Object* const o = v.object()) s = "{" + std::to_string(o->size()) + "}";
    std::ranges::replace(s, '\n', ' ');
    const auto begins = [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; };  // a letter
    if (static_cast<std::size_t>(std::ranges::count_if(s, begins)) <= kShort) return s;
    std::size_t end = 0;
    for (std::size_t letters = 0; end < s.size() && (letters += begins(s[end])) < kShort; end++) {}
    return s.substr(0, end) + "~";
}

std::string edit_text(const ui::Value& v) {
    if (v.is_null()) return "";
    if (const bool* const b = v.boolean()) return *b ? "true" : "false";
    if (const double* const n = v.number()) return number_text(*n);
    if (const std::string* const s = v.string()) return *s;
    return author::write_json(v);
}

std::optional<ui::Value> parse_literal(ui::PortType type, const std::string& text) {
    const std::string_view t = stripped(text);
    switch (type) {
        case ui::PortType::kBool: return bool_value(t);
        case ui::PortType::kInt: {
            const std::optional<long long> n = parsed<long long>(t);
            return n ? std::optional(ui::Value(static_cast<double>(*n))) : std::nullopt;
        }
        case ui::PortType::kNumber: return number_value(t);
        case ui::PortType::kString:
        case ui::PortType::kAsset: return ui::Value(text);
        case ui::PortType::kColor: return if_fits(type, ui::Value(t));
        case ui::PortType::kList:
        case ui::PortType::kObject: return if_fits(type, json_value(text));
        case ui::PortType::kAny: break;
        case ui::PortType::kExec: return std::nullopt;
    }
    if (const auto b = bool_value(t)) return b;
    if (const auto n = number_value(t)) return n;
    if (t.starts_with('[') || t.starts_with('{')) {
        if (const auto v = json_value(t)) return v;
    }
    return ui::Value(text);
}

// --- Choosing ---------------------------------------------------------------------------------------------

std::string port_for(const author::Port& dragged, bool dragged_output, const author::Ports& candidate) {
    std::string converting;
    for (const author::Port& p : dragged_output ? candidate.inputs : candidate.outputs) {
        const author::Assign how = dragged_output ? author::assign(dragged.type, p.type) : author::assign(p.type, dragged.type);
        if (how == author::Assign::kNone) continue;
        const bool any = p.type == ui::PortType::kAny || dragged.type == ui::PortType::kAny;
        if (p.type == dragged.type || (how == author::Assign::kDirect && p.is_exec() == dragged.is_exec() && !any)) return p.name;
        if (converting.empty()) converting = p.name;
    }
    return converting;
}

bool LitRow::set_count(int count) {
    const bool other = count != count_;
    count_ = std::max(0, count);
    set(other ? 0 : row_);
    return other;
}

}  // namespace mason::editor::uidoc
