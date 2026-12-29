// The Particles workspace: the graph of a custom module.
#include "app/fx_workspace.hpp"

#include "app/fx_widgets.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <utility>

namespace mason::editor {

using namespace fx_ui;
namespace omfx = fx::omfx;
using omfx::Op;

namespace {

struct Group {
    const char* title;
    std::vector<Op> ops;
};
const std::vector<Group>& palette() {
    static const std::vector<Group> all{{"Sources and sinks", {Op::read, Op::write, Op::constant, Op::dt, Op::wind, Op::random}},
                                        {"Math", {Op::add, Op::sub, Op::mul, Op::div, Op::min, Op::max, Op::neg, Op::abs, Op::sqrt, Op::floor}},
                                        {"Functions", {Op::sin, Op::cos, Op::exp, Op::lerp, Op::clamp, Op::curve}},
                                        {"Vectors", {Op::vec3, Op::x, Op::y, Op::z, Op::dot, Op::cross, Op::length, Op::normalize}},
                                        {"Noise", {Op::noise, Op::curl}}};
    return all;
}

ImVec4 color_of(Op op) {
    switch (op) {
        case Op::read: case Op::constant: case Op::dt: case Op::wind: case Op::random: return {0.2f, 0.45f, 0.35f, 1};
        case Op::write: return {0.55f, 0.3f, 0.25f, 1};
        case Op::noise: case Op::curl: return {0.45f, 0.3f, 0.55f, 1};
        default: return {0.25f, 0.33f, 0.5f, 1};
    }
}

std::string input_label(Op op, std::size_t i) {
    const auto of = [i](std::initializer_list<const char*> all) { return i < all.size() ? all.begin()[i] : "in"; };
    switch (op) {
        case Op::lerp: return of({"a", "b", "t"});
        case Op::clamp: return of({"x", "min", "max"});
        case Op::vec3: return of({"x", "y", "z"});
        case Op::write: return of({"value"});
        case Op::curve: return of({"t"});
        case Op::noise: case Op::curl: return of({"p"});
        default: return omfx::arity(op) == 2 ? of({"a", "b"}) : of({"in"});
    }
}

// Three digits at most, as Java's %.3g has them: with their zeros, and an exponent only for the very small and the large.
std::string number_text(float v) {
    if (v == std::rint(v)) return std::format("{:.0f}", v);
    const std::string scientific = std::format("{:.2e}", v);
    const int exponent = std::atoi(scientific.c_str() + scientific.find('e') + 1);
    return exponent < -4 || exponent > 2 ? scientific : std::format("{:.{}f}", v, 2 - exponent);
}

std::string note_of(const fx::DraftNode& n) {
    if (n.op == Op::read) return n.attribute.value_or("?");
    if (n.op == Op::write) return n.attribute ? "-> " + *n.attribute : "";
    if (n.op == Op::curve) return std::to_string(n.values.size() / 2) + " keys";
    if (n.op != Op::constant || n.values.empty()) return {};
    if (n.values.size() < 3) return number_text(n.values[0]);
    return "(" + number_text(n.values[0]) + ", " + number_text(n.values[1]) + ", " + number_text(n.values[2]) + ")";
}

NodeCanvas::Picture picture_of(const fx::GraphDraft& draft, const fx::Problems& problems) {
    NodeCanvas::Picture p;
    NodeCanvas::Style& s = p.style;
    s.zoomed = s.mouse_only = true;
    s.ground = {0.09f, 0.1f, 0.13f, 1};
    s.grid = {0.2f, 0.22f, 0.27f, 0.6f};
    s.node = {0.17f, 0.18f, 0.23f, 0.96f};
    s.edge = {0.3f, 0.32f, 0.4f, 1};
    s.link = {0.75f, 0.78f, 0.85f, 0.9f};
    s.chosen = {1, 0.85f, 0.35f, 1};
    s.marked = {1, 0.8f, 0.3f, 1};  // the link that is being made
    s.title = {0.95f, 0.95f, 0.97f, 1};
    s.label = {0.7f, 0.72f, 0.78f, 1};
    s.input = s.output = {0.6f, 0.8f, 1, 1};
    s.margin = 60;
    s.most = 1;
    s.least = 0.7;
    s.wheel = 1.1;
    for (const fx::DraftNode& n : draft.nodes) {
        NodeCanvas::Node node;
        node.id = n.id;
        node.title = std::string(fx::name_of(n.op)) + "  " + n.id;
        node.note = note_of(n);
        node.x = static_cast<double>(n.x);
        node.y = static_cast<double>(n.y);
        node.width = 150;
        node.color = color_of(n.op);
        node.wrong = problems.contains(n.id);
        for (std::size_t i = 0; i < n.inputs.size(); ++i) {
            node.inputs.push_back({input_label(n.op, i), false, n.inputs[i].empty()});
            const auto from = std::ranges::find(draft.nodes, n.inputs[i], &fx::DraftNode::id);
            if (from == draft.nodes.end()) continue;
            p.links.push_back({n.id + "|" + std::to_string(i), static_cast<int>(from - draft.nodes.begin()), 0, static_cast<int>(p.nodes.size()), static_cast<int>(i), 0, {}});
        }
        if (n.op != Op::write) node.outputs = {{}};
        p.nodes.push_back(std::move(node));
    }
    return p;
}

// Of a link's id: the node it leads to, and which of its inputs.
std::pair<std::string, int> input_of(const std::string& link) {
    const std::size_t bar = link.rfind('|');
    return {link.substr(0, bar), std::atoi(link.c_str() + bar + 1)};
}

float rounded(double v) { return static_cast<float>(std::floor(v + 0.5)); }

std::vector<std::string> attributes_for(const OpenFx& d, const fx::ModuleRef& at) {
    if (at.stage == omfx::Stage::emitter_update) return {"spawnRate", "emitterAge"};
    std::vector<std::string> out{"position", "velocity", "age", "lifetime", "normalizedAge", "rotation", "spin", "startSize", "endSize"};
    for (const omfx::Attribute& a : d.attributes(at.effect)) out.push_back(a.name);
    return out;
}

using Change = std::function<void(fx::GraphDraft&)>;
bool edit(OpenFx& d, const std::string& key, const Change& change) {
    return d.attempt([&] { d.edit_graph(key, change); });
}

}  // namespace

void FxWorkspace::open_graph(OpenFx& d, const std::optional<fx::ModuleRef>& at) {
    d.attempt([&] { d.open_graph(at); });
    d.canvas.choose("");
    d.canvas.frame();
}

void FxWorkspace::draw_graph(OpenFx& d) {
    if (!d.draft() || !d.graph_at()) {
        ImGui::TextDisabled("No graph open. In the Emitter Stack, add a custom module (+ Add module) or press");
        ImGui::TextDisabled("'Edit graph' on one. Built-in modules have fields instead of a graph.");
        return;
    }
    const auto draft = d.draft();
    const fx::ModuleRef at = *d.graph_at();
    if (d.graph_shown != at) {
        d.graph_shown = at;
        d.canvas.frame();
    }
    ImGui::Text("'%s' in %s / %s", draft->name.c_str(), at.effect.c_str(), fx::pretty_name(at.stage).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Frame")) d.canvas.frame();
    ImGui::SameLine();
    if (ImGui::SmallButton("Close")) {
        d.attempt([&] { d.open_graph(std::nullopt); });
        return;
    }
    const fx::Problems& problems = d.problems();
    if (problems.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(kWorks, "compiles - live in the preview");
    } else {
        const auto whole = problems.find("");
        ImGui::TextColored(kRefused, "Not applied yet: %s",
                           (whole != problems.end() ? whole->second : std::to_string(problems.size()) + " node(s) need attention (red)").c_str());
    }
    const fx::DraftNode* const chosen = draft->node(d.canvas.chosen_node());
    const ImVec2 room = ImGui::GetContentRegionAvail();
    draw_canvas(d, *draft, {room.x, std::max(points(120), room.y - (chosen ? points(120) : 0))});
    if (chosen) draw_node(d, *chosen);
}

void FxWorkspace::draw_canvas(OpenFx& d, const fx::GraphDraft& draft, ImVec2 size) {
    const fx::Problems problems = d.problems();
    const NodeCanvas::Done done = d.canvas.draw("##fxcanvas", picture_of(draft, problems), size);
    if (!done.pulled.empty()) {
        const auto [node, input] = input_of(done.pulled);
        edit(d, {}, [&](fx::GraphDraft& g) { g.unlink(node, input); });
    }
    if (!done.moved.empty()) {
        std::string key = "move";
        for (const auto& [id, to] : done.moved) key += ":" + id;
        edit(d, key, [&](fx::GraphDraft& g) {
            for (const auto& [id, to] : done.moved) g.move(id, rounded(to.x), rounded(to.y));
        });
    }
    if (done.linked) {
        const std::string &from = draft.nodes[static_cast<std::size_t>(done.linked->from)].id, &to = draft.nodes[static_cast<std::size_t>(done.linked->to)].id;
        edit(d, {}, [&](fx::GraphDraft& g) { g.link(from, to, done.linked->input); });
    }
    if (done.remove) {
        const std::set<std::string> nodes = d.canvas.chosen();
        const std::string link = d.canvas.chosen_link();
        edit(d, {}, [&](fx::GraphDraft& g) {
            for (const std::string& id : nodes) g.remove(id);
            if (!link.empty()) g.unlink(input_of(link).first, input_of(link).second);
        });
        d.canvas.choose("");
    }
    if (const auto wrong = problems.find(done.under); !done.under.empty() && wrong != problems.end()) ImGui::SetTooltip("%s: %s", done.under.c_str(), wrong->second.c_str());
    if (done.menu) {
        d.menu_at = *done.menu;
        d.graph_node = done.under;
        ImGui::OpenPopup("##fxgraphmenu");
    }
    draw_graph_menu(d);
}

void FxWorkspace::draw_graph_menu(OpenFx& d) {
    if (!ImGui::BeginPopup("##fxgraphmenu")) return;
    if (!d.graph_node.empty()) {
        ImGui::TextDisabled("%s", d.graph_node.c_str());
        if (ImGui::MenuItem("Delete node")) {
            edit(d, {}, [&](fx::GraphDraft& g) { g.remove(d.graph_node); });
            if (d.canvas.chosen().contains(d.graph_node)) d.canvas.choose("");
        }
    } else {
        ImGui::TextDisabled("Add node");
        for (const Group& group : palette()) {
            if (!ImGui::BeginMenu(group.title)) continue;
            for (const Op op : group.ops) {
                if (!ImGui::MenuItem(fx::name_of(op))) continue;
                std::string made;
                if (edit(d, {}, [&](fx::GraphDraft& g) { made = g.add(op, rounded(d.menu_at.x), rounded(d.menu_at.y)); })) d.canvas.choose(made);
            }
            ImGui::EndMenu();
        }
    }
    ImGui::EndPopup();
}

// --- The node that is chosen ---

void FxWorkspace::draw_node(OpenFx& d, const fx::DraftNode& n) {
    ImGui::Separator();
    ImGui::PushID(("node_" + n.id).c_str());
    if (node_id_of_ != n.id) node_id_ = node_id_of_ = n.id;
    ImGui::SetNextItemWidth(points(140));
    ImGui::InputText("id", &node_id_);
    if (const std::string to = fx::trimmed(node_id_); ImGui::IsItemDeactivatedAfterEdit() && to != n.id) {
        if (edit(d, {}, [&](fx::GraphDraft& g) { g.rename(n.id, to); })) d.canvas.choose(to);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(120));
    if (ImGui::BeginCombo("op", fx::name_of(n.op))) {
        for (int i = 0; i < omfx::kOps; ++i) {
            const auto op = static_cast<Op>(i);
            if (!fx::is_intrinsic(op) && ImGui::Selectable(fx::name_of(op), op == n.op)) edit(d, {}, [&](fx::GraphDraft& g) { g.set_op(n.id, op); });
        }
        ImGui::EndCombo();
    }
    if (n.op == Op::read || n.op == Op::write) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(150));
        if (ImGui::BeginCombo("attribute", n.attribute.value_or("").c_str())) {
            for (const std::string& a : attributes_for(d, *d.graph_at())) {
                if (ImGui::Selectable(a.c_str(), a == n.attribute)) edit(d, {}, [&](fx::GraphDraft& g) { g.set_attribute(n.id, a); });
            }
            ImGui::EndCombo();
        }
    }
    if (n.op == Op::constant) {
        std::vector<float> v = n.values;
        bool vector = v.size() == 3;
        v.resize(vector ? 3 : 1);
        ImGui::SetNextItemWidth(points(240));
        const bool changed = vector ? ImGui::DragFloat3("value", v.data(), 0.01f) : ImGui::DragFloat("value", v.data(), 0.01f);
        ImGui::SameLine();
        if (ImGui::Checkbox("vector", &vector)) edit(d, {}, [&](fx::GraphDraft& g) { g.set_values(n.id, std::vector<float>(vector ? 3 : 1, v[0])); });
        else if (changed) edit(d, "values:" + n.id, [&](fx::GraphDraft& g) { g.set_values(n.id, v); });
    }
    if (n.op == Op::curve) draw_curve(d, n);
    ImGui::PopID();
}

