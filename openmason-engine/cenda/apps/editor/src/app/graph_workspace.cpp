#include "app/graph_workspace.hpp"

#include "app/cards.hpp"
#include "app/document_tabs.hpp"
#include "app/ui.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace mason::editor {

namespace {

constexpr const char *kGraph = "Anim Graph###graph.canvas", *kMachine = "State Machine###graph.machine", *kBlend = "Blend Space###graph.blend",
                     *kParameters = "Graph Parameters###graph.parameters", *kInspector = "Graph Inspector###graph.inspector",
                     *kPreview = "Graph Preview###graph.preview", *kDebugger = "Graph Debugger###graph.debugger", *kProblems = "Graph Problems###graph.problems";
constexpr double kStateWidth = 130, kStateHeight = 40;

struct NodeType {
    const char* id;
    ImVec4 color;
};
constexpr NodeType kNodeTypes[] = {{"clip", {0.25f, 0.45f, 0.7f, 1}},          {"blend1d", {0.45f, 0.35f, 0.65f, 1}}, {"blend2d", {0.45f, 0.35f, 0.65f, 1}},
                                   {"stateMachine", {0.6f, 0.4f, 0.2f, 1}},    {"layer", {0.25f, 0.55f, 0.45f, 1}},   {"slot", {0.6f, 0.3f, 0.35f, 1}}};

ImVec4 color_of(const std::string& type) {
    const auto it = std::ranges::find(kNodeTypes, type, &NodeType::id);
    return it == std::end(kNodeTypes) ? ImVec4{0.35f, 0.35f, 0.38f, 1} : it->color;
}

ImU32 packed(float r, float g, float b, float a = 1) { return ImGui::GetColorU32(ImVec4{r, g, b, a}); }

NodeCanvas::Picture picture_of(const GraphState& s, const GraphDebug& debug) {
    NodeCanvas::Picture p;
    p.style.output_above = true;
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
        node.title = n.id == root ? n.id + "  [output]" : n.id;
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

// now: the state it is in, "" while it does not play.
NodeCanvas::Picture picture_of(const GraphState::Machine& m, const std::string& now) {
    NodeCanvas::Picture p;
    p.style.links = NodeCanvas::Style::Links::arrows;
    p.style.mouse_only = true;
    p.style.edge = {0.35f, 0.37f, 0.43f, 1};
    p.style.link = {0.75f, 0.77f, 0.82f, 0.9f};
    p.style.bold = 2.2f;
    p.style.link_width = 1.6f;
    p.style.margin = 30;
    const auto place = [&](const std::string& name) {
        const auto it = std::ranges::find(m.states, name, &GraphState::State::name);
        return it == m.states.end() ? -1 : static_cast<int>(it - m.states.begin());
    };
    CanvasPoint low{-200, -200}, high{200, 200};  // with some room around few states
    for (const GraphState::State& k : m.states) {
        NodeCanvas::Node node;
        node.id = node.title = k.name;
        node.note = k.conduit ? "(conduit)" : k.node;
        node.x = k.x - kStateWidth / 2;
        node.y = k.y - kStateHeight / 2;
        node.width = kStateWidth;
        node.height = kStateHeight;
        node.color = k.name == now ? ImVec4{0.22f, 0.45f, 0.28f, 1} : k.conduit ? ImVec4{0.2f, 0.2f, 0.26f, 1} : ImVec4{0.18f, 0.19f, 0.23f, 1};
        node.marked = k.name == m.entry;
        node.round = k.conduit;
        p.nodes.push_back(std::move(node));
        low = {std::min(low.x, k.x - kStateWidth), std::min(low.y, k.y - kStateHeight)};
        high = {std::max(high.x, k.x + kStateWidth), std::max(high.y, k.y + kStateHeight)};
    }
    p.whole = CanvasBox{low.x, low.y, high.x - low.x, high.y - low.y};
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

double tenth(double v) { return std::round(v * 10) / 10 + 0.0; }
double thousandth(double v) { return std::round(v * 1000) / 1000 + 0.0; }

// As the Java editor's preview begins, and as it brings a model into view.
constexpr float kFov = 45, kYaw = 210, kPitch = 0.15f * 180 / std::numbers::pi_v<float>, kMostPitch = 1.45f * 180 / std::numbers::pi_v<float>;
constexpr float kTurn = 0.01f * 180 / std::numbers::pi_v<float>;  // degrees a pixel

void bring_into_view(Camera& camera, const Vec3& low, const Vec3& high) {
    float across = 0;
    for (std::size_t c = 0; c < 3; ++c) across += (high[c] - low[c]) * (high[c] - low[c]);
    const float radius = std::max(0.2f, std::sqrt(across) / 2);
    camera.set(std::max(0.5f, radius / std::tan(kFov / 2 * std::numbers::pi_v<float> / 180) * 1.2f), camera.pitch(), camera.yaw(), kFov);
    camera.set_target({(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2});
}

}  // namespace

OpenGraph::OpenGraph(const fs::path& file, const fs::path& project, const Contributions& known) : GraphDocument(file), preview(*this, project, known) {
    camera.set(3.5f, kPitch, kYaw, kFov);
    camera.set_target({0, 0.9f, 0});
    const auto s = state();
    if (!s->machines.empty()) machine = s->machines.front().id;
}

void OpenGraph::choose_node(const std::string& id) {
    canvas.choose(id);
    show_machine(id);
}

void OpenGraph::show_machine(const std::string& id) {
    if (!state()->machine(id) || std::exchange(machine, id) == id) return;
    states.choose("");
    states.frame();
}

// --- Files ---

void GraphWorkspace::add(std::shared_ptr<OpenGraph> g) {
    if (const OpenGraph* before = active()) {
        g->first_person = before->first_person;
        g->preview.set_first_person(g->first_person);
        g->eyes.yaw = before->eyes.yaw;
        g->eyes.pitch = before->eyes.pitch;
        g->eyes.fov = before->eyes.fov;
        g->camera.set(g->camera.distance(), before->camera.pitch(), before->camera.yaw(), kFov);
    }
    documents_.add(std::move(g));
}

void GraphWorkspace::create() { add(std::make_shared<OpenGraph>(fs::path(), session_.is_open() ? session_.root() : fs::path(), known_)); }

bool GraphWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    try {
        add(std::make_shared<OpenGraph>(file, session_.is_open() ? session_.root() : fs::path(), known_));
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
    if (OpenGraph* g = active()) edit(*g, "layout", {}, {operation("layout", {{"onlyMissing", false}})});
    frame();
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
    OpenGraph* const g = active();
    DocumentHeader header(g, header_actions);
    if (header.button("New")) create();
    header.files();
    header.history();
    if (header.button("Auto Layout", {}, g)) arrange();
    header.reset_layout();
    if (!g) return header.about("No graph open");
    const State s = g->state();
    const std::string name = s->file["name"].as_string();
    header.about(header_text(*g, name.empty() ? g->title() : name) + (s->valid ? "" : "  [draft: has errors]"));
}

void GraphWorkspace::draw_panels(float seconds, bool shown) {
    OpenGraph* const g = active();
    if (!shown) return;
    const bool first = std::exchange(shown_in_, ImGui::GetFrameCount()) != ImGui::GetFrameCount() - 1;
    if (g) {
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
    panel(kBlend, &GraphWorkspace::draw_blend);
    panel(kMachine, &GraphWorkspace::draw_machine, canvas);
    panel(kParameters, &GraphWorkspace::draw_parameters);
    panel(kInspector, &GraphWorkspace::draw_inspector);
    if (ImGui::Begin(kGraph, nullptr, canvas)) {
        if (g) {
            ImGui::PushID(g);
            draw_message(*g);
            draw_graph(*g);
            ImGui::PopID();
        } else {
            ImGui::TextWrapped("No animation graph is open. New starts one; Open... reads an .omanimgraph.");
        }
    }
    ImGui::End();
    if (g && !ImGui::IsAnyItemActive()) g->seal();  // whatever was dragged was let go
    if (first) ImGui::SetWindowFocus(kGraph);
}

// --- The nodes ---

void GraphWorkspace::draw_graph(OpenGraph& g) {
    const State s = g.state();
    const NodeCanvas::Picture picture = picture_of(*s, g.debug);
    const NodeCanvas::Done done = g.canvas.draw("##graphCanvas", picture, ImGui::GetContentRegionAvail());
    if (done.chose) g.show_machine(g.canvas.chosen_node());
    if (!done.moved.empty()) {
        Array moves;
        for (const auto& [id, at] : done.moved) moves.push_back(operation("position", {{"node", id}, {"x", tenth(at.x)}, {"y", tenth(at.y)}}));
        const std::string what = "move " + counted(done.moved.front().first, done.moved.size(), "nodes");
        edit(g, what, what, std::move(moves));
    }
    if (done.linked) {
        const std::string& child = s->nodes[static_cast<std::size_t>(done.linked->from)].id;
        const GraphState::Node& parent = s->nodes[static_cast<std::size_t>(done.linked->to)];
        const auto input = static_cast<std::size_t>(done.linked->input);
        const std::string at = input < parent.inputs.size() ? parent.inputs[input].at : "append";
        edit(g, "link " + child, {}, {operation("link", {{"parent", parent.id}, {"child", child}, {"at", at}})});
    }
    if (done.remove) {
        if (const std::string link = g.canvas.chosen_link(); !link.empty()) {
            const auto [parent, at] = input_of(link);
            edit(g, "unlink", {}, {operation("unlink", {{"parent", parent}, {"at", at}})});
        } else {
            Array removals;
            for (const std::string& id : g.canvas.chosen()) removals.push_back(operation("node", {{"id", id}, {"remove", true}}));
            edit(g, "delete " + counted(*g.canvas.chosen().begin(), g.canvas.chosen().size(), "nodes"), {}, std::move(removals));
        }
        g.canvas.choose("");  // the next link has the name of the one that went
    }
    if (done.menu) {
        g.menu_at = *done.menu;
        ImGui::OpenPopup("##graphMenu");
    }
    draw_graph_menu(g);
}

void GraphWorkspace::draw_graph_menu(OpenGraph& g) {
    if (!ImGui::BeginPopup("##graphMenu")) return;
    ImGui::TextDisabled("Add node");
    for (const NodeType& t : kNodeTypes) {
        if (ImGui::MenuItem(t.id)) attempt(g, [&] { g.choose_node(g.add_node(t.id, tenth(g.menu_at.x), tenth(g.menu_at.y))); });
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Auto layout")) {
        edit(g, "layout", {}, {operation("layout", {{"onlyMissing", false}})});
        g.canvas.frame();
    }
    if (ImGui::MenuItem("Frame all")) g.canvas.frame();
    const std::string chosen = g.canvas.chosen_node();
    if (!chosen.empty() && ImGui::MenuItem(("Make output: " + chosen).c_str())) edit(g, "set output", {}, {operation("graph", {{"root", chosen}})});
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
    if (!m) return ImGui::TextDisabled("Double-click a state machine node (or select one) to edit its states.");
    const ImVec2 room = ImGui::GetContentRegionAvail();  // the line above the canvas is not counted: what is below it is cut, as in the Java editor
    ImGui::TextUnformatted(("Machine " + m->id + "   entry: " + m->entry).c_str());

    const GraphDebug::Node* const now = g.debug.node(m->id);
    const NodeCanvas::Done done = g.states.draw("##machineCanvas", picture_of(*m, now ? now->state : ""), {room.x, room.y - ImGui::GetFrameHeightWithSpacing()});
    const auto of_machine = [&](const char* what, Object members) {
        return operation(what, Object{{"machine", m->id}}, std::move(members));
    };
    if (!done.moved.empty()) {
        Array moves;
        for (const auto& [name, at] : done.moved) {
            moves.push_back(of_machine("position", {{"state", name}, {"x", tenth(at.x + kStateWidth / 2)}, {"y", tenth(at.y + kStateHeight / 2)}}));
        }
        const std::string what = "move " + counted(done.moved.front().first, done.moved.size(), "states");
        edit(g, what, m->id + "/" + what, std::move(moves));
    }
    if (done.linked) {
        const std::string& from = m->states[static_cast<std::size_t>(done.linked->from)].name;
        const std::string& to = m->states[static_cast<std::size_t>(done.linked->to)].name;
        edit(g, "add transition", {}, {of_machine("transition", {{"from", from}, {"to", to}})});
    }
    if (done.remove) {
        if (const std::string link = g.states.chosen_link(); !link.empty()) {
            edit(g, "delete transition", {}, {of_machine("transition", {{"index", std::stoi(link)}, {"remove", true}})});
        } else {
            Array removals;
            for (const std::string& name : g.states.chosen()) removals.push_back(of_machine("state", {{"name", name}, {"remove", true}}));
            edit(g, removals.size() == 1 ? "delete state" : std::format("delete {} states", removals.size()), {}, std::move(removals));
        }
        g.states.choose("");
    }
    if (done.menu) {
        g.menu_at = *done.menu;
        ImGui::OpenPopup("##machineMenu");
    }
    draw_machine_menu(g, *m);
    ImGui::TextDisabled("Drag states to move; Shift+drag from a state to another adds a transition; right-click to add.");
}

void GraphWorkspace::draw_machine_menu(OpenGraph& g, const GraphState::Machine& m) {
    if (!ImGui::BeginPopup("##machineMenu")) return;
    const auto add = [&](bool conduit) { return g.add_state(m.id, conduit, tenth(g.menu_at.x), tenth(g.menu_at.y)); };
    if (ImGui::MenuItem("Add state")) attempt(g, [&] { g.states.choose(add(false)); });
    if (ImGui::MenuItem("Add conduit")) attempt(g, [&] { add(true); });
    if (const std::string chosen = g.states.chosen_node(); !chosen.empty()) {
        if (ImGui::MenuItem(("Make entry: " + chosen).c_str())) edit(g, "set entry", {}, {operation("state", {{"machine", m.id}, {"name", chosen}, {"entry", true}})});
        if (ImGui::MenuItem(("Add transition from any state to " + chosen).c_str())) {
            edit(g, "add transition", {}, {operation("transition", {{"machine", m.id}, {"from", "*"}, {"to", chosen}})});
        }
        if (g.preview.running() && ImGui::MenuItem(("Travel preview to " + chosen).c_str())) g.preview.travel(m.id, chosen);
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
    if (!two && type != "blend1d") return ImGui::TextDisabled("Select a blend1d / blend2d node.");
    const Array* const samples = node["samples"].array();
    if (!samples || samples->empty()) return ImGui::TextDisabled("No samples: connect clips to the node's + input on the canvas.");
    const auto place = [&](const Value& v) { return two ? CanvasPoint{v["x"].as_number(0), v["y"].as_number(0)} : CanvasPoint{v["value"].as_number(0), 0}; };

    // What is to be seen: all of them. It stays while one is dragged (in the Java editor it goes along, and the sample runs away).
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
    const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    const ImVec2 size{std::max(room.x, 20.f), two ? std::max(points(120), room.y - points(60)) : points(70)};
    ImGui::InvisibleButton("##blendspace", size);
    const ImGuiIO& io = ImGui::GetIO();
    const auto [x0, y0, x1, y1] = g.range;
    const auto width = static_cast<double>(size.x), height = static_cast<double>(size.y);
    const auto on_screen = [&](CanvasPoint p) {
        return ImVec2{at.x + static_cast<float>((p.x - x0) / (x1 - x0) * width), at.y + static_cast<float>(two ? height - (p.y - y0) / (y1 - y0) * height : height / 2)};
    };
    const CanvasPoint mouse{x0 + static_cast<double>(io.MousePos.x - at.x) / width * (x1 - x0),
                            two ? y0 + (height - static_cast<double>(io.MousePos.y - at.y)) / height * (y1 - y0) : 0};
    if (ImGui::IsItemActivated() && !io.KeyCtrl) {
        float nearest = points(12);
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
        edit(g, "move sample", std::format("sample:{}:{}", id, g.sample), {operation("sample", std::move(to))});
    }
    // Its input: a parameter with one number, or with two.
    const std::string parameter = node["param"].as_string();
    if (ImGui::IsItemActive() && g.sample < 0 && io.KeyCtrl && !parameter.empty()) {
        g.preview.set(parameter, {static_cast<float>(mouse.x), static_cast<float>(mouse.y)});
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) g.sample = -1;

    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImVec2 end{at.x + size.x, at.y + size.y}, zero = on_screen({0, 0});
    draw->AddRectFilled(at, end, packed(0.09f, 0.1f, 0.12f), points(4));
    draw->AddLine({zero.x, at.y}, {zero.x, end.y}, packed(1, 1, 1, 0.1f));
    if (two) draw->AddLine({at.x, zero.y}, {end.x, zero.y}, packed(1, 1, 1, 0.1f));
    const GraphDebug::Node* const now = g.debug.node(id);
    for (std::size_t i = 0; i < samples->size(); ++i) {
        const Value& v = (*samples)[i];
        const ImVec2 p = on_screen(place(v));
        const float weight = now && i < now->weights.size() ? now->weights[i] : 0;
        draw->AddCircleFilled(p, points(6 + 8 * weight), packed(0.4f, 0.8f, 0.5f, 0.35f + 0.65f * weight));
        draw->AddCircle(p, points(6), packed(1, 1, 1, 0.9f));
        draw->AddText({p.x + points(8), p.y - points(16)}, packed(0.85f, 0.87f, 0.92f), std::format("{} {:.2f}", v["node"].as_string(), weight).c_str());
    }
    if (!parameter.empty()) {
        const GraphPreview::Number v = g.preview.given(parameter);
        const ImVec2 p = on_screen({static_cast<double>(v[0]), two ? static_cast<double>(v[1]) : 0});
        const float arm = points(8);
        draw->AddLine({p.x - arm, p.y}, {p.x + arm, p.y}, packed(0.95f, 0.8f, 0.35f), points(2));
        draw->AddLine({p.x, p.y - arm}, {p.x, p.y + arm}, packed(0.95f, 0.8f, 0.35f), points(2));
    }
    ImGui::TextDisabled("Drag a sample to move it; Ctrl+drag scrubs the input (%s).", parameter.c_str());
}

// --- On a character ---

void GraphWorkspace::draw_preview(OpenGraph& g) {
    draw_setup(g);
    if (!g.preview.running()) ImGui::TextColored({0.95f, 0.8f, 0.4f, 1}, "%s", g.preview.problem().c_str());
    draw_held();
    if (ImGui::Checkbox("Eyes", &g.first_person)) g.preview.set_first_person(g.first_person);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("First person from the character's eyes: the graph's first-person view layer, arms only");
    if (g.first_person) {
        const std::string problem = !g.preview.running() ? "no preview" : g.eyes.problem().empty() ? "" : "first person: " + g.eyes.problem();
        ImGui::SameLine();
        ImGui::TextDisabled("%s", (!problem.empty() ? "Eyes: " + problem
                                                    : std::format("LMB: look (yaw {:.0f}, pitch {:.0f})  wheel: FOV {:.0f}", g.eyes.yaw, g.eyes.pitch, g.eyes.fov)).c_str());
    }
    draw_character(g);
}

// The Java editor's "Held" list. Its own words, so it is not HeldView's.
void GraphWorkspace::draw_held() {
    if (!items_.any()) return;
    const auto& list = items_.list();
    const auto now = std::ranges::find(list, held_.holding(), &HeldItems::Listed::id);
    ImGui::SetNextItemWidth(points(170));
    if (ImGui::BeginCombo("Held##animgraph", held_.holding().empty() ? "(empty hands)" : now == list.end() ? held_.holding().c_str() : now->label.c_str())) {
        if (ImGui::Selectable("(empty hands)", held_.holding().empty())) held_.hold({});
        for (const HeldItems::Listed& i : list) {
            if (ImGui::Selectable((i.label + "##" + i.id).c_str(), i.id == held_.holding())) held_.hold(i.id);
        }
        ImGui::EndCombo();
    }
    if (!held_.holding().empty() && !held_.problem().empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("Held: %s", held_.problem().c_str());
    ImGui::SameLine();
}

void GraphWorkspace::draw_character(OpenGraph& g) {
    const std::shared_ptr<const CharacterDocument> c = g.preview.character();
    if (g.shown != c || (c && !g.gpu)) {
        g.gpu.reset();
        g.shown = c;
        if (c) g.gpu = std::make_unique<GpuModel>(c->model());
        if (c) bring_into_view(g.camera, c->model().low, c->model().high);
    }
    // At least this high, also when it is out of sight below many slots.
    const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    const ImVec2 size{std::max(room.x, 1.f), std::max(points(100), room.y)};
    ImGui::InvisibleButton("##graphPreview", size);
    const ImGuiIO& io = ImGui::GetIO();
    const bool turned = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, g.first_person ? 1.f : -1.f);
    const float wheel = ImGui::IsItemHovered() ? io.MouseWheel : 0;
    if (g.first_person) {
        if (turned) g.eyes.turn(io.MouseDelta.x, io.MouseDelta.y);
        if (wheel != 0) g.eyes.zoom(wheel);
    } else if (turned || wheel != 0) {
        const float x = turned ? io.MouseDelta.x : 0, y = turned ? io.MouseDelta.y : 0;
        g.camera.set(std::clamp(g.camera.distance() * std::pow(0.88f, wheel), 0.2f, 80.f), std::clamp(g.camera.pitch() + y * kTurn, -kMostPitch, kMostPitch),
                     g.camera.yaw() - x * kTurn, kFov);
    }

    // A viewport only knows its own scale when panels may leave the main window.
    const float own = ImGui::GetWindowViewport()->FramebufferScale.x, scale = own > 0 ? own : io.DisplayFramebufferScale.x;
    const int width = std::max(1, static_cast<int>(size.x * scale)), height = std::max(1, static_cast<int>(size.y * scale));
    ViewOptions options;
    options.preview = true;
    Scene scenes[2];
    Scene& scene = scenes[0];
    std::size_t shown = 0;
    if (c) options.ground = c->model().low[1];
    if (c && g.preview.running() && g.preview.skin()) {
        ++shown;
        scene.asset = &c->model();
        scene.model = g.gpu.get();
        scene.skin = g.preview.skin();
        const auto pose = [&](const float* base, auto& skin, auto& world) { return g.preview.pose_first_person(base, skin, world); };
        if (g.first_person && g.eyes.look(*c, g.preview.skin(), g.preview.world(), pose, static_cast<float>(width) / static_cast<float>(height))) {
            options.lens = &g.eyes.lens();
            scene.skin = g.eyes.skin();
        }
        if (held_.place(*c, scene.skin, scenes[shown])) ++shown;
    }
    panel_.viewport().render(width, height, g.camera, {scenes, shown}, options);
    // GL's rows go upwards.
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(panel_.viewport().texture()), at, {at.x + size.x, at.y + size.y}, {0, 1}, {1, 0});
}

}  // namespace mason::editor
