#include "app/graph_workspace.hpp"

#include "app/document_tabs.hpp"
#include "app/ui.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numeric>

namespace mason::editor {

namespace {

constexpr const char *kGraph = "Graph###graph.canvas", *kMachine = "State Machine###graph.machine", *kBlend = "Blend Space###graph.blend",
                     *kParameters = "Parameters###graph.parameters", *kInspector = "Inspector###graph.inspector", *kPreview = "Preview###graph.preview",
                     *kDebugger = "Debugger###graph.debugger", *kProblems = "Problems###graph.problems";
constexpr float kFov = 45;
constexpr double kStateWidth = 130, kStateHeight = 40;

struct NodeType {
    const char *id, *name;
    ImVec4 color;
};
constexpr NodeType kNodeTypes[] = {{"clip", "Clip", {0.25f, 0.45f, 0.7f, 1}},           {"blend1d", "Blend 1D", {0.45f, 0.35f, 0.65f, 1}},
                                   {"blend2d", "Blend 2D", {0.45f, 0.35f, 0.65f, 1}},   {"stateMachine", "State Machine", {0.6f, 0.4f, 0.2f, 1}},
                                   {"layer", "Layers", {0.2f, 0.5f, 0.4f, 1}},          {"slot", "Montage Slot", {0.6f, 0.3f, 0.35f, 1}}};

ImVec4 color_of(const std::string& type) {
    const auto it = std::ranges::find(kNodeTypes, type, &NodeType::id);
    return it == std::end(kNodeTypes) ? ImVec4{0.35f, 0.35f, 0.38f, 1} : it->color;
}

NodeCanvas::Picture picture_of(const GraphState& s, const GraphDebug& debug) {
    NodeCanvas::Picture p;
    const std::string root = s.root();
    const auto place = [&](const std::string& id) {
        const auto it = std::ranges::find(s.nodes, id, &GraphState::Node::id);
        return it == s.nodes.end() ? -1 : static_cast<int>(it - s.nodes.begin());
    };
    const auto live = [&](const std::string& id) {
        const GraphDebug::Node* n = debug.node(id);
        return n && n->active ? n->influence : 0.f;
    };
    for (const GraphState::Node& n : s.nodes) {
        NodeCanvas::Node node;
        node.id = n.id;
        node.title = n.id == root ? n.id + "  (output)" : n.id;
        if (n.type == "clip") node.note = n.title;
        node.x = n.x;
        node.y = n.y;
        node.color = color_of(n.type);
        node.live = live(n.id);
        node.wrong = n.errors > 0;
        node.outputs = {{}};
        for (std::size_t i = 0; i < n.inputs.size(); ++i) {
            node.inputs.push_back({n.inputs[i].label});
            if (const int child = place(n.inputs[i].child); child >= 0) {
                p.links.push_back({n.id + "|" + n.inputs[i].at, child, 0, static_cast<int>(p.nodes.size()), static_cast<int>(i), live(n.inputs[i].child), {}});
            }
        }
        if (n.grows()) node.inputs.push_back({"+ input", true});
        p.nodes.push_back(std::move(node));
    }
    return p;
}

NodeCanvas::Picture picture_of(const GraphState::Machine& m, const std::string& now) {
    NodeCanvas::Picture p;
    p.style = NodeCanvas::Style::arrows;
    const auto place = [&](const std::string& name) {
        const auto it = std::ranges::find(m.states, name, &GraphState::State::name);
        return it == m.states.end() ? -1 : static_cast<int>(it - m.states.begin());
    };
    for (const GraphState::State& k : m.states) {
        NodeCanvas::Node node;
        node.id = node.title = k.name;
        node.note = k.conduit ? "conduit" : k.node.empty() ? "nothing" : k.node;
        node.x = k.x - kStateWidth / 2;
        node.y = k.y - kStateHeight / 2;
        node.width = kStateWidth;
        node.height = kStateHeight;
        node.live = k.name == now ? 1.f : 0.f;
        node.marked = k.name == m.entry;
        node.wrong = !k.conduit && k.node.empty();
        node.round = k.conduit;
        p.nodes.push_back(std::move(node));
    }
    for (std::size_t i = 0; i < m.transitions.size(); ++i) {
        const GraphState::Transition& t = m.transitions[i];
        if (const int to = place(t.to); to >= 0) p.links.push_back({std::to_string(i), place(t.from), 0, to, 0, 0, t.label});
    }
    return p;
}

// A link's id, taken apart: the node it leads to, and which of its inputs.
std::pair<std::string, std::string> input_of(const std::string& link) {
    const std::size_t bar = link.rfind('|');
    return {link.substr(0, bar), link.substr(bar + 1)};
}

// The name of the only one, or how many.
std::string counted(const std::string& first, std::size_t n, const char* what) { return n == 1 ? first : std::format("{} {}", n, what); }

double thousandth(double v) { return std::round(v * 1000) / 1000 + 0.0; }

}  // namespace

OpenGraph::OpenGraph(const fs::path& file, const fs::path& project, const Contributions& known) : GraphDocument(file), preview(*this, project, known) {
    camera.set(4, 10, 200, kFov);
    const auto s = state();
    if (!s->machines.empty()) machine = s->machines.front().id;
}

void OpenGraph::choose_node(const std::string& id) {
    canvas.choose(id);
    show_machine(id);
}

void OpenGraph::show_machine(const std::string& id) {
    states.choose("");
    if (state()->machine(id) && std::exchange(machine, id) != id) states.frame();
}

// --- Files ---

void GraphWorkspace::create() { documents_.add(std::make_shared<OpenGraph>(fs::path(), session_.is_open() ? session_.root() : fs::path(), known_)); }

bool GraphWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    try {
        documents_.add(std::make_shared<OpenGraph>(file, session_.is_open() ? session_.root() : fs::path(), known_));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

GraphWorkspace::Chosen GraphWorkspace::later(const OpenGraph& g, std::function<void(OpenGraph&, const std::string&)> what) const {
    const auto& all = documents_.all();
    const auto it = std::ranges::find(all, &g, &std::shared_ptr<Document>::get);
    return [open = std::weak_ptr<Document>(it == all.end() ? nullptr : *it), what = std::move(what)](const fs::path& p) {
        if (const auto still = open.lock()) attempt(static_cast<OpenGraph&>(*still), [&] { what(static_cast<OpenGraph&>(*still), to_utf8(p)); });
    };
}

// --- Edits ---

bool GraphWorkspace::attempt(OpenGraph& g, const std::function<void()>& what) {
    g.error.clear();
    try {
        what();
        return true;
    } catch (const std::exception& e) {
        g.error = e.what();
        return false;
    }
}

bool GraphWorkspace::edit(OpenGraph& g, const std::string& label, const std::string& merge_key, Array operations) {
    return attempt(g, [&] { g.edit(label, merge_key, std::move(operations)); });
}

void GraphWorkspace::frame() {
    if (OpenGraph* g = active()) {
        g->canvas.frame();
        g->states.frame();
    }
}

void GraphWorkspace::arrange() {
    if (OpenGraph* g = active(); g && edit(*g, "Auto Layout", {}, {operation("layout", {{"onlyMissing", false}})})) frame();
}

void GraphWorkspace::toggle_play() {
    if (OpenGraph* g = active()) g->playing = !g->playing;
}

// --- Layout ---

void GraphWorkspace::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock, left_below = 0, right_below = 0;
    ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.22f, nullptr, &middle);
    ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.32f, nullptr, &middle);
    left = ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.45f, nullptr, &left_below);
    right = ImGui::DockBuilderSplitNode(right, ImGuiDir_Up, 0.5f, nullptr, &right_below);
    const ImGuiID below = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, 0.38f, nullptr, &middle);
    ImGui::DockBuilderDockWindow(kParameters, left);
    ImGui::DockBuilderDockWindow(kInspector, left_below);
    ImGui::DockBuilderDockWindow(kGraph, middle);
    Workspaces::dock_tabs(below, {kMachine, kBlend});
    ImGui::DockBuilderDockWindow(kPreview, right);
    Workspaces::dock_tabs(right_below, {kDebugger, kProblems});
    Workspaces::show_first(below, kMachine);
    Workspaces::show_first(right_below, kDebugger);
}

