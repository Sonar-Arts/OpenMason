// The behaviour graphs of a UI document in their window, and its sprite sheets (OpenMason #210), worked with mouse and keys: every button, field and menu
// at least once, and what it does to the document. What an edit does to a graph is in editor_uidoc_graphs, the maths of the sheets in editor_uidoc_sprites.

namespace {

namespace gui = mason::editor::uiwork;
using mason::editor::uidoc::GraphSession;

// Both windows with the documents they work on, and hands.
class GraphRig {
public:
    GraphRig(const fs::path& folder, Window& window)
        : window_(window.handle()), ui_(window.handle(), {}), project([folder] { return folder; }), open(project, folder / "recovery"), shared(open, {}), graphs(shared), sprites(shared) {
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        shared.gpu = false;
        graphs.jump = [this](const std::string& element) { jumped = element; };
        shared.open_texture = [this](const fs::path& f) { return edited = f, std::string(); };
    }
    void frames(int n = 2) {
        for (int i = 0; i < n; ++i) {
            ui_.begin_frame();
            ImGui::GetIO().DeltaTime = 0.02f;
            shared.begin_frame();
            if (show_sprites) sprites.draw();
            else graphs.draw();
            const char* const title = show_sprites ? gui::SpritesPanel::kTitle : gui::GraphWindow::kId;
            ImGui::SetWindowPos(title, ImGui::GetMainViewport()->Pos);
            ImGui::SetWindowSize(title, ImGui::GetMainViewport()->Size);
            ui_.end_frame();
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }

    // --- Hands ---
    void move(ImVec2 to) {
        ImGui_ImplGlfw_CursorEnterCallback(window_, 1);
        ImGui_ImplGlfw_CursorPosCallback(window_, static_cast<double>(to.x), static_cast<double>(to.y));
        frames(1);
    }
    void button(int which, bool down) {
        ImGui::GetIO().AddMouseButtonEvent(which, down);
        frames(1);
    }
    void click(ImVec2 at, int which = 0) {
        move(at);
        frames(1);
        button(which, true);
        button(which, false);
        frames(20);  // longer than between the two clicks of one
    }
    void drag(ImVec2 from, ImVec2 to, int which = 0) {
        move(from);
        button(which, true);
        move({(from.x + to.x) / 2, (from.y + to.y) / 2});
        move(to);
        button(which, false);
        frames(20);
    }
    void wheel(float by) {
        ImGui::GetIO().AddMouseWheelEvent(0, by);
        frames(2);
    }
    void hold(ImGuiKey key, bool down) {
        ImGui::GetIO().AddKeyEvent(key, down);
        frames(1);
    }
    void key(ImGuiKey k, std::initializer_list<ImGuiKey> with = {}) {
        for (const ImGuiKey m : with) hold(m, true);
        hold(k, true), hold(k, false);
        for (const ImGuiKey m : with) hold(m, false);
        frames(1);
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }
    static ImGuiID below(ImGuiID at, std::initializer_list<const char*> labels) {
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        return at;
    }
    static ImGuiWindow* popup() { return GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr; }
    void press(ImGuiID item) {
        ImGui::ActivateItemByID(item);
        frames(3);
    }
    // In a window, or in a child of it by the beginning of its name.
    void press(const char* window, std::initializer_list<const char*> labels) { press(in(window, labels)); }
    ImGuiID in(const char* window, std::initializer_list<const char*> labels) const {
        const ImGuiWindow* const w = Session::window(window);
        CHECK(w);
        return w ? below(w->ID, labels) : 0;
    }
    void pick(const char* entry) {
        CHECK(popup());
        if (popup()) press(ImHashStr(entry, 0, popup()->ID));
    }
    void pick(ImGuiID list, const char* entry) {
        press(list);
        pick(entry);
    }
    void fill(ImGuiID item, const char* text) {
        ImGui::ActivateItemByID(item);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        frames(3);
        CHECK(GImGui->ActiveId != 0);
        key(ImGuiKey_A, {ImGuiMod_Ctrl});
        key(ImGuiKey_Delete);
        if (*text) type(text);
        key(ImGuiKey_Enter);
        frames(2);
    }
    void tab(const char* label) {
        const ImGuiTabBar* const bar = GImGui->TabBars.GetByKey(in("##graphSide", {"##graphSideTabs"}));
        CHECK(bar);
        if (bar == nullptr) return;
        press(below(bar->ID, {label}));
        frames(2);
    }

    gui::GraphState& state() { return *graphs.state(); }
    GraphSession& session() { return *state().session; }
    ImVec2 node(const char* id) { return graphs.canvas().place_of(state(), id); }
    ImVec2 pin(const char* id, bool output, const char* port) { return graphs.canvas().place_of_pin(state(), id, output, port); }
    ImVec2 place(double x, double y) { return graphs.canvas().on_screen(state().view(), {x, y}); }
    std::string label() { return session().undo_label(); }
    bool linked(std::string_view from, std::string_view to, std::string_view port) {
        return std::ranges::any_of(session().edges(state().body), [&](const auto& e) { return e.from_node == from && e.to_node == to && e.to_port == port; });
    }

private:
    GLFWwindow* window_;
    Ui ui_;

public:
    uidoc::ProjectContext project;
    uidoc::Documents open;
    uiwork::Shared shared;
    gui::GraphWindow graphs;
    gui::SpritesPanel sprites;
    bool show_sprites = false;
    fs::path edited;
    std::string jumped;
};

using Keys = mason::editor::uidoc::Keys;

}  // namespace

void uidoc_graphs(const AppPaths& paths, Window& window) {
    const fs::path folder = paths.data / "ui-graphs", file = folder / "UI/demo/ui/graph_pause.omui";
    CHECK(write_file(file, *read_file(fs::path(UI_DOCUMENTS) / "script/graph_pause.omui")));
    glfwSetWindowSize(window.handle(), 1700, 1000);
    GraphRig r(folder, window);
    CHECK(r.open.open(file).document);
    constexpr const char* bar = "UI Behavior Graph";

    // 1. It opens on the first graph, all of it in sight.
    r.graphs.open();
    r.frames(4);
    CHECK(r.graphs.state() && r.state().graph() == "pause" && !r.graphs.unsaved());
    r.press(bar, {"Frame all"});  // it was opened smaller
    const double fitted = r.state().view().zoom();
    for (const auto& n : r.session().nodes("")) {
        const ImVec2 at = r.node(n.id.c_str());
        CHECK(at.x > 0 && at.x < 1360 && at.y > 60 && at.y < 960);
    }

    // What is in a tab beside the canvas.
    const auto tabbed = [&](const char* tab, std::initializer_list<const char*> labels) { return GraphRig::below(r.in("##graphSide", {"##graphSideTabs", tab}), labels); };

    // 2. Moving and zooming.
    const ImVec2 quit = r.node("quit");
    r.move({quit.x, quit.y - 40});
    r.wheel(2);
    CHECK(std::abs(r.state().view().zoom() - fitted * 1.21) < 1e-6);
    r.press(bar, {"Frame all"});
    CHECK(std::abs(r.state().view().zoom() - fitted) < 1e-6);
    r.drag(r.place(560, 100), r.place(660, 100), 2);
    CHECK(std::abs(r.node("quit").x - quit.x - (r.place(100, 0).x - r.place(0, 0).x)) < 1);
    r.hold(ImGuiKey_Space, true);
    r.drag(r.place(660, 100), r.place(560, 100));
    r.hold(ImGuiKey_Space, false);
    CHECK(std::abs(r.node("quit").x - quit.x) < 1 && r.state().chosen.empty());

    // 3. Choosing: one, one more, an area, all; F looks at them.
    r.click(quit);
    CHECK(r.state().chosen == Keys{"quit"});
    r.hold(ImGuiMod_Ctrl, true);
    r.click(r.node("on_quit"));
    CHECK(r.state().chosen == (Keys{"quit", "on_quit"}));
    r.click(quit);
    r.hold(ImGuiMod_Ctrl, false);
    CHECK(r.state().chosen == Keys{"on_quit"});
    r.key(ImGuiKey_F);
    CHECK(std::abs(r.state().view().zoom() - 1.25) < 1e-6);
    r.press(bar, {"Frame all"});
    r.drag(r.place(-30, -30), r.place(500, 400));
    CHECK(r.state().chosen == (Keys{"fade_out", "on_quit", "on_resume", "quit"}));
    r.key(ImGuiKey_A, {ImGuiMod_Ctrl});
    CHECK(r.state().chosen.size() == r.session().nodes("").size() && !r.session().can_undo());
    r.click(r.place(700, 100));
    CHECK(r.state().chosen.empty());

    // 4. A drag moves whole units and is one step.
    r.drag(r.node("quit"), {r.node("quit").x + 60, r.node("quit").y + 30});
    const double moved = r.session().node("", "quit")->x;
    CHECK(moved > 281 && moved == std::floor(moved) && r.session().node("", "quit")->y > 0 && r.label() == "Move" && r.graphs.unsaved());
    r.key(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(r.session().node("", "quit")->x == 280 && !r.session().can_undo() && !r.graphs.unsaved());
    r.key(ImGuiKey_Y, {ImGuiMod_Ctrl});
    CHECK(r.session().node("", "quit")->x == moved);
    r.key(ImGuiKey_Z, {ImGuiMod_Ctrl});
    r.key(ImGuiKey_Z, {ImGuiMod_Ctrl, ImGuiMod_Shift});
    CHECK(r.session().node("", "quit")->x == moved);
    r.press(bar, {"Undo"});
    CHECK(r.session().node("", "quit")->x == 280);

    // 5. Links: taken away with Alt, made from either end, refused with a reason.
    r.hold(ImGuiMod_Alt, true);
    r.click(r.pin("quit", false, "exec"));
    r.hold(ImGuiMod_Alt, false);
    CHECK(!r.linked("on_quit", "quit", "exec") && r.label() == "Unlink");
    r.drag(r.pin("quit", false, "exec"), r.pin("on_quit", true, "then"));
    CHECK(r.linked("on_quit", "quit", "exec") && r.label() == "Link" && r.state().status.empty());
    r.drag(r.pin("on_quit", true, "then"), r.pin("why", false, "error"));
    CHECK(r.state().status == "exec pins only link to exec pins" && r.linked("on_quit", "quit", "exec"));
    r.drag(r.pin("on_quit", true, "then"), r.pin("quit", false, "exec"));
    CHECK(r.state().status.empty());
    r.hold(ImGuiMod_Alt, true);
    const ImVec2 a = r.pin("on_quit", true, "then"), b = r.pin("quit", false, "exec");
    r.click({(a.x + b.x) / 2, (a.y + b.y) / 2});
    r.hold(ImGuiMod_Alt, false);
    CHECK(!r.linked("on_quit", "quit", "exec"));
    r.press(bar, {"Undo"});

    // 6. A pin over nothing asks for a node that fits, and links it; the palette is worked with keys.
    r.drag(r.pin("on_quit", true, "then"), r.place(300, 170));
    CHECK(r.popup());
    r.type("log");
    r.key(ImGuiKey_Enter);
    CHECK(!r.popup() && r.linked("on_quit", "log", "exec") && r.state().chosen == Keys{"log"});
    r.drag(r.pin("log", false, "text"), r.place(100, 220));
    r.type("text");
    r.key(ImGuiKey_Escape);
    r.click(r.place(800, 160), 1);
    CHECK(r.popup());
    r.type("event");
    r.key(ImGuiKey_DownArrow);
    r.key(ImGuiKey_UpArrow);
    r.key(ImGuiKey_DownArrow);
    r.key(ImGuiKey_Enter);
    CHECK(r.label().starts_with("Add ") && r.state().chosen.size() == 1);
    const std::string added = r.state().only();
    CHECK(std::abs(r.session().node("", added)->x - 800) < 3);
    r.key(ImGuiKey_Backspace);
    CHECK(r.session().node("", added) == nullptr && r.label() == "Delete 1 node");
    // Neither the arrows nor Tab lead to the button for a comment: Enter adds the node, and only that. What is lit is what comes.
    CHECK(r.session().layout().comments.empty());
    const std::size_t nodes = r.session().nodes("").size();
    for (const std::initializer_list<ImGuiKey>& way : {std::initializer_list<ImGuiKey>{ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow}, {ImGuiKey_Tab}, {ImGuiKey_UpArrow}}) {
        r.click(r.place(800, 160), 1);
        r.type("event");
        const std::string found = r.session().ask().palette("", "event")[way.size() == 3 ? 3 : 0].title;
        for (const ImGuiKey k : way) r.key(k);
        r.key(ImGuiKey_Enter);
        CHECK(r.session().nodes("").size() == nodes + 1 && r.session().layout().comments.empty() && r.label() == "Add " + found);
        r.key(ImGuiKey_Z, {ImGuiMod_Ctrl});
    }
    for (int i = 0; i < 2; i++) r.key(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(r.session().layout().comments.empty() && r.session().node("", added) == nullptr && r.linked("on_quit", "log", "exec"));

    // 7. A comment: added by the palette, moved with what is in it, resized, written on, taken away.
    r.click(r.place(700, 60), 1);
    r.pick("Add comment here");
    CHECK(r.session().layout().comments.size() == 1 && r.session().layout().comments.front().text == "Comment");
    r.frames(2);
    const auto comment = [&]() -> const mason::ui::author::GraphComment& { return r.session().layout().comments.front(); };
    const double x = comment().x, y = comment().y;
    r.drag(r.place(x + 200, y + 12), r.place(x + 100, y + 12));
    CHECK(std::abs(comment().x - x + 100) < 3 && r.state().comment == comment().id && r.label() == "Move comment");
    r.drag({r.place(comment().x + comment().width, 0).x - 4, r.place(0, comment().y + comment().height).y - 4}, r.place(comment().x + 400, comment().y + 200));
    CHECK(std::abs(comment().width - 400) < 8 && std::abs(comment().height - 200) < 8);
    r.fill(tabbed("Inspector", {("##cmt-text-" + comment().id).c_str()}), "Leaving");
    r.fill(tabbed("Inspector", {("##cmt-color-" + comment().id).c_str()}), "red");
    CHECK(r.state().status == "'red' is not a #RRGGBB color" && comment().color.empty());
    r.fill(tabbed("Inspector", {("##cmt-color-" + comment().id).c_str()}), "#3060A0");
    CHECK(comment().text == "Leaving" && comment().color == "#3060A0");
    r.press(tabbed("Inspector", {"Delete comment"}));
    CHECK(r.session().layout().comments.empty() && r.state().comment.empty());
    r.press(bar, {"Undo"});
    r.click(r.place(comment().x + 200, comment().y + 12), 1);
    r.pick("Delete comment");
    CHECK(r.session().layout().comments.empty());

    // 8. The menu of a node.
    r.click(r.node("log"), 1);
    CHECK(r.state().chosen == Keys{"log"});
    r.pick("Copy");
    CHECK(std::string_view(ImGui::GetClipboardText()).contains("ui:log"));
    r.move(r.place(1000, 160));
    r.key(ImGuiKey_V, {ImGuiMod_Ctrl});
    CHECK(r.state().chosen == Keys{"log_2"} && std::abs(r.session().node("", "log_2")->x - 1000) < 3);
    r.key(ImGuiKey_C, {ImGuiMod_Ctrl});
    r.key(ImGuiKey_D, {ImGuiMod_Ctrl});
    const std::string second = r.state().only();
    CHECK(!second.empty() && second != "log_2" && r.session().node("", second)->x == r.session().node("", "log_2")->x + 40);
    r.click(r.node(second.c_str()), 1);
    r.pick("Duplicate");
    const std::string third = r.state().only();
    CHECK(third != second && r.session().node("", third)->x == r.session().node("", second)->x + 40);
    r.drag(r.place(960, 120), r.place(1300, 330));
    CHECK(r.state().chosen.size() == 3);
    r.click(r.node(third.c_str()), 1);
    r.pick("Group selection");
    CHECK(r.session().layout().groups.size() == 1 && r.session().layout().groups.front().nodes.size() == 3);
    r.click(r.place(700, 160));
    r.click(r.node(third.c_str()));
    CHECK(r.state().chosen.size() == 3);  // all of the group
    r.click(r.node(third.c_str()), 1);
    r.pick("Ungroup");
    CHECK(r.session().layout().groups.empty());
    r.click(r.node(third.c_str()), 1);
    r.pick("Delete");
    CHECK(r.session().node("", "log_2") == nullptr && r.session().node("", second) == nullptr && r.session().node("", third) == nullptr);
    r.click(r.node("busy"), 1);
    r.pick("Jump to element status");
    CHECK(r.jumped == "status");
    r.click(r.node("busy"), 1);
    r.pick("Toggle breakpoint");
    CHECK(r.state().status == "Breakpoints need the running preview (debug build)");

    // All as it was, but for a comment.
    r.click(r.node("log"));
    r.key(ImGuiKey_Delete);
    r.drag(r.pin("on_quit", true, "then"), r.pin("quit", false, "exec"));
    CHECK(r.session().diagnostics().empty());

    // 9. The inspector: one field of every kind.
    const auto field = [&](const char* node, const char* row, const char* label) { return GraphRig::below(tabbed("Inspector", {node, row}), {label}); };
    const auto prop = [&](const char* node, const char* name) { return mason::editor::fields::display(r.session().node("", node)->props.contains(name) ? mason::editor::fields::Maybe(r.session().node("", node)->props.at(name)) : mason::editor::fields::Maybe()); };
    r.click(r.node("red"));
    CHECK(prop("red", "wait") == "false");
    r.press(field("red", "wait", "##v"));
    CHECK(prop("red", "wait") == "true");
    r.pick(field("red", "target", "##opt"), "title");
    CHECK(prop("red", "target") == "title");
    r.fill(field("red", "in-duration", "##/red/in-duration"), "soon");
    CHECK(r.state().status == "'soon' is not a valid number");
    r.fill(field("red", "in-duration", "##/red/in-duration"), "0.5");
    CHECK(r.session().node("", "red")->inputs.at("duration") == mason::ui::Value(0.5));
    r.press(field("red", "in-duration", "clear"));
    CHECK(!r.session().node("", "red")->inputs.contains("duration"));
    r.press(tabbed("Inspector", {"Show title in preview"}));
    CHECK(r.jumped == "title");
    r.click(r.node("report"));
    r.fill(field("report", "template", "##/report/template"), "{audited} of {n}");
    CHECK(prop("report", "template") == "{audited} of {n}");
    r.state().choose_only("resync");
    r.state().frame_node = "resync";
    r.frames(3);
    CHECK(prop("resync", "action") == "stonebreak:network.resync");
    // Rows of names, and of names with types.
    const auto make = [&](const char* kind) {
        const std::string id = r.session().edit([&](GraphSession::Editor& e) { return e.add_node("", kind, {}, 2000, 0); });
        r.state().choose_only(id);
        r.frames(3);
        return id;
    };
    const std::string custom = make("ui:event.custom");
    const auto rows_of = [&](const std::string& node, mason::ui::PropKind kind) -> std::string {
        for (const auto& p : mason::ui::author::node_kind(r.session().node("", node)->kind)->props) {
            if (p.kind == kind) return std::string(p.name);
        }
        return "";
    };
    const std::string parameters = rows_of(custom, mason::ui::PropKind::kParams);
    CHECK(!parameters.empty());
    if (!parameters.empty()) {
        const ImGuiID list = tabbed("Inspector", {custom.c_str(), parameters.c_str()});
        r.press(GraphRig::below(list, {"+ parameter"}));
        r.press(GraphRig::below(list, {"+ parameter"}));
        const auto row = [&](int i, const std::string& label) { return ImHashStr(label.c_str(), 0, ImHashData(&i, sizeof i, list)); };
        r.fill(row(0, "##/" + custom + "/" + parameters + "#0"), "amount");
        r.pick(row(0, "##type"), "int");
        r.press(row(1, "x"));
        CHECK(r.session().node("", custom)->props.at(parameters) == mason::ui::Value(mason::ui::Array{mason::ui::Object{{"name", "amount"}, {"type", "int"}}}));
        r.press(GraphRig::below(list, {"clear"}));
        CHECK(prop(custom.c_str(), parameters.c_str()).empty());
    }
    r.key(ImGuiKey_Delete);
    CHECK(r.session().node("", custom) == nullptr);

    // 10. Variables and functions.
    r.tab("Data");
    r.fill(tabbed("Data", {"##newVar"}), "9lives");
    r.press(tabbed("Data", {"Add variable"}));
    CHECK(r.state().status == "Not a valid variable name (letters, digits and _, not starting with a digit)");
    r.fill(tabbed("Data", {"##newVar"}), "tint");
    r.pick(tabbed("Data", {"##newVarType"}), "color");
    r.press(tabbed("Data", {"Add variable"}));
    const auto variable = [&](const char* name) -> const mason::ui::Param* {
        const auto& all = r.session().graph().variables;
        const auto v = std::ranges::find(all, name, &mason::ui::Param::name);
        return v == all.end() ? nullptr : &*v;
    };
    CHECK(variable("tint") && variable("tint")->default_value == mason::ui::Value("#FFFFFF") && r.state().status.empty());
    r.fill(tabbed("Data", {"var-tint", "##var-def-tint"}), "blue");
    CHECK(r.state().status == "'blue' is not a valid color");
    r.pick(tabbed("Data", {"var-tint", "##vtype"}), "string");
    r.fill(tabbed("Data", {"var-tint", "##var-def-tint"}), "blue");
    CHECK(variable("tint")->default_value == mason::ui::Value("blue"));
    r.fill(tabbed("Data", {"var-resyncs", "##var-name-resyncs"}), "runs");
    CHECK(variable("runs") && prop("total", "variable") == "runs");
    r.press(tabbed("Data", {"var-tint", "x"}));
    CHECK(!variable("tint"));
    r.fill(tabbed("Data", {"##newFn"}), "twice");
    r.press(tabbed("Data", {"Add function"}));
    CHECK(r.session().has_body("twice"));
    r.press(tabbed("Data", {"##newFn"}));
    r.key(ImGuiKey_Escape);
    r.press(tabbed("Data", {"fn-twice", "###fn"}));
    const auto function = [&](const char* label) { return tabbed("Data", {"fn-twice", "###fn", label}); };
    r.press(function("+ input"));
    r.press(function("+ output"));
    r.press(function("+ output"));
    r.fill(GraphRig::below(function("Inputs0"), {"##sig-twiceInputs0"}), "x");
    r.pick(GraphRig::below(function("Outputs0"), {"##ptype"}), "string");
    r.press(GraphRig::below(function("Outputs1"), {"x"}));
    const auto& twice = *std::ranges::find(r.session().graph().functions, "twice", &mason::ui::author::GraphFunction::id);
    CHECK(twice.inputs.size() == 1 && twice.inputs[0].name == "x" && twice.inputs[0].type == "number" && twice.outputs.size() == 1 && twice.outputs[0].type == "string");
    r.press(function("Edit body"));
    CHECK(r.state().body == "twice" && r.node("entry").x > 0);
    r.fill(function("##fn-name-twice"), "double");
    CHECK(r.state().body == "double" && r.session().has_body("double"));
    r.press(tabbed("Data", {"fn-double", "Delete"}));  // closed: it has another name
    CHECK(r.state().body.empty() && !r.session().has_body("double"));
    // What is undone while its body is open leads back to the events.
    r.press(bar, {"Undo"});
    r.state().show_body("double");
    r.frames(2);
    while (r.session().has_body("double") || r.session().has_body("twice")) r.press(bar, {"Undo"});
    CHECK(r.state().body.empty());

    // 11. What is wrong, and the way there.
    r.session().edit([](GraphSession::Editor& e) { e.set_prop("", "busy", "target", mason::ui::Value("nobody")); });
    r.frames(2);
    r.tab("###problems");
    CHECK(r.session().diagnostics().size() == 1);
    constexpr int kFirst = 0;
    const auto& wrong = r.session().diagnostics().front();
    r.press(ImHashStr(("ERROR  busy\n   " + wrong.message).c_str(), 0, ImHashData(&kFirst, sizeof kFirst, tabbed("###problems", {}))));
    CHECK(r.state().chosen == Keys{"busy"} && std::abs(r.node("busy").x - 680) < 60);
    // Nothing is converted then, and the Lua says why.
    r.press(bar, {"Show Lua"});
    r.press(bar, {"Convert to script..."});
    CHECK(GraphRig::popup());
    r.fill(r.in(GraphRig::popup()->Name, {"Module id"}), "leaving");
    r.pick("Convert");
    CHECK(GraphRig::popup() && !r.session().document()->scripts.contains("leaving"));
    r.pick("Cancel");
    r.press(bar, {"Undo"});
    CHECK(r.session().diagnostics().empty());
    const ImGuiWindow* const lua = Session::window("##graphLua");
    CHECK(lua && lua->Scroll.y > 0);  // the lines of the chosen node are in sight
    r.press("##graphLua", {"Copy Lua"});
    CHECK(std::string_view(ImGui::GetClipboardText()).contains("source sha256"));
    r.press(bar, {"Convert to script..."});
    r.pick("Convert");
    CHECK(r.session().document()->scripts.contains("leaving") && r.state().status == "Converted to scripts/leaving.lua (save to keep it)");
    r.press(bar, {"Show Lua"});

    // 12. Saved as one step of the document; what others changed there meanwhile stays.
    uidoc::UiDocument& d = *r.shared.doc();
    const std::size_t steps = d.steps().undo_labels().size();
    CHECK(r.graphs.unsaved() && r.shared.run(uidoc::set_script("other", "return {}")));
    r.frames(2);
    CHECK(r.state().status.starts_with("Preview reloaded; the graph has unsaved edits"));
    r.press(bar, {"Save *"});
    CHECK(!r.graphs.unsaved() && r.state().status.empty() && d.steps().undo_labels().size() == steps + 2 && d.steps().undo_label() == "Edit behavior graphs");
    CHECK(d.archive().scripts.contains("other") && d.archive().scripts.contains("leaving"));
    // Both changed one module: nothing is written, and nothing lost.
    r.session().undo();
    CHECK(r.graphs.unsaved() && r.shared.run(uidoc::set_script("leaving", "return 1")));
    CHECK(r.graphs.apply().starts_with("Not saved: leaving changed both here") && r.graphs.unsaved());
    d.history().undo();
    CHECK(r.graphs.apply().empty() && !r.graphs.unsaved() && !d.archive().scripts.contains("leaving"));
    // Without edits of its own the window follows the document.
    r.shared.run({"Clear", [](uidoc::Edit& e) { e.doc.graphs["pause"].nodes.clear(), e.doc.graphs["pause"].edges.clear(); }});
    r.frames(2);
    CHECK(r.session().nodes("").empty() && !r.graphs.unsaved());
    d.history().undo();
    r.frames(2);
    CHECK(!r.session().nodes("").empty());

    // 13. Another graph, with the same history.
    r.press(bar, {"Graph"});
    r.pick("New graph...");
    CHECK(GraphRig::popup());
    r.fill(r.in(GraphRig::popup()->Name, {"##newGraph"}), "No Id");
    r.pick("Create");
    CHECK(GraphRig::popup());
    r.fill(r.in(GraphRig::popup()->Name, {"##newGraph"}), "intro");
    r.pick("Create");
    CHECK(!GraphRig::popup() && r.state().graph() == "intro" && r.session().nodes("").empty());
    r.pick(r.in(bar, {"Graph"}), "pause");
    CHECK(r.state().graph() == "pause");
    r.pick(r.in(bar, {"Body"}), "fn display_if");
    CHECK(r.state().body == "display_if" && r.node("pick").x > 0);
    r.pick(r.in(bar, {"Body"}), "Event Graph");
    r.press(bar, {"Arrange"});
    CHECK(r.label() == "Arrange" || !r.session().can_redo());
    while (r.session().can_undo()) r.press(bar, {"Undo"});
    CHECK(!r.session().document()->graphs.contains("intro"));

    // 14. The debugger, while the document runs.
    r.tab("Debug");
    r.shared.stage()->set_mode(uidoc::Stage::Mode::preview);
    uidoc::Screen* const screen = r.shared.screen();
    CHECK(screen && screen->has_debugger());
    const auto run = [&](int n) {
        for (int i = 0; i < n; i++) {
            screen->set_metrics({1280, 720, 1, 1});
            screen->frame(0.05);
            screen->layout(screen->metrics());
            r.frames(1);
        }
    };
    run(30);
    CHECK(r.state().debug.hits.contains("pause#opened") && !r.state().debug.trace.empty());
    r.click(r.node("busy"));
    r.key(ImGuiKey_F9);
    CHECK(r.state().has_breakpoint("busy"));
    const mason::ui::Rect button = r.shared.element("resync").rect();
    screen->pointer_move(button.x + 5, button.y + 5);
    screen->pointer_down(button.x + 5, button.y + 5);
    screen->pointer_up(button.x + 5, button.y + 5);
    run(3);
    CHECK(r.state().debug.paused.size() == 1 && r.state().debug.paused.front().node == "busy");
    const int token = static_cast<int>(r.state().debug.paused.front().token);
    const auto waiting = [&](const char* label) { return ImHashStr(label, 0, ImHashData(&token, sizeof token, tabbed("Debug", {}))); };
    r.state().chosen.clear();
    r.press(waiting("Show"));
    CHECK(r.state().chosen == Keys{"busy"});
    r.press(waiting("Continue"));
    run(3);
    CHECK(r.state().debug.paused.empty() && r.state().debug.hits.contains("pause#resync"));
    r.move(r.pin("worked", true, "true"));
    r.move(r.pin("resync", true, "ok"));  // its last value
    r.frames(3);
    r.press(tabbed("Debug", {"busy", "busy"}));
    r.press(tabbed("Debug", {"busy", "x"}));
    CHECK(!r.state().has_breakpoint("busy"));
    const int latest = static_cast<int>(r.state().debug.trace.size()) - 1;
    r.press(ImHashStr(r.state().debug.trace.back().c_str(), 0, ImHashData(&latest, sizeof latest, tabbed("Debug", {}))));
    CHECK(r.state().chosen.size() == 1 && r.state().debug.trace.back().ends_with(r.state().only()));
    r.press(tabbed("Debug", {"Clear history"}));
    r.frames(2);
    CHECK(r.state().debug.trace.empty());
    r.shared.stage()->set_mode(uidoc::Stage::Mode::design);
    r.frames(2);
    CHECK(r.state().running == nullptr);

    // 15. Looking at a document without graphs is no edit. Without a file it is the workspace that saves it.
    const uidoc::UiDocumentPtr fresh = r.open.create(uidoc::Template::menu_screen, "demo:ui/fresh", "Fresh");
    r.graphs.open();
    r.frames(3);
    CHECK(r.state().graph() == "behaviors" && !r.graphs.unsaved() && r.graphs.apply().empty() && fresh->archive().graphs.empty());
    CHECK(r.shared.run(uidoc::set_script("other", "return {}")));
    r.frames(2);
    CHECK(!r.graphs.unsaved() && r.state().status.empty());
    int asked = 0;
    r.graphs.save_document = [&] { asked++; };
    r.press(bar, {"Save"});
    CHECK(asked == 1 && !GraphRig::popup());
    r.open.close(fresh.get());
    r.frames(2);
    CHECK(r.graphs.state() == nullptr);
}

void uidoc_sprites(const AppPaths& paths, Window& window) {
    const fs::path folder = paths.data / "ui-sprites", texture = folder / "UI/demo/ui/panel.omt", sheet_file = folder / "UI/demo/ui/panel_sprites.sprites.json";
    glfwSetWindowSize(window.handle(), 1300, 1500);
    GraphRig r(folder, window);
    r.show_sprites = true;
    constexpr const char *panel = "Sprites", *list = "##spriteList", *props = "##spriteProps";
    r.frames(2);  // no document
    paint::TextureDocument made("panel", 32, 32);
    CHECK(write_file(texture, made.bytes()));

    // 1. A sheet for a texture of the document, in its file.
    r.open.create(uidoc::Template::menu_screen, "demo:ui/pause", "Pause");
    r.frames(3);
    CHECK(r.sprites.draft() == nullptr);
    r.press(panel, {"##sheet"});
    r.key(ImGuiKey_Escape);
    CHECK(r.shared.run(uidoc::add_image(r.project, {texture, "UI/demo/ui/panel.omt", mason::ui::DependencyKind::kTexture, "demo:ui/panel"})));
    r.press(panel, {"New Sheet..."});
    r.pick("demo:ui/panel");
    CHECK(fs::exists(sheet_file) && r.sprites.draft() && r.sprites.draft()->sheet().sprites.empty() && r.sprites.draft()->sheet().width == 32);
    const auto draft = [&]() -> uidoc::SheetDraft& { return *r.sprites.draft(); };
    const auto at = [&](double x, double y) { return r.sprites.canvas().on_screen(static_cast<float>(x), static_cast<float>(y)); };

    // 2. Regions on the canvas: drawn, chosen, moved, resized; the wheel and the right button move the picture.
    r.drag(at(2.5, 2.5), at(17.5, 13.5));
    CHECK(draft().selected() == "sprite" && draft().selected_sprite()->x == 2 && draft().selected_sprite()->w == 16 && draft().selected_sprite()->h == 12 && draft().dirty());
    r.drag(at(8.5, 8.5), at(10.5, 9.5));
    CHECK(draft().selected_sprite()->x == 4 && draft().selected_sprite()->y == 3);
    r.drag(at(20, 9), at(24, 9));
    CHECK(draft().selected_sprite()->w == 20);
    r.press(panel, {"Undo##sp"});
    CHECK(draft().selected_sprite()->w == 16);
    r.press(panel, {"Redo##sp"});
    CHECK(draft().selected_sprite()->w == 20);
    const float zoom = r.sprites.canvas().zoom();
    const ImVec2 middle = at(16, 16);
    r.move(middle);
    r.wheel(1);
    CHECK(r.sprites.canvas().zoom() == zoom * 1.25f && std::abs(at(16, 16).x - middle.x) < 0.01f);
    r.drag(middle, {middle.x + 30, middle.y + 10}, 1);
    CHECK(std::abs(at(16, 16).x - middle.x - 30) < 0.01f);
    r.click(at(10.5, 26.5));
    CHECK(draft().selected().empty() && draft().sheet().sprites.size() == 1);

    // 3. The list and its menu.
    r.press(list, {"+ Sprite"});
    CHECK(draft().selected() == "sprite_2" && draft().selected_sprite()->w == 16);
    r.press(list, {"sprite##itsprite"});
    CHECK(draft().selected() == "sprite");
    const auto row = [&](int i) {
        const ImGuiWindow* const w = Session::window(list);
        return ImVec2(w->Pos.x + 30, w->Pos.y + ImGui::GetStyle().WindowPadding.y + 52 + static_cast<float>(i) * ImGui::GetTextLineHeightWithSpacing());
    };
    r.click(row(0), 1);
    r.pick("Copy Reference");
    CHECK(std::string_view(ImGui::GetClipboardText()) == "demo:ui/panel_sprites#sprite");
    r.click(row(0), 1);
    r.pick("Rename");
    r.frames(2);
    r.key(ImGuiKey_A, {ImGuiMod_Ctrl});
    r.type("frame");
    r.key(ImGuiKey_Enter);
    CHECK(draft().sheet().sprite("frame") && draft().selected() == "frame");
    r.click(row(1), 1);
    r.pick("Rename");
    r.frames(2);
    r.key(ImGuiKey_A, {ImGuiMod_Ctrl});
    r.type("frame");
    r.key(ImGuiKey_Enter);
    CHECK(r.shared.doc()->message == "'frame' is not a free sprite name");
    r.click(row(1), 1);
    r.pick("Duplicate");
    CHECK(draft().sheet().sprites.size() == 3 && draft().selected() == "sprite");
    r.click(row(1), 1);
    r.pick("Delete");
    CHECK(draft().sheet().sprites.size() == 2 && draft().selected().empty());

    // 4. The fields of a sprite.
    r.press(list, {"frame##itframe"});
    const auto first = [](ImGuiID group, int i) { return ImHashStr("", 0, ImHashData(&i, sizeof i, group)); };
    const auto field = [&](const char* label, int i) { return first(r.in(props, {label}), i); };
    const auto s = [&]() -> const mason::ui::author::SheetSprite& { return *draft().selected_sprite(); };
    for (int i = 0; i < 4; i++) r.fill(field("##rect", i), std::array{"1", "2", "24", "20"}[static_cast<std::size_t>(i)]);
    CHECK(s().x == 1 && s().y == 2 && s().w == 24 && s().h == 20);
    r.fill(field("Logical size", 0), "48.3");
    CHECK(s().logical_width == 48.25);
    r.fill(field("Pivot", 1), "0.756");
    CHECK(s().pivot_y == 0.76);
    r.fill(field("##slice", 0), "6");
    r.fill(field("##slice", 3), "19");
    CHECK(s().slice.left == 6 && s().slice.bottom == 19);
    r.fill(field("##slice", 3), "5");
    r.pick(r.in(props, {"Edges"}), "tile");
    r.pick(r.in(props, {"Centre"}), "hidden");
    CHECK(s().edges == mason::ui::SheetFill::kTile && s().center == mason::ui::SheetFill::kHidden);
    r.pick(r.in(props, {"Fill"}), "nine-slice");
    r.pick(r.in(props, {"Sampling"}), "linear");
    r.press(props, {"##tintOn"});
    CHECK(s().scale == mason::ui::SheetScale::kNineSlice && s().sampling == mason::ui::SheetSampling::kLinear && s().tint == "#FFFFFF");
    r.fill(ImHashStr("##X", 0, r.in(props, {"Tint"})), "128");
    CHECK(s().tint == "#80FFFF");
    r.fill(r.in(props, {"Opacity"}), "0.5");
    CHECK(s().opacity == 0.5);
    r.pick(r.in(props, {"Fill"}), "(auto)");
    r.press(props, {"##tintOn"});
    CHECK(!s().scale && !s().tint);

    // 5. Frames, and the preview that plays them.
    r.press(props, {"+ Frame"});
    r.press(props, {"+ Frame"});
    CHECK(s().frames.size() == 2 && s().frames[0].x == 1 && s().frames[1].x == 1 && s().frames[1].duration == 0.1);  // no room to the right
    const auto frame = [&](int i, const char* label) { return ImHashStr(label, 0, ImHashData(&i, sizeof i, r.in(props, {}))); };
    r.fill(first(frame(1, "##xy"), 0), "8");
    r.fill(frame(1, "##d"), "0.25");
    CHECK(s().frames[1].x == 8 && s().frames[1].duration == 0.25);
    r.press(frame(1, "^"));
    CHECK(s().frames[0].x == 8);
    r.press(frame(1, "x"));
    CHECK(s().frames.size() == 1);
    r.press(props, {"+ Frame"});
    r.pick(r.in(props, {"Loop"}), "ping-pong");
    CHECK(s().loop == mason::ui::Loop::kPingPong);
    r.press(props, {"Play"});
    r.fill(field("Size", 0), "100");
    r.fill(r.in(props, {"Scale"}), "3");

    // 6. A skin.
    r.press(list, {"+ Skin"});
    CHECK(draft().selected_skin() && draft().selected_skin()->normal == "frame");
    r.pick(r.in(props, {"hover"}), "sprite_2");
    CHECK(draft().selected_skin()->hover == "sprite_2");
    r.pick(r.in(props, {"normal"}), "sprite_2");
    r.pick(r.in(props, {"hover"}), "(normal)");
    CHECK(!draft().selected_skin()->hover && draft().selected_skin()->normal == "sprite_2");

    // 7. Another sheet waits for what is not applied; Apply is one step and writes the file; undoing it writes it back.
    const std::string before = *read_file(sheet_file);
    r.shared.edit_sheet = "demo:ui/other";
    r.frames(5);
    CHECK(r.shared.doc()->message.contains("has unapplied edits") && draft().id() == "demo:ui/panel_sprites");
    const std::size_t steps = r.shared.doc()->steps().undo_labels().size();
    r.press(panel, {"Apply"});
    CHECK(!draft().dirty() && draft().can_undo() && *read_file(sheet_file) != before && r.shared.doc()->steps().undo_labels().size() == steps + 1);
    r.press(list, {"+ Sprite"});
    CHECK(draft().dirty());
    r.press(panel, {"Revert"});
    r.frames(2);
    CHECK(r.sprites.draft() && !draft().dirty() && draft().sheet().sprites.size() == 2 && draft().sheet().skins.size() == 1);
    r.shared.edit_sheet = "demo:ui/panel_sprites#skin";
    r.frames(5);
    CHECK(draft().selected() == "skin");
    r.press(panel, {"Edit Texture"});
    CHECK(r.edited == texture);

    // 8. The texture has another size now: the sheet says so, and takes it over.
    paint::TextureDocument smaller("panel", 16, 32);
    CHECK(write_file(texture, smaller.bytes()));
    r.shared.texture_saved(texture);
    r.frames(3);
    CHECK(draft().check(16, 32).findings.list.size() >= 2);
    r.press(panel, {"Use 16x32"});
    CHECK(draft().sheet().width == 16 && draft().dirty());

    // 9. A draft waits for its document.
    const uidoc::UiDocumentPtr first_one = r.open.active();
    r.open.create(uidoc::Template::blank_screen, "demo:ui/other", "Other");
    r.frames(3);
    CHECK(r.sprites.draft() == nullptr);
    r.open.activate(first_one.get());
    r.frames(3);
    CHECK(r.sprites.draft() && draft().dirty() && draft().sheet().width == 16);
    first_one->history().undo();  // Apply
    r.press(panel, {"Revert"});
    r.frames(2);
    CHECK(*read_file(sheet_file) == before && draft().sheet().sprites.empty());
    first_one->history().undo();  // the sheet itself
    r.frames(3);
    CHECK(r.sprites.draft() == nullptr);
}
