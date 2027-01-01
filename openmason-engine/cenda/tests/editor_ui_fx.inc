// The Particles workspace (OpenMason #209), worked through its windows, mouse and keys. What the edits do to a document and how it plays
// is compared with the Java editor in editor_fx_test.cpp; here is what the windows do: every button, field and list at least once.

namespace {

// Hands for one open FX: its widgets by their labels, below the panel's own ID.
class FxHands {
public:
    FxHands(Session& s, FxWorkspace& w) : s_(s), w_(w) {}

    OpenFx& fx() const { return *w_.active(); }
    static ImGuiID below(ImGuiID at, std::initializer_list<const char*> labels) {
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        return at;
    }
    ImGuiID in(const char* panel, std::initializer_list<const char*> labels) const {
        const ImGuiWindow* const p = Session::window(panel);
        CHECK(p);
        const void* const own = &fx();
        return p ? below(ImHashData(&own, sizeof own, p->ID), labels) : 0;
    }
    // Of a module in a stage's stack.
    ImGuiID module(const char* stage, int index, std::initializer_list<const char*> labels) const {
        return below(ImHashData(&index, sizeof index, in(FxWorkspace::kStack, {stage})), labels);
    }
    void press(ImGuiID item) {
        ImGui::ActivateItemByID(item);
        s_.frames(3);
    }
    void press(const char* panel, std::initializer_list<const char*> labels) {
        show(panel);
        press(in(panel, labels));
    }
    void show(const char* panel) {
        ImGui::SetWindowFocus(panel);
        s_.frames(2);
    }
    // Types into a field, also one that is dragged else.
    void fill(ImGuiID item, const char* text) {
        ImGui::ActivateItemByID(item);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        s_.frames(2);
        s_.key(ImGuiKey_A, true);
        s_.type(text);
        s_.key(ImGuiKey_Enter);
    }
    void fill(const char* panel, std::initializer_list<const char*> labels, const char* text) {
        show(panel);
        fill(in(panel, labels), text);
    }
    // One of the first field of three or four.
    static ImGuiID first(ImGuiID group) {
        constexpr int zero = 0;
        return ImHashStr("", 0, ImHashData(&zero, sizeof zero, group));
    }
    static ImGuiID red(ImGuiID color) { return ImHashStr("##X", 0, color); }
    void pick(ImGuiID list, const char* entry) {
        press(list);
        const ImGuiWindow* const popup = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr;
        CHECK(popup);
        press(popup ? ImHashStr(entry, 0, popup->ID) : 0);
        CHECK(GImGui->OpenPopupStack.Size == 0);
    }
    // Of a list whose entries have their number before them.
    void pick(ImGuiID list, int index, const char* entry) {
        press(list);
        const ImGuiWindow* const popup = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr;
        CHECK(popup);
        press(popup ? ImHashStr(entry, 0, ImHashData(&index, sizeof index, popup->ID)) : 0);
    }

private:
    Session& s_;
    FxWorkspace& w_;
};

}  // namespace