void FxWorkspace::draw_curve(OpenFx& d, const fx::DraftNode& n) {
    std::vector<std::pair<float, float>> keys;
    for (std::size_t k = 0; k + 1 < n.values.size(); k += 2) keys.emplace_back(n.values[k], n.values[k + 1]);
    bool changed = false;
    for (std::size_t k = 0; k < keys.size(); ++k) {
        ImGui::PushID(static_cast<int>(k * 2));
        ImGui::SetNextItemWidth(points(180));
        if (float v[]{keys[k].first, keys[k].second}; ImGui::DragFloat2("t, value", v, 0.01f)) keys[k] = {v[0], v[1]}, changed = true;
        ImGui::SameLine();
        const bool gone = keys.size() > 1 && ImGui::SmallButton("x");
        ImGui::PopID();
        if (!gone) continue;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(k));
        changed = true;
        break;
    }
    if (ImGui::SmallButton("+ key")) {
        keys.emplace_back(keys.empty() ? 0.f : keys.back().first + 0.25f, keys.empty() ? 0.f : keys.back().second);
        changed = true;
    }
    if (!changed) return;
    std::ranges::stable_sort(keys, {}, &std::pair<float, float>::first);  // the engine wants them in order
    std::vector<float> values;
    for (const auto& [t, v] : keys) values.insert(values.end(), {t, v});
    edit(d, "values:" + n.id, [&](fx::GraphDraft& g) { g.set_values(n.id, values); });
}

}  // namespace mason::editor