std::vector<std::string> GraphWorkspace::panels() const { return {kGraph, kMachine, kBlend, kParameters, kInspector, kPreview, kDebugger, kProblems}; }

std::vector<JavaPanel> GraphWorkspace::java_panels() const {
    return {{"Anim Graph", kGraph}, {"State Machine", kMachine}, {"Blend Space", kBlend}, {"Graph Parameters", kParameters},
            {"Graph Inspector", kInspector}, {"Graph Preview", kPreview}, {"Graph Debugger", kDebugger}, {"Graph Problems", kProblems}};
}

void GraphWorkspace::draw_toolbar() {
    draw_document_tabs(documents_, saving_);
    if (ImGui::Button("New")) create();
    help("Start an empty graph");
    OpenGraph* const g = active();
    ImGui::BeginDisabled(!g);
    ImGui::SameLine();
    if (ImGui::Button("Auto Layout")) arrange();
    help("Puts the nodes in columns, those that feed others to the left of them");
    ImGui::SameLine();
    if (ImGui::Button("Frame")) frame();
    help("Everything on the canvases into view");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("Grid", &grid_);
    help("The ground under the character, one line a block");
    if (g && !g->state()->valid) {
        ImGui::SameLine();
        ImGui::TextColored(tone(Tone::warning), "It has errors");
        help("It can be saved, and does not play. The Problems panel lists them");
    }
}