void particles(const AppPaths& paths, Window& window) {
    namespace omfx = fx::omfx;
    using omfx::Stage;
    const AppPaths local{paths.config / "particles", paths.data / "particles"};
    const fs::path root = local.projects() / "Sparks", fixtures = fs::path(MASON_EDITOR_FIXTURES) / "fx";
    for (const char* file : {"library.omfx", "dot.png", "puff.omt", "broken.omfx"}) CHECK(write_file(root / file, *read_file(fixtures / file)));
    // Tall, so that no field of the long panels is out of sight: what is, cannot be pressed.
    int width = 0, height = 0;
    glfwGetWindowSize(window.handle(), &width, &height);
    glfwSetWindowSize(window.handle(), 1700, 4400);
    Session s(local, window);
    ProjectSession made;
    std::string error;
    CHECK(made.save_as(root / "Sparks.omp", "Sparks", &error) && s.editor.open_project(root / "Sparks.omp"));
    FxWorkspace& w = s.editor.particles();
    FxHands h(s, w);
    constexpr const char *system = FxWorkspace::kSystem, *stack = FxWorkspace::kStack, *parameters = FxWorkspace::kParameters, *sprites = FxWorkspace::kSprites,
                         *graph = FxWorkspace::kGraph, *preview = FxWorkspace::kPreview;

    // 1. From the Tools menu it comes with the campfire, which plays; nothing of it is unsaved.
    s.run("particles.open");
    s.frames(3);
    CHECK(s.editor.workspaces().active() == FxWorkspace::kId && w.active() && w.active()->id() == "campfire" && !w.active()->unsaved());
    check_docked(s, *s.editor.workspaces().registry().find(FxWorkspace::kId));
    CHECK(ImGui::FindWindowByName(parameters)->DockNode->VisibleWindow == ImGui::FindWindowByName(parameters));
    s.frames(30, 0.1f);
    CHECK(h.fx().player.time() > 2 && h.fx().player.info().live > 10 && h.fx().picture && h.fx().picture->stats().drawn > 0 && h.fx().error.empty());
    CHECK(h.fx().frame_in <= 0 && std::abs(h.fx().picture->look.distance - 5) > 0.01f);  // it was brought into view

    // 2. The row below the picture, and the mouse on it.
    h.press(preview, {"Pause"});
    const double stopped = h.fx().player.time();
    s.frames(3, 0.1f);
    CHECK(!h.fx().player.playing && h.fx().player.time() == stopped);
    h.press(preview, {"Restart"});
    CHECK(h.fx().player.time() == 0 && h.fx().player.info().live == 0);
    h.press(preview, {"Play"});
    h.press(preview, {"Loop"});
    h.press(preview, {"Soft"});
    h.press(preview, {"Floor"});
    CHECK(h.fx().player.playing && !h.fx().player.loop && !h.fx().picture->soft && !h.fx().player.floor());
    for (const char* again : {"Loop", "Soft", "Floor", "Reload images"}) h.press(preview, {again});
    h.fill(preview, {"speed"}, "2");
    h.fill(preview, {"wind"}, "-1.5");
    CHECK(h.fx().player.speed == 2 && h.fx().player.wind == -1.5f && h.fx().player.loop && h.fx().player.floor());
    s.frames(10, 0.1f);
    const FxView::Look before = h.fx().picture->look;
    const ImVec2 middle = ImGui::FindWindowByName(preview)->Rect().GetCenter();
    s.move({middle.x, middle.y - 40});
    s.button(0, true);
    s.move({middle.x + 30, middle.y - 30});
    s.button(0, false);
    CHECK(std::abs(h.fx().picture->look.yaw - (before.yaw - 0.3f)) < 1e-4f && std::abs(h.fx().picture->look.pitch - (before.pitch + 0.1f)) < 1e-4f);
    ImGui::GetIO().AddMouseWheelEvent(0, 1);
    s.frames(2);
    CHECK(h.fx().picture->look.distance < before.distance);
    h.fx().picture->look.target = {50, 50, 50};
    h.press(preview, {"Frame"});
    CHECK(h.fx().picture->look.target[0] < 10);

    // 3. The system: emitters come, go, move and get other names; muting is no edit.
    h.press(system, {"##emitters", "em_embers", "##on"});
    h.press(system, {"##emitters", "em_smoke", "##solo"});
    CHECK(h.fx().silent("fire") && h.fx().silent("embers") && !h.fx().silent("smoke") && !h.fx().unsaved());
    h.press(system, {"##emitters", "em_embers", "##on"});
    h.press(system, {"##emitters", "em_smoke", "##solo"});
    CHECK(h.fx().muted.empty() && h.fx().soloed.empty());
    h.pick(h.in(system, {"##addEmitter"}), "sparks");
    CHECK(h.fx().chosen == "sparks" && h.fx().system().emitters.size() == 4 && h.fx().unsaved());
    h.press(system, {"Duplicate"});
    CHECK(h.fx().chosen == "sparks-2" && h.fx().effect("sparks-2"));
    h.press(system, {"##emUp"});
    CHECK(h.fx().system().emitters[3].name == "sparks-2");
    h.press(system, {"##emDown"});
    CHECK(h.fx().system().emitters[4].name == "sparks-2");
    h.press(system, {"Remove"});
    CHECK(h.fx().system().emitters.size() == 4 && !h.fx().effect("sparks-2") && h.fx().chosen == "fire");
    h.press(system, {"Remove"});  // the tint of the fire goes along
    CHECK(h.fx().note.contains("Removed 'fire' and 1 "));
    h.press(system, {"ok##note"});
    CHECK(h.fx().note.empty());
    s.key(ImGuiKey_Z, true);
    CHECK(h.fx().emitter("fire"));
    s.key(ImGuiKey_Y, true);
    CHECK(!h.fx().emitter("fire"));
    s.key(ImGuiKey_Z, true);
    h.press(system, {"##emitters", "em_fire", "fire"});
    CHECK(h.fx().chosen == "fire");
    // Another name, by two clicks on it.
    const ImGuiTable* const table = ImGui::TableFindByID(h.in(system, {"##emitters"}));
    CHECK(table);
    if (table) {
        s.double_click({table->Columns[2].WorkMinX + 12, table->OuterRect.Min.y + 59});
        const std::string was = h.fx().chosen;
        s.frames(2);
        s.key(ImGuiKey_A, true);
        s.type("blaze");
        s.key(ImGuiKey_Enter);
        CHECK(!h.fx().emitter(was) && h.fx().emitter("blaze") && h.fx().chosen == "blaze");
    }
    h.press(system, {"Remove"}), h.press(system, {"Remove"}), h.press(system, {"Remove"}), h.press(system, {"Remove"});
    CHECK(h.fx().system().emitters.size() == 1 && h.fx().error == "a system needs at least one emitter");
    h.press(system, {"ok##err"});
    CHECK(h.fx().error.empty());
    while (h.fx().history().undo()) {}
    s.frames(2);
    CHECK(!h.fx().unsaved() && h.fx().system().emitters.size() == 3);

    // 4. The stack: the emitter's own fields, then those of its effect, one step each.
    h.press(system, {"##emitters", "em_fire", "fire"});
    const auto emitter = [&]() -> const omfx::Emitter& { return *h.fx().emitter("fire"); };
    const auto effect = [&]() -> const omfx::Effect& { return *h.fx().effect("fire"); };
    h.press(stack, {"runs until stopped"});
    for (const auto& [field, value] : std::initializer_list<std::pair<const char*, const char*>>{{"delay (s)", "0.5"}, {"duration (s)", "2"}, {"loops (0 = forever)", "3"},
             {"interval (s)", "0.25"}, {"burst per cycle", "7"}, {"rate scale", "1.5"}, {"size scale", "2"}, {"speed scale", "0.5"}}) h.fill(stack, {field}, value);
    h.fill(h.first(h.in(stack, {"offset"})), "0.75");
    h.press(stack, {"override launch direction"});
    h.fill(h.first(h.in(stack, {"direction"})), "-1");
    const omfx::Emitter& e = emitter();
    CHECK(e.delay == 0.5f && e.duration == 2 && e.loops == 3 && e.interval == 0.25f && e.burst == 7 && e.rate_scale == 1.5f && e.size_scale == 2 && e.speed_scale == 0.5f);
    CHECK(e.offset[0] == 0.75f && e.direction && (*e.direction)[0] == -1);
    h.fill(h.red(h.in(stack, {"tint"})), "128");
    CHECK(emitter().tint == 0x80FFFFFF);
    h.fill(h.module("emitter_update", 0, {"##mod", "rate (/s)"}), "20");
    const auto spawn = [&](const char* label) { return h.module("particle_spawn", 0, {"##mod", label}); };
    h.fill(h.first(spawn("lifetime (s)")), "2");  // takes the longest along
    CHECK(effect().rate == 20 && effect().lifetime.min == 2 && effect().lifetime.max == 2);
    h.pick(spawn("shape"), 2, "box");
    CHECK(effect().shape == omfx::Shape::box && effect().half[1] == 0.5f);
    h.fill(h.first(spawn("half extents")), "0.3");
    h.pick(spawn("shape"), 1, "sphere");
    h.fill(spawn("radius"), "0.9");
    h.fill(h.first(spawn("speed")), "0.1");
    h.fill(h.first(spawn("direction")), "0.2");
    h.fill(spawn("spread (deg)"), "45");
    h.fill(h.first(spawn("start size")), "0.1");
    h.fill(h.first(spawn("end size")), "0.02");
    h.fill(h.first(spawn("rotation (deg)")), "10");
    h.fill(spawn("brightness jitter"), "0.4");
    CHECK(effect().half[0] == 0.5f && effect().radius == 0.9f && effect().speed.min == 0.1f && effect().direction[0] == 0.2f && effect().spread == 45);
    CHECK(effect().start_size.min == 0.1f && effect().end_size.min == 0.02f && effect().rotation.min == 10 && effect().color_jitter == 0.4f);
    const auto update = [&](int index, std::initializer_list<const char*> labels) { return FxHands::below(h.module("particle_update", index, {"##mod"}), labels); };
    const std::size_t colors = effect().color_keys.size(), sizes = effect().size_keys.size();
    h.press(update(0, {"+ colour key"}));
    CHECK(effect().color_keys.size() == (colors == 0 ? 2 : colors + 1));
    h.fill(update(0, {"ck0", "##t"}), "0.1");
    h.fill(h.red(update(0, {"ck0", "##c"})), "12");
    CHECK(effect().color_keys[0].t == 0.1f && effect().color_keys[0].rgba >> 24 == 12);
    h.press(update(0, {"ck0", "x"}));
    h.press(update(0, {"+ size key"}));
    CHECK(effect().size_keys.size() == sizes + 1);
    h.fill(h.first(update(0, {"sk0", "##k"})), "0.2");
    h.press(update(0, {"sk0", "x"}));
    h.fill(update(0, {"fade in"}), "0.3");
    h.fill(update(0, {"fade out"}), "0.6");
    h.fill(h.first(update(1, {"gravity"})), "1");
    h.fill(update(1, {"drag"}), "0.7");
    h.fill(update(1, {"wind influence"}), "2");
    if (!effect().collides) h.press(update(2, {"collides with the world"}));
    h.fill(update(2, {"bounce"}), "0.9");
    h.fill(update(2, {"friction (kept)"}), "0.1");
    h.fill(h.first(update(3, {"spin (deg/s)"})), "-90");
    CHECK(effect().fade_in == 0.3f && effect().fade_out == 0.6f && effect().gravity[0] == 1 && effect().drag == 0.7f && effect().wind == 2 && effect().size_keys.size() == sizes);
    CHECK(effect().collides && effect().bounce == 0.9f && effect().friction == 0.1f && effect().spin.min == -90 && h.fx().error.empty());

    // 5. Its lower sections: what it sets off, how it looks, its own attributes.
    h.press(stack, {"Events"});
    h.press(stack, {"+ sub-emitter"});
    CHECK(effect().sub_emitters.size() == 1 && effect().sub_emitters[0].effect == "embers");
    h.pick(h.in(stack, {"se0", "##effect"}), "smoke");
    h.fill(stack, {"se0", "count"}, "4");
    h.fill(stack, {"se0", "inherit"}, "0.5");
    h.pick(h.in(stack, {"se0", "##trigger"}), 3, "trail");
    CHECK(effect().sub_emitters[0] == (omfx::SubEmitter{"smoke", omfx::Trigger::trail, 4, 10, 0.5f}));
    h.fill(stack, {"se0", "per second"}, "3");
    CHECK(effect().sub_emitters[0].rate == 3);
    h.press(stack, {"se0", "x"});
    CHECK(effect().sub_emitters.empty());
    h.press(stack, {"+ event from this emitter"});
    CHECK(h.fx().system().handlers.size() == 1 && h.fx().system().handlers[0].source == "fire");
    h.press(stack, {"ev0", "x"});
    CHECK(h.fx().system().handlers.empty());
    h.press(stack, {"Events"});
    h.press(stack, {"Render"});
    h.fill(stack, {"additive"}, "0.25");
    const bool glows = effect().emissive;
    h.press(stack, {"emissive (ignores scene light)"});
    h.fill(stack, {"softness (blocks)"}, "1");
    h.pick(h.in(stack, {"orientation"}), 1, "velocity");
    CHECK(effect().stretch == 0.03f);
    h.fill(stack, {"stretch (s)"}, "0.5");
    h.fill(stack, {"max live (0 = none)"}, "99");
    h.pick(h.in(stack, {"priority"}), 2, "critical");
    h.fill(stack, {"LOD distance (0 = off)"}, "12");
    h.pick(h.in(stack, {"simulation"}), 1, "gpu");
    CHECK(effect().additive == 0.25f && effect().emissive != glows && effect().softness == 1 && effect().stretch == 0.5f && effect().max_live == 99);
    CHECK(effect().priority == omfx::Priority::critical && effect().lod_distance == 12 && effect().simulation == omfx::Simulation::gpu);
    s.frames(20, 0.05f);  // on the graphics card, where that can
    CHECK(h.fx().error.empty());
    const mfx_renderer_info card = h.fx().picture->stats();
    h.fill(stack, {"softness (blocks)"}, "2");  // a changed effect gets another pool, which takes over the buffers of the old one
    s.frames(10, 0.05f);
    CHECK(h.fx().picture->stats().gpu_bytes == card.gpu_bytes && h.fx().picture->stats().gpu_pools == card.gpu_pools);
    h.pick(h.in(stack, {"simulation"}), 0, "cpu");
    // A picture: without any there is a note and a dialog; from files dropped on the window; in order, by name, away.
    h.pick(h.in(stack, {"sprite"}), 2, "texture");
    CHECK(h.fx().note.contains("needs an image") && Session::window("Embed Picture") && effect().sprite != omfx::Sprite::texture);
    s.key(ImGuiKey_Escape);
    s.editor.drop({root / "dot.png", root / "puff.omt", root / "Sparks.omp"});
    CHECK(h.fx().content()->sprites.size() == 2 && h.fx().error == "Only .png and .omt images can be embedded: Sparks.omp");
    h.pick(h.in(stack, {"sprite"}), 2, "texture");
    h.pick(h.in(stack, {"##addsprite"}), "puff");
    h.show(stack);
    h.press(h.in(stack, {"##texname"}));
    s.type("gone.png");
    h.press(stack, {"Add"});
    CHECK((effect().textures == std::vector<std::string>{"dot", "puff", "gone.png"}) && h.fx().picture->missing() == std::vector<std::string>{"gone.png"});
    h.press(stack, {"tex0", "##down"});
    h.press(stack, {"tex2", "##up"});
    CHECK((effect().textures == std::vector<std::string>{"puff", "gone.png", "dot"}));
    h.press(stack, {"tex1", "x"});
    h.press(stack, {"flipbook over life (off: one frame per particle)"});
    CHECK((effect().textures == std::vector<std::string>{"puff", "dot"}) && effect().animate);
    h.press(stack, {"Browse..."});
    CHECK(Session::window("Embed Picture"));
    s.key(ImGuiKey_Escape);
    h.press(stack, {"Render"});
    h.press(stack, {"Custom attributes"});
    h.press(h.in(stack, {"##attrName"}));
    s.type("heat");
    h.press(stack, {"Add attribute"});
    h.fill(h.first(h.in(stack, {"attr0", "##def"})), "0.5");
    CHECK(h.fx().attributes("fire").size() == 1 && h.fx().attributes("fire")[0].initial == std::vector<float>{0.5f});
    h.press(stack, {"attr0", "x"});
    CHECK(h.fx().attributes("fire").empty());
    h.press(stack, {"Custom attributes"});
    h.fill(stack, {"effect name"}, "blaze");
    CHECK(h.fx().effect("blaze") && emitter().effect == "blaze");
    s.run("edit.undo");

    // 6. Pictures in their own panel.
    h.show(sprites);
    h.press(sprites, {"sprite_puff", "Remove"});
    CHECK(h.fx().content()->sprites.size() == 1 && h.fx().note.contains("'puff' is still named by fire"));
    h.press(sprites, {"Embed PNG / OMT..."});
    CHECK(Session::window("Embed Picture"));
    s.key(ImGuiKey_Escape);

    // 7. Modules: moved, taken out, put back, ready ones, and one of its own with its graph.
    const auto names = [&] {
        std::string all;
        for (const omfx::Module& m : h.fx().stack("fire", Stage::particle_update)) all += m.name + " ";
        return all;
    };
    h.show(stack);
    h.press(h.module("particle_update", 1, {"##mod", "##down"}));
    CHECK(names() == "lifetime move forces spin trail ");
    h.press(h.module("particle_update", 2, {"##mod", "##up"}));
    h.press(h.module("particle_update", 3, {"##mod", "x"}));
    CHECK(names() == "lifetime forces move trail ");
    const auto add = [&](const char* what) { h.pick(h.in(stack, {"particle_update", "##add"}), what); };
    add("built-in: spin");
    add("attractor");
    add("curl noise velocity");
    CHECK(names() == "lifetime attractor curl noise velocity forces move trail spin ");
    h.press(h.module("particle_update", 0, {"##mod", "x"}));
    CHECK(!h.fx().error.empty() && names().starts_with("lifetime"));  // that one has to be the first
    h.press(system, {"ok##err"});
    h.show(stack);
    h.press(h.module("particle_update", 1, {"##mod", "Edit graph"}));
    CHECK(h.fx().draft() && h.fx().draft()->name == "attractor");
    h.press(graph, {"Close"});
    CHECK(!h.fx().draft());
    h.show(stack);
    add("empty custom module");
    CHECK(h.fx().draft() && h.fx().draft()->name == "custom" && h.fx().draft()->nodes.size() == 1);

    // 8. The graph, by mouse, menu and keys.
    const auto place = [&](const char* node) { return h.fx().canvas.place_of(node); };
    const auto pin = [&](const char* node, bool output, int index) { return h.fx().canvas.place_of_pin(node, output, index); };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        s.move(from);
        s.frames(1);
        s.button(0, true);
        for (int i = 1; i <= 4; ++i) s.move({from.x + (to.x - from.x) * static_cast<float>(i) / 4, from.y + (to.y - from.y) * static_cast<float>(i) / 4});
        s.button(0, false);
        s.frames(2);
    };
    h.press(graph, {"Frame"});
    s.frames(3);
    const auto add_node = [&](float x, float y, const char* group, const char* op) {
        s.click({place("dt").x + x, place("dt").y + y}, 1);  // the view follows until somebody moves it
        CHECK(GImGui->OpenPopupStack.Size == 1);
        if (GImGui->OpenPopupStack.Size == 0) return;
        h.press(ImHashStr(group, 0, GImGui->OpenPopupStack[0].Window->ID));
        CHECK(GImGui->OpenPopupStack.Size == 2);
        if (GImGui->OpenPopupStack.Size == 2) h.press(ImHashStr(op, 0, GImGui->OpenPopupStack[1].Window->ID));
        CHECK(GImGui->OpenPopupStack.Size == 0 && !h.fx().canvas.chosen_node().empty());
    };
    add_node(-250, -70, "Sources and sinks", "read");
    add_node(180, -70, "Math", "mul");
    CHECK(h.fx().problems().contains("mul"));
    drag(pin("read", true, 0), pin("mul", false, 0));
    drag(pin("dt", true, 0), pin("mul", false, 1));
    CHECK(h.fx().draft()->node("mul")->inputs == (std::vector<std::string>{"read", "dt"}) && h.fx().problems().empty());
    drag(pin("mul", false, 1), {place("dt").x, place("dt").y + 90});  // pulled off
    CHECK(h.fx().draft()->node("mul")->inputs[1].empty() && h.fx().problems().size() == 1);
    s.move(place("mul"));
    s.frames(2);
    s.run("edit.undo");
    CHECK(h.fx().problems().empty());
    const float x = h.fx().draft()->node("mul")->x;
    const ImVec2 title{place("mul").x, place("mul").y - 25};
    drag(title, {title.x - 40, title.y + 10});
    CHECK(h.fx().draft()->node("mul")->x < x - 20 && h.fx().canvas.chosen_node() == "mul");
    // What is chosen has its fields below.
    s.click(place("dt"));
    h.pick(h.in(graph, {"node_dt", "op"}), "const");
    h.fill(graph, {"node_dt", "value"}, "2.5");
    CHECK(h.fx().draft()->node("dt")->values == std::vector<float>{2.5f});
    h.press(graph, {"node_dt", "vector"});
    CHECK(h.fx().draft()->node("dt")->values.size() == 3);
    h.fill(graph, {"node_dt", "id"}, "strength");
    CHECK(h.fx().draft()->node("strength") && h.fx().canvas.chosen_node() == "strength");
    h.pick(h.in(graph, {"node_strength", "op"}), "curve");
    const auto key = [&](int k, const char* label) { return ImHashStr(label, 0, ImHashData(&k, sizeof k, h.in(graph, {"node_strength"}))); };
    h.press(graph, {"node_strength", "+ key"});
    CHECK(h.fx().draft()->node("strength")->values == (std::vector<float>{0, 0, 1, 1, 1.25f, 1}));
    h.fill(FxHands::first(key(0, "t, value")), "2");  // put in order again
    CHECK(h.fx().draft()->node("strength")->values.back() == 0);
    h.press(key(0, "x"));
    CHECK(h.fx().draft()->node("strength")->values.size() == 4);
    s.click(place("read"));
    h.pick(h.in(graph, {"node_read", "attribute"}), "velocity");
    CHECK(h.fx().draft()->node("read")->attribute == "velocity");
    s.click(place("read"), 1);
    h.press(GImGui->OpenPopupStack.Size ? ImHashStr("Delete node", 0, GImGui->OpenPopupStack[0].Window->ID) : 0);
    CHECK(!h.fx().draft()->node("read"));
    s.click(place("mul"));
    s.move(place("mul"));
    s.key(ImGuiKey_Delete);
    CHECK(!h.fx().draft()->node("mul") && h.fx().draft()->nodes.size() == 1);

    // 9. Parameters and what hangs on them.
    h.show(parameters);
    h.fill(parameters, {"param_intensity", "default"}, "2");
    h.fill(parameters, {"param_intensity", "preview"}, "3");
    CHECK(h.fx().system().parameters[0].value[0] == 2 && (*h.fx().player.parameter("intensity"))[0] == 3);
    h.press(parameters, {"Reset preview values"});
    CHECK(!h.fx().player.parameter("intensity"));
    h.press(h.in(parameters, {"##pname"}));
    s.type("way");
    h.pick(h.in(parameters, {"##ptype"}), 1, "vector");
    h.press(parameters, {"Add parameter"});
    CHECK(h.fx().system().parameters.size() == 3 && h.fx().system().parameters[2].type == omfx::ParameterType::vector);
    h.press(parameters, {"param_way", "x"});
    h.press(parameters, {"Bindings (parameter -> value)"});
    const std::size_t bound = h.fx().system().bindings.size();
    h.press(parameters, {"+ add##bindings"});
    const std::string last = "bindings" + std::to_string(bound);
    h.pick(h.in(parameters, {last.c_str(), "target", "target"}), "size");
    h.pick(h.in(parameters, {last.c_str(), "emitter", "emitter"}), "smoke");
    h.fill(parameters, {last.c_str(), "scale", "scale"}, "0.5");
    CHECK(h.fx().system().bindings[bound] == (omfx::Binding{"intensity", omfx::Target::size, "smoke", 0.5f, 0}));
    h.press(parameters, {last.c_str(), "x"});
    CHECK(h.fx().system().bindings.size() == bound);
    h.press(parameters, {"param_intensity", "x"});
    CHECK(h.fx().note.contains("Removed parameter 'intensity' and its"));
    h.press(parameters, {"Bindings (parameter -> value)"});
    h.press(parameters, {"Events"});
    h.press(parameters, {"+ add##events"});
    h.pick(h.in(parameters, {"events0", "trigger", "trigger"}), "custom");
    h.fill(parameters, {"events0", "source", "source"}, "boom");
    h.fill(parameters, {"events0", "forward", "forward"}, "heard");
    CHECK(h.fx().system().handlers[0].source == "boom" && h.fx().system().handlers[0].forward == "heard");
    h.press(parameters, {"boom"});
    s.frames(3, 0.05f);
    CHECK(std::ranges::any_of(h.fx().player.log(), [](const std::string& line) { return line.ends_with("event heard"); }));
    h.fill(parameters, {"events0", "count", "count"}, "0");
    h.press(parameters, {"Events"});
    h.press(parameters, {"Light"});
    h.fill(parameters, {"light_radius", "radius"}, "4");
    CHECK(h.fx().system().light && h.fx().system().light->radius == 4);
    h.press(parameters, {"light_loopKeys", "loopKeys"});
    CHECK(h.fx().error.contains("looping light keys need a last key"));
    h.fill(h.red(h.in(parameters, {"light_color", "color"})), "1");
    CHECK(h.fx().system().light->color >> 24 == 1 && h.fx().error.empty());
    h.press(parameters, {"the system casts a light"});
    CHECK(!h.fx().system().light);
    h.press(parameters, {"the system casts a light"});
    CHECK(h.fx().system().light && h.fx().system().light->color == 0xFFC080FF);
    h.press(parameters, {"Light"});
    h.press(parameters, {"Sound cues"});
    h.press(parameters, {"+ add##cues"});
    h.fill(parameters, {"cues2", "sound", "sound"}, "crackle");
    CHECK(h.fx().system().cues.size() == 3 && h.fx().system().cues[2].sound == "crackle");
    h.press(parameters, {"Preview log"});
    CHECK(h.fx().error.empty());

    // 10. Files: export, save, the questions, another preset, a version 1 library, one that cannot be read.
    h.show(system);
    s.press("##main", {"Export FX..."});
    CHECK(w.export_window().is_open() && w.export_window().state().id() == "campfire" && Session::window("Export FX"));
    w.export_window().state().export_to(root / "out.omfx");
    s.frames(2);
    CHECK(!w.export_window().state().failed() && fs::exists(root / "out.omfx"));
    w.export_window().close();
    CHECK(h.fx().save_as(root / "Particles" / "fire.omfx", &error) == SaveResult::saved && !h.fx().unsaved());
    h.press(system, {"Duplicate"});
    s.editor.workspaces().ask_to_close(FxWorkspace::kId);
    s.frames(3);
    CHECK(Session::popup("Unsaved FX") && s.editor.workspaces().is_open(FxWorkspace::kId));
    s.press("Unsaved FX", {"Cancel"});
    s.key(ImGuiKey_S, true);
    CHECK(!h.fx().unsaved());
    const std::shared_ptr<Document> kept = w.documents()->all().front();
    s.press("##main", {"##new"});
    const ImGuiWindow* const presets = GImGui->OpenPopupStack.Size ? GImGui->OpenPopupStack.back().Window : nullptr;
    CHECK(presets);
    h.press(presets ? ImHashStr("explosion", 0, presets->ID) : 0);
    CHECK(h.fx().id() == "explosion" && w.documents()->all().size() == 2 && h.fx().player.wind == -1.5f);
    w.create("smoke");  // takes the place of one nobody touched
    CHECK(h.fx().id() == "smoke" && w.documents()->all().size() == 2);
    CHECK(s.editor.open_path(root / "Particles" / "fire.omfx") && w.active() == kept.get());
    CHECK(s.editor.open_path(root / "library.omfx"));
    s.frames(3);
    CHECK(Session::popup("Open v1 Particle Library"));
    s.press("Open v1 Particle Library", {"puff"});
    CHECK(h.fx().id() == "puff" && h.fx().path().empty() && h.fx().note.contains("Migrated 'puff' from the v1 library library.omfx") && !h.fx().unsaved());
    CHECK(s.editor.open_path(root / "library.omfx"));
    s.frames(3);
    s.press("Open v1 Particle Library", {"Cancel"});
    CHECK(!Session::popup("Open v1 Particle Library") && !s.editor.open_path(root / "broken.omfx") && h.fx().error.starts_with("Could not open broken.omfx: "));

    // 11. The last one closed, the first preset is there again; closed and opened, too.
    w.close_documents();
    s.frames(3);
    CHECK(w.active() && w.active()->id() == "campfire" && w.active()->untouched());
    s.editor.workspaces().ask_to_close(FxWorkspace::kId);
    s.frames(3);
    CHECK(!s.editor.workspaces().is_open(FxWorkspace::kId) && !w.active());
    glfwSetWindowSize(window.handle(), width, height);
}