void GraphWorkspace::draw_panels(float seconds, bool shown) {
    OpenGraph* const g = active();
    if (!shown) return;
    if (g) {
        g->camera.mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
        g->camera.pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
        g->camera.update(seconds);
        g->preview.follow();
        if (g->playing) g->preview.step(seconds * g->speed);
        g->debug = g->preview.debug();
    }
    // The first time, ImGui shows the last one drawn of those in one place.
    const auto panel = [&](const char* name, void (GraphWorkspace::*draw)(OpenGraph&), ImGuiWindowFlags flags = 0) {
        if (ImGui::Begin(name, nullptr, flags) && g) {
            ImGui::PushID(g);
            (this->*draw)(*g);
            ImGui::PopID();
        }
        ImGui::End();
    };
    constexpr ImGuiWindowFlags canvas = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    panel(kProblems, &GraphWorkspace::draw_problems);
    panel(kDebugger, &GraphWorkspace::draw_debugger);
    panel(kPreview, &GraphWorkspace::draw_preview, canvas);
    panel(kBlend, &GraphWorkspace::draw_blend, canvas);
    panel(kMachine, &GraphWorkspace::draw_machine, canvas);
    panel(kParameters, &GraphWorkspace::draw_parameters);
    panel(kInspector, &GraphWorkspace::draw_inspector);
    if (ImGui::Begin(kGraph, nullptr, canvas)) {
        if (g) {
            ImGui::PushID(g);
            draw_graph(*g);
            ImGui::PopID();
        } else {
            hint("No graph is open. Start a new one, or open an animation graph file.");
        }
    }
    ImGui::End();
    if (g && !ImGui::IsAnyItemActive()) g->seal();  // whatever was dragged was let go
}

// --- The nodes ---

void GraphWorkspace::draw_graph(OpenGraph& g) {
    if (!g.error.empty()) {
        toned_text(Tone::error, g.error);
        if (ImGui::SmallButton("Dismiss")) g.error.clear();
    }
    const State s = g.state();
    const NodeCanvas::Picture picture = picture_of(*s, g.debug);
    const NodeCanvas::Done done = g.canvas.draw("##nodes", picture, ImGui::GetContentRegionAvail());
    if (done.chose) g.show_machine(g.canvas.chosen_node());
    if (!done.moved.empty()) {
        Array moves;
        for (const auto& [id, at] : done.moved) moves.push_back(operation("position", {{"node", id}, {"x", at.x}, {"y", at.y}}));
        edit(g, "Move " + counted(done.moved.front().first, done.moved.size(), "nodes"), "move", std::move(moves));
    }
    if (done.linked) {
        const std::string& child = s->nodes[static_cast<std::size_t>(done.linked->from)].id;
        const GraphState::Node& parent = s->nodes[static_cast<std::size_t>(done.linked->to)];
        const auto input = static_cast<std::size_t>(done.linked->input);
        const std::string at = input < parent.inputs.size() ? parent.inputs[input].at : "append";
        edit(g, "Link " + child, {}, {operation("link", {{"parent", parent.id}, {"child", child}, {"at", at}})});
    }
    if (done.opened == g.machine && !g.machine.empty()) ImGui::SetWindowFocus(kMachine);
    if (done.remove) {
        if (const std::string link = g.canvas.chosen_link(); !link.empty()) {
            const auto [parent, at] = input_of(link);
            // The next one is called so then.
            if (edit(g, "Unlink", {}, {operation("unlink", {{"parent", parent}, {"at", at}})})) g.canvas.choose("");
        } else {
            Array removals;
            for (const std::string& id : g.canvas.chosen()) removals.push_back(operation("node", {{"id", id}, {"remove", true}}));
            edit(g, "Delete " + counted(*g.canvas.chosen().begin(), g.canvas.chosen().size(), "nodes"), {}, std::move(removals));
        }
    }
    if (done.menu) {
        g.menu_at = *done.menu;
        ImGui::OpenPopup("##graph-menu");
    }
    draw_graph_menu(g, *s);
}

void GraphWorkspace::draw_graph_menu(OpenGraph& g, const GraphState& s) {
    if (!ImGui::BeginPopup("##graph-menu")) return;
    ImGui::SeparatorText("Add");
    for (const NodeType& t : kNodeTypes) {
        if (ImGui::MenuItem(t.name)) attempt(g, [&] { g.choose_node(g.add_node(t.id, g.menu_at.x, g.menu_at.y)); });
    }
    const std::string chosen = g.canvas.chosen_node();
    if (!chosen.empty() && chosen != s.root()) {
        ImGui::Separator();
        if (ImGui::MenuItem(std::format("Make {} the Output###output", chosen).c_str())) edit(g, "Output", {}, {operation("graph", {{"root", chosen}})});
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Auto Layout")) arrange();
    if (ImGui::MenuItem("Frame")) g.canvas.frame();
    ImGui::EndPopup();
}

// --- The states of a machine ---

void GraphWorkspace::draw_machine(OpenGraph& g) {
    const State s = g.state();
    const GraphState::Machine* m = s->machine(g.machine);
    if (!m && !s->machines.empty()) {
        m = &s->machines.front();
        g.states.choose("");
        g.states.frame();
    }
    g.machine = m ? m->id : "";
    if (!m) return hint("The graph has no state machine. Right-click in it to add one.");
    if (s->machines.size() > 1) {
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
        if (ImGui::BeginCombo("##machine", m->id.c_str())) {
            for (const GraphState::Machine& other : s->machines) {
                if (ImGui::Selectable(other.id.c_str(), other.id == m->id)) g.choose_node(other.id);
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::TextUnformatted(m->id.c_str());
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Shift and drag from state to state adds a transition");

    const GraphDebug::Node* const now = g.debug.node(m->id);
    const NodeCanvas::Done done = g.states.draw("##states", picture_of(*m, now && now->active ? now->state : ""), ImGui::GetContentRegionAvail());
    const auto of_machine = [&](const char* what, Object members) {
        return operation(what, Object{{"machine", m->id}}, std::move(members));
    };
    if (done.chose) g.canvas.choose("");  // so that the inspector shows the state
    if (!done.moved.empty()) {
        Array moves;
        for (const auto& [name, at] : done.moved) {
            moves.push_back(of_machine("position", {{"state", name}, {"x", at.x + kStateWidth / 2}, {"y", at.y + kStateHeight / 2}}));
        }
        edit(g, "Move " + counted(done.moved.front().first, done.moved.size(), "states"), "move", std::move(moves));
    }
    if (done.linked) {
        const std::string& from = m->states[static_cast<std::size_t>(done.linked->from)].name;
        const std::string& to = m->states[static_cast<std::size_t>(done.linked->to)].name;
        if (edit(g, "Add Transition", {}, {of_machine("transition", {{"from", from}, {"to", to}})})) {
            g.canvas.choose("");
            g.states.choose_link(std::to_string(m->transitions.size()));
        }
    }
    if (done.remove) {
        if (const std::string link = g.states.chosen_link(); !link.empty()) {
            if (edit(g, "Delete Transition", {}, {of_machine("transition", {{"index", std::stoi(link)}, {"remove", true}})})) g.states.choose("");
        } else {
            Array removals;
            for (const std::string& name : g.states.chosen()) removals.push_back(of_machine("state", {{"name", name}, {"remove", true}}));
            edit(g, "Delete " + counted(*g.states.chosen().begin(), g.states.chosen().size(), "states"), {}, std::move(removals));
        }
    }
    if (done.menu) {
        g.canvas.choose("");
        g.menu_at = *done.menu;
        ImGui::OpenPopup("##machine-menu");
    }
    draw_machine_menu(g, *m);
}

void GraphWorkspace::draw_machine_menu(OpenGraph& g, const GraphState::Machine& m) {
    if (!ImGui::BeginPopup("##machine-menu")) return;
    const auto add = [&](bool conduit) { attempt(g, [&] { g.states.choose(g.add_state(m.id, conduit, g.menu_at.x, g.menu_at.y)); }); };
    if (ImGui::MenuItem("Add State")) add(false);
    if (ImGui::MenuItem("Add Conduit")) add(true);
    help("A state without a pose of its own: its transitions are taken on at once");
    if (const std::string chosen = g.states.chosen_node(); !chosen.empty()) {
        ImGui::SeparatorText(chosen.c_str());
        if (ImGui::MenuItem("Make It the Entry", nullptr, false, chosen != m.entry)) {
            edit(g, "Entry", {}, {operation("state", {{"machine", m.id}, {"name", chosen}, {"entry", true}})});
        }
        if (ImGui::MenuItem("Add Transition from Any State")) {
            edit(g, "Add Transition", {}, {operation("transition", {{"machine", m.id}, {"from", "*"}, {"to", chosen}})});
        }
        if (ImGui::MenuItem("Travel There", nullptr, false, g.preview.running())) g.preview.travel(m.id, chosen);
        help("The preview takes the shortest way of transitions, whatever their conditions");
    }
    ImGui::EndPopup();
}

// --- A blend space ---

void GraphWorkspace::draw_blend(OpenGraph& g) {
    const State s = g.state();
    const std::string id = g.canvas.chosen_node();
    const Value& node = s->member("nodes", id);
    const std::string type = node["type"].as_string();
    const bool two = type == "blend2d";
    if (!two && type != "blend1d") return hint("Choose a blend space in the graph.");
    const Array* const samples = node["samples"].array();
    if (!samples || samples->empty()) return hint("It has no samples. Connect clips to its inputs in the graph.");
    const auto place = [&](const Value& v) { return two ? CanvasPoint{v["x"].as_number(0), v["y"].as_number(0)} : CanvasPoint{v["value"].as_number(0), 0}; };

    // What is to be seen: all of them. It stays while one is dragged.
    if (g.sample < 0) {
        const CanvasPoint first = place(samples->front());
        CanvasPoint low = first, high = first;
        for (const Value& v : *samples) {
            const CanvasPoint p = place(v);
            low = {std::min(low.x, p.x), std::min(low.y, p.y)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y)};
        }
        const double x = std::max(0.5, (high.x - low.x) * 0.15), y = std::max(0.5, (high.y - low.y) * 0.15);
        g.range = {low.x - x, low.y - y, high.x + x, high.y + y};
    }
    const float below = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    const ImVec2 size{std::max(room.x, 20.f), two ? std::max(room.y - below, 60.f) : std::clamp(room.y - below, 60.f, ImGui::GetFontSize() * 7)};
    ImGui::InvisibleButton("##space", size);
    const ImGuiIO& io = ImGui::GetIO();
    const auto [x0, y0, x1, y1] = g.range;
    const auto width = static_cast<double>(size.x), height = static_cast<double>(size.y);
    const auto on_screen = [&](CanvasPoint p) {
        return ImVec2{at.x + static_cast<float>((p.x - x0) / (x1 - x0) * width), at.y + static_cast<float>(two ? height - (p.y - y0) / (y1 - y0) * height : height / 2)};
    };
    const CanvasPoint mouse{x0 + static_cast<double>(io.MousePos.x - at.x) / width * (x1 - x0),
                            two ? y0 + (height - static_cast<double>(io.MousePos.y - at.y)) / height * (y1 - y0) : 0};

    // Its input: one parameter, or one for each direction.
    const std::string x_name = node["paramX"].as_string(node["param"].as_string()), y_name = node["paramY"].as_string();
    const auto input = [&]() -> CanvasPoint {
        const auto v = g.preview.value(x_name);
        return {static_cast<double>(v[0]), !two ? 0 : static_cast<double>(y_name.empty() ? v[1] : g.preview.value(y_name)[0])};
    };
    if (ImGui::IsItemActivated() && !io.KeyCtrl) {
        float nearest = 12;
        for (std::size_t i = 0; i < samples->size(); ++i) {
            const ImVec2 p = on_screen(place((*samples)[i]));
            if (const float away = std::hypot(io.MousePos.x - p.x, io.MousePos.y - p.y); away < nearest) {
                nearest = away;
                g.sample = static_cast<int>(i);
            }
        }
    }
    if (g.sample >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        Object to{{"node", id}, {"index", g.sample}};
        if (two) to.insert(to.end(), {{"x", thousandth(mouse.x)}, {"y", thousandth(mouse.y)}});
        else to.emplace_back("value", thousandth(mouse.x));
        edit(g, "Move Sample", "sample", {operation("sample", std::move(to))});
    }
    if (ImGui::IsItemActive() && g.sample < 0 && io.KeyCtrl && !x_name.empty()) {
        const auto x = static_cast<float>(mouse.x), y = static_cast<float>(mouse.y);
        if (y_name.empty()) g.preview.set(x_name, {x, y});
        else g.preview.set(x_name, {x, 0}), g.preview.set(y_name, {y, 0});
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g.sample = -1;

    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImVec2 end{at.x + size.x, at.y + size.y};
    draw->PushClipRect(at, end, true);
    draw->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_FrameBg, 0.6f), ImGui::GetStyle().FrameRounding);
    const ImVec2 zero = on_screen({0, 0});
    draw->AddLine({zero.x, at.y}, {zero.x, end.y}, ImGui::GetColorU32(ImGuiCol_Text, 0.15f));
    draw->AddLine({at.x, zero.y}, {end.x, zero.y}, ImGui::GetColorU32(ImGuiCol_Text, 0.15f));
    const GraphDebug::Node* const now = g.debug.node(id);
    // The engine has the samples of a line in their order.
    std::vector<std::size_t> order(samples->size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    if (!two) std::ranges::stable_sort(order, {}, [&](std::size_t i) { return place((*samples)[i]).x; });
    for (std::size_t k = 0; k < order.size(); ++k) {
        const Value& v = (*samples)[order[k]];
        const ImVec2 p = on_screen(place(v));
        const float weight = now && now->active && k < now->weights.size() ? now->weights[k] : 0;
        ImVec4 color = tone(Tone::success);
        color.w = 0.3f + 0.7f * weight;
        draw->AddCircleFilled(p, 6 + 8 * weight, ImGui::GetColorU32(color));
        draw->AddCircle(p, 6, ImGui::GetColorU32(ImGuiCol_Text), 0, static_cast<int>(order[k]) == g.sample ? 2.5f : 1.2f);
        // Neighbours on a line one above the other.
        const float up = two || k % 2 == 0 ? -ImGui::GetFontSize() - 6 : 8;
        draw->AddText({p.x + 8, p.y + up}, ImGui::GetColorU32(ImGuiCol_Text), std::format("{} {:.2f}", v["node"].as_string("nothing"), weight).c_str());
    }
    if (!x_name.empty()) {
        const ImVec2 p = on_screen(input());
        const ImU32 color = ImGui::GetColorU32(tone(Tone::warning));
        draw->AddLine({p.x - 9, p.y}, {p.x + 9, p.y}, color, 2);
        draw->AddLine({p.x, p.y - 9}, {p.x, p.y + 9}, color, 2);
    }
    draw->PopClipRect();
    if (ImGui::IsItemHovered()) {
        ImGui::TextDisabled("%s", two ? std::format("{:.2f}, {:.2f}", mouse.x, mouse.y).c_str() : std::format("{:.2f}", mouse.x).c_str());
    } else {
        ImGui::TextDisabled("Ctrl and drag moves the input");
    }
}

// --- On a character ---

void GraphWorkspace::draw_preview(OpenGraph& g) {
    const State s = g.state();
    if (ImGui::Button("Character...") && pick_character) pick_character(later(g, [](OpenGraph& o, const std::string& p) { o.set_character(p); }));
    help("A character file, or a model with bones or parts of the names its clips use");
    if (!s->character.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Clear")) attempt(g, [&] { g.set_character(""); });
    }
    if (ImGui::SameLine(); ImGui::Checkbox("Eyes", &g.first_person)) g.preview.set_first_person(g.first_person);
    help("As the character sees itself: its arms alone, with the layers that are for first person. A drag looks around, the wheel zooms");
    held_.draw_choice();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", s->character.empty() ? "" : to_utf8(from_utf8(s->character).filename()).c_str());
    if (!s->character.empty()) help(s->character);
    if (!g.preview.running()) toned_text(Tone::warning, g.preview.problem());
    else if (g.first_person && !g.eyes.problem().empty()) toned_text(Tone::warning, g.eyes.problem());
    if (g.preview.running()) held_.draw_problem();

    const std::shared_ptr<const CharacterDocument> c = g.preview.character();
    if (g.shown != c || (c && !g.gpu)) {
        g.gpu.reset();
        g.shown = c;
        if (c) g.gpu = std::make_unique<GpuModel>(c->model());
        if (c) g.camera.frame(c->model().low, c->model().high);
    }
    panel_.draw(g.camera, [&](int width, int height) {
        ViewOptions options;
        options.grid = grid_;
        Scene scenes[2];
        Scene& scene = scenes[0];
        std::size_t shown = 0;
        if (c) {
            ++shown;
            options.ground = c->model().low[1];
            scene.asset = &c->model();
            scene.model = g.gpu.get();
            scene.skin = g.preview.skin();
            const auto pose = [&](const float* base, auto& skin, auto& world) { return g.preview.pose_first_person(base, skin, world); };
            if (g.first_person && g.eyes.look(*c, g.preview.skin(), g.preview.world(), pose, static_cast<float>(width) / static_cast<float>(height))) {
                options.lens = &g.eyes.lens();
                scene.skin = g.eyes.skin();
            }
            if (scene.skin && held_.place(*c, scene.skin, scenes[shown])) ++shown;
        }
        panel_.viewport().render(width, height, g.camera, {scenes, shown}, options);
    }, nullptr, g.first_person ? &g.eyes : nullptr);
}

}  // namespace mason::editor
