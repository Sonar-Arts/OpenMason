// The style sheets, the script and the timeline of the UI workspace (OpenMason #210), worked through their windows, mouse and keys: every button,
// field and menu at least once, by what it does to the document. What the commands do in every case is in editor_uidoc_*_test.cpp.

namespace {

namespace uiw = uiwork;

class TextHands {
public:
    TextHands(Session& s, UiWorkspace& w) : s_(s), w_(w) {}

    uidoc::UiDocument& doc() const { return *w_.open_documents().active(); }
    const mason::ui::author::Archive& now() const { return doc().archive(); }
    std::string last_step() const { return doc().steps().undo_label(); }
    std::size_t steps() const { return doc().steps().undo_labels().size(); }

    void show(const char* panel) {
        ImGui::SetWindowFocus(panel);
        s_.frames(3);
    }
    static ImGuiID in(std::string_view window, std::initializer_list<std::string> labels) {
        const ImGuiWindow* const w = Session::window(window);
        CHECK(w);
        ImGuiID at = w ? w->ID : 0;
        for (const std::string& l : labels) at = ImHashStr(l.c_str(), 0, at);
        return at;
    }
    static ImGuiWindow* popup() { return GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr; }
    void press(ImGuiID item) {
        ImGui::ActivateItemByID(item);
        s_.frames(3);
    }
    void press(std::string_view window, std::initializer_list<std::string> labels) { press(in(window, labels)); }
    void press_in_popup(const std::string& label) {
        CHECK(popup());
        if (popup()) press(ImHashStr(label.c_str(), 0, popup()->ID));
    }
    void pick(ImGuiID list, const std::string& entry) {
        press(list);
        press_in_popup(entry);
        CHECK(!popup());
    }
    // Types into a field, also one that is dragged else.
    void fill(ImGuiID item, const char* text, bool enter = true) {
        ImGui::ActivateItemByID(item);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        s_.frames(2);
        s_.key(ImGuiKey_A, true);
        if (*text != 0) s_.type(text);
        else s_.key(ImGuiKey_Backspace);
        if (enter) s_.key(ImGuiKey_Enter);
    }
    void fill_in_popup(const std::string& label, const char* text) {
        CHECK(popup());
        if (popup()) fill(ImHashStr(label.c_str(), 0, popup()->ID), text, false);
    }
    // Where somebody can point at an item of a window with the mouse; none: it cannot be reached.
    std::optional<ImVec2> reach(std::string_view window, ImGuiID item) {
        const ImRect room = Session::window(window)->InnerRect;
        for (float y = room.Min.y + 4; y < room.Max.y; y += 10) {
            for (float x = room.Min.x + 4; x < room.Max.x; x += 14) {
                s_.move({x, y});
                if (GImGui->HoveredId == item) return ImVec2{x, y};
            }
        }
        return std::nullopt;
    }
    void right_click(std::string_view window, ImGuiID item) {
        const ImRect room = Session::window(window)->InnerRect;
        bool there = false;
        for (float y = room.Min.y + 4; y < room.Max.y && !there; y += 8) {
            s_.move({room.Min.x + 20, y});
            s_.frames(1);
            there = GImGui->HoveredIdPreviousFrame == item;
            if (there) s_.click({room.Min.x + 20, y}, 1);
        }
        CHECK(there);
    }
    void leave() {
        ImGui::ClearActiveID();
        s_.frames(2);
    }

private:
    Session& s_;
    UiWorkspace& w_;
};

struct TextRoom {
    AppPaths local;
    fs::path root;
    explicit TextRoom(const AppPaths& paths, const char* name) : local{paths.config / name, paths.data / name}, root(local.projects() / "Menus") {}

    // Tall, so that no field is out of sight.
    static void grow(const Window& window) { glfwSetWindowSize(window.handle(), 2400, 3000); }
    void open(Session& s) const {
        ProjectSession made;
        std::string error;
        CHECK(made.save_as(root / "Menus.omp", "Menus", &error) && s.editor.open_project(root / "Menus.omp"));
        s.editor.workspaces().open(UiWorkspace::kId);
        s.frames(3);
        s.editor.ui_documents().open_documents().create(uidoc::Template::menu_screen, "menus:ui/pause", "Pause");
        s.frames(3);
    }
};

}  // namespace

void uidoc_styles(const AppPaths& paths, Window& window) {
    const TextRoom room(paths, "uidoc-styles");
    // A sheet that is shared in the project.
    mason::ui::Sheet stone;
    stone.id = "stone";
    stone.variables = {{"--stone", "#334455"}, {"--gap", 4.0}};
    stone.rules.push_back({".panel", {{"opacity", 0.9}}, {}});
    stone.rules.push_back({".title", {{"color", "#FF0000"}, {"opacity", 0.5}}, {{.property = "color", .duration = 0.25, .easing = {mason::ui::Easing::Curve::kIn}}}});
    const fs::path stone_file = room.root / "UI" / "menus" / "ui" / "themes" / "stone.uss.json";
    CHECK(write_file(stone_file, mason::ui::author::write_json(mason::ui::write_sheet(stone))));
    TextRoom::grow(window);
    Session s(room.local, window);
    room.open(s);
    UiWorkspace& w = s.editor.ui_documents();
    TextHands h(s, w);
    constexpr const char *list = "##sheetList", *body = "##sheetBody";
    const auto sheet = [&](const char* id) -> const mason::ui::Sheet& { return h.now().styles.find(id)->second; };
    const auto style = [&](int rule, const char* property) {
        const auto& values = sheet("main").rules[static_cast<std::size_t>(rule)].style;
        const auto at = values.find(property);
        return at == values.end() ? std::string("-") : fields::display(at->second);
    };
    h.show(uiw::StylesPanel::kTitle);

    // 1. Tokens: added by the button and by Enter, changed, taken away.
    h.fill(h.in(body, {"##newVar"}), "gap", false);
    h.fill(h.in(body, {"##newVarVal"}), "12", false);
    h.press(body, {"##addVar"});
    CHECK(sheet("main").variables.at("--gap") == mason::ui::Value(12.0));
    h.fill(h.in(body, {"##newVar"}), "--night", false);
    h.fill(h.in(body, {"##newVarVal"}), "#101020");
    CHECK(sheet("main").variables.at("--night") == mason::ui::Value("#101020"));
    h.fill(h.in(body, {"##var_main--gap"}), "14");
    CHECK(sheet("main").variables.at("--gap") == mason::ui::Value(14.0));
    h.press(body, {"##rmvar--gap"});
    CHECK(!sheet("main").variables.contains("--gap"));

    // 2. A rule for what is chosen, or an empty one.
    h.doc().select({"play"});
    s.frames(2);
    for (const char* selector : {"#play", ".menu-button", "Button", "Box (edit the selector after)"}) {
        h.press(body, {"+ Rule"});
        h.press_in_popup(selector);
    }
    CHECK(sheet("main").rules.size() == 7 && sheet("main").rules[3].selector == "#play" && sheet("main").rules[4].selector == ".menu-button" && sheet("main").rules[6].selector == "Box");

    // 3. Its selector: one that does not parse is not taken over.
    h.fill(h.in(body, {"main#6", "##sel"}), "#quit:hover");
    CHECK(sheet("main").rules[6].selector == "#quit:hover");
    const std::size_t before = h.steps();
    h.fill(h.in(body, {"main#6", "##sel"}), "#quit:nothing(");
    CHECK(sheet("main").rules[6].selector == "#quit:hover" && h.steps() == before);
    h.press(body, {"main#6", "##up"});
    CHECK(sheet("main").rules[5].selector == "#quit:hover");
    h.press(body, {"main#5", "##down"});
    CHECK(sheet("main").rules[6].selector == "#quit:hover");
    h.press(body, {"main#6", "##down"});  // the last one
    h.press(body, {"main#5", "##del"});
    CHECK(sheet("main").rules.size() == 6 && sheet("main").rules[5].selector == "#quit:hover");

    // 4. Declarations: a value that does not fit is refused, and said why.
    h.press(body, {"main#3", "+ declaration"});
    h.pick(h.in(body, {"main#3", "##np"}), "opacity");
    h.fill(h.in(body, {"main#3", "##nv"}), "often");
    CHECK(sheet("main").rules[3].style.empty());
    h.fill(h.in(body, {"main#3", "##nv"}), "0.5");
    CHECK(style(3, "opacity") == "0.5");
    h.press(body, {"main#3", "+ declaration"});
    h.pick(h.in(body, {"main#3", "##np"}), "width");
    h.fill(h.in(body, {"main#3", "##nv"}), "50%", false);
    h.press(body, {"main#3", "##addDecl"});
    CHECK(style(3, "width") == "50%");
    h.press(body, {"main#3", "+ declaration"});
    h.press(body, {"main#3", "##cancelDecl"});
    h.fill(h.in(body, {"main#3", "##decl_main#3opacity"}), "2");
    CHECK(style(3, "opacity") == "0.5");
    h.fill(h.in(body, {"main#3", "##decl_main#3opacity"}), "0.75");
    CHECK(style(3, "opacity") == "0.75");
    h.press(body, {"main#3", "##rmdopacity"});
    CHECK(style(3, "opacity") == "-" && style(3, "width") == "50%");

    // 5. Transitions: a property once, its times and easing, and a curve of its own.
    const auto transition = [&]() -> const mason::ui::Transition& { return sheet("main").rules[3].transitions.at(0); };
    h.pick(h.in(body, {"main#3", "##addTr"}), "width");
    CHECK(transition().property == "width" && transition().duration == 0.2 && transition().easing.curve == mason::ui::Easing::Curve::kOut);
    h.fill(h.in(body, {"main#3", "##tdmain#3:width"}), "0.35");
    h.fill(h.in(body, {"main#3", "##tlmain#3:width"}), "1.5");
    CHECK(transition().duration == 0.35 && transition().delay == 1.5);
    h.pick(h.in(body, {"main#3", "##easemain#3:width"}), "ease-in");
    CHECK(transition().easing.curve == mason::ui::Easing::Curve::kIn && !transition().easing.bezier);
    h.pick(h.in(body, {"main#3", "##easemain#3:width"}), "custom curve...");
    h.fill(h.in(body, {"main#3", "##y2main#3:width"}), "1.25");
    CHECK(transition().easing.bezier && (*transition().easing.bezier)[0] == 0.25 && (*transition().easing.bezier)[3] == 1.25);
    h.press(body, {"main#3", "##trmmain#3:width"});
    CHECK(sheet("main").rules[3].transitions.empty());

    // 6. Sheets: another one, attached last; order, detached, and the project's one.
    h.fill(h.in(list, {"##newSheet"}), "extra");
    CHECK(h.now().document.style_sheets == std::vector<std::string>({"main", "extra"}));
    h.fill(h.in(list, {"##newSheet"}), "more", false);
    h.press(list, {"##addSheet"});
    CHECK(h.now().document.style_sheets.back() == "more");
    const auto menu = [&](const char* id, const char* entry) {
        h.right_click(list, h.in(list, {"##sh" + std::string(id)}));
        h.press_in_popup(entry);
    };
    menu("more", "Move Up (lower precedence)");
    CHECK(h.now().document.style_sheets[1] == "more");
    menu("more", "Move Down (higher precedence)");
    menu("more", "Detach");
    CHECK(h.now().document.style_sheets.size() == 2 && h.now().styles.contains("more"));
    menu("more", "Attach");
    CHECK(h.now().document.style_sheets.size() == 3);
    h.pick(h.in(list, {"##attachShared"}), "menus:ui/themes/stone");
    CHECK(h.now().document.style_sheets.back() == "menus:ui/themes/stone" && h.now().dependencies.find("menus:ui/themes/stone") != nullptr);
    CHECK(w.shared().screen() != nullptr && w.shared().screen()->assets().sheet("menus:ui/themes/stone") != nullptr);
    const std::string shared = "menus:ui/themes/stone";
    const std::size_t steps = h.steps();
    h.fill(h.in(body, {shared + "#0", "##sel"}), ".other");  // only shown
    CHECK(h.steps() == steps);

    // 7. The rules that fit what is chosen: alone, and in the cascade, which leads to them.
    const auto drawn = [&](const std::string& rule) {  // it can be pressed only when it is there
        const ImGuiID item = h.in(body, {rule, "##sel"});
        ImGui::ActivateItemByID(item);
        s.frames(2);
        const bool there = ImGui::GetActiveID() == item;
        h.leave();
        return there;
    };
    h.doc().select({"title"});
    s.frames(2);
    CHECK(drawn(shared + "#0") && drawn(shared + "#1"));
    h.press(body, {"Only rules matching the selection"});
    CHECK(!drawn(shared + "#0") && drawn(shared + "#1"));
    h.press(list, {"Matched rules##matched"});
    CHECK(!drawn(shared + "#1"));
    h.press(ImHashStr((".title##m" + shared + "1").c_str(), 0, h.in(body, {"##matched"})));
    CHECK(drawn(shared + "#1"));
    // The same for a sheet in the document: of its rules only ".title" fits.
    h.press(list, {"##shmain"});
    CHECK(!drawn("main#0") && drawn("main#1") && !drawn("main#2"));
    h.press(list, {"Matched rules##matched"});
    h.press(ImHashStr(".title##mmenus:ui/pause#main1", 0, h.in(body, {"##matched"})));
    CHECK(drawn("main#1") && !drawn("main#0"));
    w.shared().jump_sheet = "main";
    w.shared().jump_rule = 1;
    s.frames(3);
    CHECK(drawn("main#0") && drawn("main#1"));  // all of them again
    h.press(list, {"Matched rules##matched"});
    h.doc().select({});
    s.frames(2);
    w.open_documents().close_all();
    s.frames(3);
}

void uidoc_script(const AppPaths& paths, Window& window) {
    const TextRoom room(paths, "uidoc-script");
    TextRoom::grow(window);
    Session s(room.local, window);
    room.open(s);
    UiWorkspace& w = s.editor.ui_documents();
    TextHands h(s, w);
    constexpr const char *panel = uiw::ScriptPanel::kTitle, *code = "##code";
    const auto source = [&](const char* id = "pause") { const auto at = h.now().scripts.find(id); return at == h.now().scripts.end() ? std::string() : at->second; };
    const auto pending = [&] { return w.shared().has_pending(h.doc()); };
    // Into the field, all chosen: what is typed takes the place of everything.
    const auto enter = [&](bool all) {
        ImGui::ActivateItemByID(h.in(code, {"##lua"}));
        s.frames(3);
        if (all) s.key(ImGuiKey_A, true);
    };
    const auto caret_line = [&] {
        const ImGuiInputTextState& state = GImGui->InputTextState;
        return 1 + std::count(state.TextA.Data, state.TextA.Data + state.GetCursorPos(), '\n');
    };
    h.show(panel);

    // 1. A module of its own, named like the document.
    h.press(panel, {"Create Module"});
    CHECK(h.now().document.code_behind == "pause" && source().contains("function M.on_open(ui)") && h.steps() == 1 && !pending());

    // 2. Typed text waits, and counts as unsaved; Ctrl+Enter applies it as one step.
    enter(true);
    s.type("local M = {}\nfunction M.on_");
    CHECK(pending() && w.unsaved(h.doc()) && !source().contains("M.on_\n") && h.steps() == 1);
    s.key(ImGuiKey_Tab);  // the first hook that begins so
    s.type("(ui)\nui.lo");
    s.key(ImGuiKey_Tab);
    s.type("('x')\n");
    s.key(ImGuiKey_Tab);  // nothing to complete: four blanks
    s.type("end\nreturn M\n");
    s.key(ImGuiKey_Enter, true);
    CHECK(source() == "local M = {}\nfunction M.on_open(ui)\nui.log('x')\n    end\nreturn M\n" && h.steps() == 2 && !pending());

    // 3. Leaving the field applies, too; so does the button, when something is left to apply.
    enter(true);
    s.type("return {}");
    h.leave();
    CHECK(source() == "return {}" && !pending());
    enter(true);
    s.type("x = ");
    s.frames(10, 0.1f);  // the checker looks after a moment
    h.press(panel, {"Check"});
    CHECK(source() == "x = ");  // broken text is the document's as well
    const auto wrong = uidoc::ScriptDiagnostic::of(mason::ui::author::check_script("x = ", "pause.lua").at(0));
    h.press(panel, {wrong.location() + "  " + wrong.headline() + "##diag" + std::to_string(wrong.line) + "SYNTAX"});
    CHECK(ImGui::GetActiveID() == h.in(code, {"##lua"}));  // it leads into the text
    h.leave();

    // 4. The module changes in the document while somebody types: both versions stay until they say which.
    const auto from_elsewhere = [&](const char* text) {
        CHECK(h.doc().execute(uidoc::set_script("pause", text)));
        h.doc().end_interaction();
    };
    enter(true);
    s.type("mine = 1");
    from_elsewhere("theirs = 1");
    s.frames(2);
    h.press(panel, {"Apply"});
    CHECK(source() == "theirs = 1" && pending());
    w.shared().flush_pending(h.doc());
    CHECK(source() == "theirs = 1" && pending() && h.doc().message.contains("conflicts with a newer version"));
    h.press(panel, {"Reload Module (discard my text)"});
    CHECK(!pending() && source() == "theirs = 1");
    enter(true);
    s.type("mine = 2");
    from_elsewhere("theirs = 2");
    h.leave();
    h.press(panel, {"Keep My Text"});
    CHECK(pending() && source() == "theirs = 2");
    h.press(panel, {"Apply"});
    CHECK(source() == "mine = 2" && !pending());
    // Without typed text the panel follows, as after an undo.
    h.doc().history().undo();
    s.frames(2);
    enter(false);
    s.key(ImGuiKey_End, true);
    s.type("0");
    h.leave();
    CHECK(source() == "theirs = 20");

    // 5. Shown from outside: a line, whatever it was before.
    CHECK(h.doc().execute(uidoc::set_script("pause", "a = 1\nb = 2\nc = 3\nd = 4\n")));
    w.shared().jump_line = 3;
    s.frames(5);
    CHECK(ImGui::GetActiveID() == h.in(code, {"##lua"}) && caret_line() == 3);
    h.leave();

    // 6. The files for other editors go beside the document, in the project.
    h.press(panel, {"LuaLS Stubs"});
    CHECK(read_file(w.shared().project.ui_folder() / "types" / "ui.d.lua").value_or("").contains("function ui.log("));

    // 7. No module, and one that is there again. A save takes what is typed along, the keys of the field too.
    const ImGuiID modules = h.in(panel, {"##module"});
    h.pick(modules, "(none)");
    CHECK(h.now().document.code_behind.empty() && h.now().scripts.contains("pause"));
    h.fill(h.in(panel, {"##newModule"}), "other", false);
    h.press(panel, {"Create Module"});
    CHECK(h.now().document.code_behind == "other");
    h.pick(modules, "pause  (embedded)");
    CHECK(h.now().document.code_behind == "pause");
    enter(true);
    s.type("saved = 1");
    s.key(ImGuiKey_S, true);
    s.frames(3);
    CHECK(source() == "saved = 1" && !pending() && !h.doc().path().empty() && !w.unsaved(h.doc()));

    // 8. Another document in front: what was typed for the first one is in it.
    enter(true);
    s.type("typed = 1");
    const uidoc::UiDocumentPtr first = w.open_documents().active();
    w.open_documents().create(uidoc::Template::blank_screen, "menus:ui/second", "Second");
    s.frames(3);
    CHECK(first->archive().scripts.at("pause") == "typed = 1" && !w.shared().has_pending(*first));
    CHECK(h.now().document.code_behind.empty());
    w.open_documents().close_all();
    s.frames(3);
}

void uidoc_timeline(const AppPaths& paths, Window& window) {
    const TextRoom room(paths, "uidoc-timeline");
    TextRoom::grow(window);
    Session s(room.local, window);
    room.open(s);
    UiWorkspace& w = s.editor.ui_documents();
    TextHands h(s, w);
    constexpr const char *panel = uiw::TimelinePanel::kTitle, *body = "##tlBody", *side = "##tlSide";
    using uidoc::TrackId;
    const TrackId fade{"play", "style:opacity"}, wide{"play", "style:width"};
    const auto clip = [&](const char* id = "clip") -> const mason::ui::Clip& { return h.now().animations.find(id)->second; };
    const auto times = [&](const TrackId& id) {
        std::vector<double> out;
        if (const auto* t = uidoc::track(clip(), id)) for (const auto& k : t->keys) out.push_back(k.time);
        return out;
    };
    const auto session = [&]() -> const uidoc::TimelineSession& { return *w.timeline().session(h.doc()); };
    // Where a time lies in a row: -1 is the ruler, the last one the events.
    const auto at = [&](double time, int row) {
        const ImGuiWindow* const b = Session::window(body);
        const float left = b->DC.CursorStartPos.x + 220, width = b->ContentRegionRect.GetWidth() - 230;
        const auto& view = w.shared().view(h.doc()).timeline.clips[clip().id];
        const float shown = static_cast<float>(clip().duration) / view.zoom;
        return ImVec2{left + (static_cast<float>(time) - view.scroll) / shown * width, b->DC.CursorStartPos.y + (row < 0 ? 10 : 20 + 22 * static_cast<float>(row) + 11)};
    };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        s.move(from);
        s.frames(1);
        s.button(0, true);
        s.move({(from.x + to.x) / 2, (from.y + to.y) / 2});
        s.move(to);
        s.button(0, false);
        s.frames(2);
    };
    const auto with = [&](ImGuiKey mod, const auto& what) {
        ImGui::GetIO().AddKeyEvent(mod, true);
        s.frames(1);
        what();
        ImGui::GetIO().AddKeyEvent(mod, false);
        s.frames(1);
    };
    const auto opacity = [&] {  // of the last picture: the canvas is painted before the timeline poses, so one frame later
        s.frames(2);
        const mason::ui::ComputedStyle style = w.shared().element("play").style();
        return style.number("opacity", 1);
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.02; };
    h.show(panel);

    // 1. A clip with a track, whose first key is what the element shows.
    h.press(panel, {"New Clip"});
    h.press_in_popup("Create");
    CHECK(h.now().animations.contains("clip") && clip().duration == 1);
    h.doc().select({"play"});
    s.frames(2);
    h.pick(h.in(body, {"##addTrack"}), "style:opacity");
    CHECK(times(fade) == std::vector<double>{0} && uidoc::track(clip(), fade)->keys[0].value == mason::ui::Value(1.0));

    // 2. Double clicks make keys, clicks choose, drags move by whole frames; Alt lets go of them.
    s.double_click(at(0.5, 0));
    CHECK(times(fade) == std::vector<double>({0, 0.5}) && session().selection.size() == 1 && near(session().playhead(), 0.5));
    const std::size_t steps = h.steps();
    drag(at(0.5, 0), at(0.8, 0));
    CHECK(times(fade).size() == 2 && near(times(fade)[1], 0.8) && std::abs(times(fade)[1] * 60 - std::round(times(fade)[1] * 60)) < 1e-3 && h.steps() == steps + 1);
    drag(at(times(fade)[1], 0), at(0, 0));  // onto the other one: it stops where it could be last
    CHECK(times(fade).size() == 2 && times(fade)[1] > 0);
    with(ImGuiMod_Alt, [&] { drag(at(times(fade)[1], 0), at(0.7031, 0)); });
    CHECK(near(times(fade)[1], 0.7031));

    // 3. The key beside it: time, value, easing, a curve of its own.
    h.fill(h.in(side, {"time (s)##kt"}), "1");
    CHECK(near(times(fade)[1], 1));
    h.fill(h.in(side, {"##tlkey"}), "0");
    CHECK(uidoc::track(clip(), fade)->keys[1].value == mason::ui::Value(0.0));
    s.click(at(0, 0));
    CHECK(session().selection.size() == 1 && session().selection[0].time == 0);
    h.pick(h.in(side, {"##easetlkey"}), "ease-in");
    CHECK(uidoc::track(clip(), fade)->keys[0].easing.curve == mason::ui::Easing::Curve::kIn);
    h.pick(h.in(side, {"##easetlkey"}), "custom curve...");
    h.fill(h.in(side, {"##x1tlkey"}), "0.5");
    CHECK((*uidoc::track(clip(), fade)->keys[0].easing.bezier)[0] == 0.5);
    h.pick(h.in(side, {"##easetlkey"}), "linear");
    CHECK(!uidoc::track(clip(), fade)->keys[0].easing.bezier);

    // 4. Scrubbing shows the clip and is no edit; what is shown goes when the panel is out of sight.
    const std::uint64_t revision = h.doc().revision();
    drag(at(0.1, -1), at(0.5, -1));
    s.frames(2);
    CHECK(near(session().playhead(), 0.5) && near(opacity(), 0.5) && h.doc().revision() == revision);
    s.click(at(0.25, 0));  // an empty place in a lane does the same
    CHECK(near(session().playhead(), 0.25) && near(opacity(), 0.75) && session().selection.empty());
    h.show(uiw::StylesPanel::kTitle);
    s.frames(2);
    CHECK(near(opacity(), 1));
    h.show(panel);
    CHECK(near(opacity(), 0.75));

    // 5. Play, once and looping; back to the beginning.
    h.press(panel, {"Play"});
    s.frames(5, 0.05f);
    CHECK(session().playhead() > 0.4 && h.doc().revision() == revision);
    h.press(panel, {"Pause"});
    const double paused = session().playhead();
    s.frames(3, 0.05f);
    CHECK(session().playhead() == paused);
    h.press(panel, {"Loop preview"});
    s.key(ImGuiKey_Space);
    s.frames(30, 0.05f);
    CHECK(session().playhead() < 1);
    h.press(panel, {"Loop preview"});  // while it plays: from now on once
    s.frames(40, 0.05f);
    CHECK(session().playhead() == 1);
    h.press(panel, {"|<"});
    CHECK(session().playhead() == 0);

    // 6. A second track by its menu entry, keys by K, a box around them, copied, pasted at the playhead and deleted.
    h.pick(h.in(body, {"##addTrack"}), "style:width");
    CHECK(uidoc::track(clip(), wide) != nullptr);
    const int fade_row = 0, wide_row = 1, events = 2;
    s.click(at(0.25, wide_row));
    s.key(ImGuiKey_K);
    CHECK(times(wide).size() == 2 && near(times(wide)[1], 0.25));
    drag(at(0.9, fade_row), {at(0, 0).x - 6, at(0, wide_row).y + 6});
    CHECK(session().selection.size() == 3);
    with(ImGuiMod_Ctrl, [&] { s.click(at(0, fade_row)); });  // out of it again
    CHECK(session().selection.size() == 2);
    const ImVec2 name{at(0, wide_row).x - 100, at(0, wide_row).y};
    s.click(name);  // they go into the track chosen last
    s.key(ImGuiKey_C, true);
    CHECK(h.doc().message == "Copied 2 keys");
    drag(at(0.1, -1), at(0.5, -1));
    s.key(ImGuiKey_V, true);
    CHECK(times(wide).size() == 4 && near(times(wide)[2], 0.5) && near(times(wide)[3], 0.75) && session().selection.size() == 2);
    h.pick(h.in(side, {"easing##ke"}), "step");
    CHECK(uidoc::track(clip(), wide)->keys[2].easing.curve == mason::ui::Easing::Curve::kStep && uidoc::track(clip(), wide)->keys[3].easing.curve == mason::ui::Easing::Curve::kStep);
    s.key(ImGuiKey_Delete);
    CHECK(times(wide).size() == 2 && !h.doc().root().children.empty());  // the keys, not the element
    s.key(ImGuiKey_X, true);
    s.key(ImGuiKey_D, true);
    CHECK(h.now().document.root->children.size() == 1 && uidoc::find(h.doc().root(), "play") != nullptr);

    // 7. The menu of a lane.
    const auto menu = [&](double time, int row, const char* entry) {
        s.click(at(time, row), 1);
        h.press_in_popup(entry);
    };
    menu(0.75, wide_row, "Key here");
    CHECK(near(times(wide).back(), 0.75));
    menu(0.75, wide_row, "Copy keys");
    menu(0.75, wide_row, "Delete keys");
    CHECK(times(wide).size() == 2);
    drag(at(0.1, -1), at(0.6, -1));
    menu(0.75, wide_row, "Paste keys at playhead");
    CHECK(near(times(wide).back(), 0.6));
    h.doc().select({});
    menu(0.75, wide_row, "Select element");
    CHECK(h.doc().primary() == "play");
    h.doc().select({"title"});
    s.click(name);
    CHECK(h.doc().primary() == "play" && session().selected_track == wide);

    // 8. Events: by a double click and from the menu, moved, deleted.
    s.double_click(at(0.4, events));
    h.fill_in_popup("##eventName", "boom");
    h.press_in_popup("Add");
    CHECK(clip().events.size() == 1 && clip().events[0].name == "boom" && near(clip().events[0].time, 0.4));
    drag(at(clip().events[0].time, events), at(0.7, events));
    CHECK(near(clip().events[0].time, 0.7));
    menu(0.2, events, "Add event here");
    h.fill_in_popup("##eventName", "tick");
    h.press_in_popup("Add");
    CHECK(clip().events.size() == 2 && clip().events[0].name == "tick");
    menu(clip().events[0].time, events, "Delete event 'tick'");
    CHECK(clip().events.size() == 1 && clip().events[0].name == "boom");
    menu(0.75, wide_row, "Delete track");
    CHECK(uidoc::track(clip(), wide) == nullptr);

    // 9. Zoom at the mouse, along with Shift; frames to snap to. How it is looked at is not the document's.
    const std::uint64_t seen = h.doc().revision();
    const auto view = [&]() -> uidoc::TimelineView::Clip& { return w.shared().view(h.doc()).timeline.clips["clip"]; };
    s.move(at(0.5, 0));
    with(ImGuiMod_Ctrl, [&] {
        ImGui::GetIO().AddMouseWheelEvent(0, 5);
        s.frames(2);
    });
    CHECK(view().zoom > 2 && view().scroll > 0.1f);
    const float scrolled = view().scroll;
    with(ImGuiMod_Shift, [&] {
        ImGui::GetIO().AddMouseWheelEvent(0, 1);
        s.frames(2);
    });
    CHECK(view().scroll < scrolled);
    view() = {};
    h.pick(h.in(panel, {"##snap"}), "24 fps");
    CHECK(w.shared().view(h.doc()).timeline.snap_fps == 24 && h.doc().revision() == seen);
    s.frames(2);
    s.click(at(0.3, -1));
    CHECK(std::abs(session().playhead() * 24 - 7) < 1e-3);

    // 10. The clip: duration, loop, name; shown from outside at a time; another one, and gone.
    h.fill(h.in(panel, {"s##duration"}), "2");
    h.pick(h.in(panel, {"##loop"}), "ping-pong");
    CHECK(clip().duration == 2 && clip().loop == mason::ui::Loop::kPingPong);
    h.press(panel, {"New Clip"});
    h.fill_in_popup("##newClipId", "second");
    h.press_in_popup("Create");
    CHECK(h.now().animations.size() == 2 && w.shared().view(h.doc()).timeline.active_clip == "second");
    h.press(panel, {"Rename"});
    h.fill_in_popup("##renameId", "last");
    h.press_in_popup("Rename");
    CHECK(h.now().animations.contains("last") && w.shared().view(h.doc()).timeline.active_clip == "last");
    h.pick(h.in(panel, {"##clip"}), "clip");
    CHECK(w.shared().view(h.doc()).timeline.active_clip == "clip");
    h.show(uiw::StylesPanel::kTitle);
    w.shared().timeline = "clip@1.5";
    s.frames(4);
    CHECK(near(session().playhead(), 1.5) && Session::window(body));

    // 11. State machines: a state is shown without an edit.
    h.press(side, {"New State Machine"});
    h.press_in_popup("Manual (screen states)");
    const auto machine = [&](const char* id = "states") -> const mason::ui::StateMachine& { return h.now().state_machines.find(id)->second; };
    CHECK(h.now().state_machines.contains("states") && machine().states.size() == 1);
    const std::string node = "states  (manual)##mstates";
    const auto of = [&](const std::string& label) { return h.in(side, {node, label}); };
    h.press(side, {node});
    h.fill(of("##nsstates"), "hidden", false);
    h.press(of("+ state##states"));
    CHECK(machine().states.size() == 2 && machine().states[0].name == "hidden");  // they are kept by name
    h.pick(of("##scstates0"), "clip");
    CHECK(machine().states[0].clip == "clip");
    h.pick(of("initial##states"), "hidden");
    CHECK(machine().initial == "hidden");
    h.pick(of("initial##states"), "normal");
    const std::uint64_t edited = h.doc().revision();
    h.press(of("hidden##pvstates"));
    CHECK(w.shared().screen()->call("machine_state", {"", "states"}) == mason::ui::Value("hidden") && h.doc().revision() == edited);
    h.press(of("+ transition##states"));
    CHECK(machine().transitions.size() == 1 && machine().transitions[0].from == "*" && machine().transitions[0].to == "hidden");
    h.pick(of("##tfstates0"), "normal");
    h.pick(of("##tcstates0"), "last");
    h.fill(of("##tbstates0"), "0.5");
    // All of the row can be pointed at. A drag of the blend is one step, and the next one another.
    for (const char* label : {"##tfstates0", "##ttstates0", "##tcstates0", "##trstates0", "x##tdstates0"}) CHECK(h.reach(side, of(label)));
    if (const std::optional<ImVec2> blend = h.reach(side, of("##tbstates0")); blend) {
        const std::size_t one = h.steps();
        for (std::size_t i = 1; i <= 2; i++) {
            const double was = machine().transitions[0].blend;
            const ImVec2 from{blend->x + 10 * static_cast<float>(i), blend->y};  // elsewhere each time: two clicks at one place would ask for the keyboard
            drag(from, {from.x + 30, from.y});
            CHECK(machine().transitions[0].blend > was && h.steps() == one + i);
        }
        h.doc().history().undo();
        h.doc().history().undo();
        s.frames(2);
        CHECK(near(machine().transitions[0].blend, 0.5));
    } else {
        CHECK(blend);
    }
    h.pick(of("##trstates0"), "clip");
    CHECK(machine().transitions[0].from == "normal" && machine().transitions[0].clip == "last" && near(machine().transitions[0].blend, 0.5) && machine().transitions[0].reduced == "clip");
    h.pick(of("##ttstates0"), "normal");
    CHECK(machine().transitions[0].to == "normal");
    h.press(panel, {"Delete"});  // a clip that is played stays
    CHECK(h.now().animations.contains("clip") && h.doc().message.contains("is played by state machine"));
    h.press(of("+ transition##states"));
    CHECK(machine().transitions.size() == 2);
    h.press(of("x##tdstates1"));
    CHECK(machine().transitions.size() == 1);
    h.press(of("x##sdstates0"));
    CHECK(machine().states.size() == 1 && machine().transitions.empty());

    h.doc().select({"play"});
    h.press(side, {"New State Machine"});
    h.fill_in_popup("id##nm", "hover");
    h.press_in_popup("Interaction of play");
    CHECK(machine("hover").interaction && machine("hover").element == "play");
    const std::string second = "hover  (interaction: play)##mhover";
    h.press(side, {second});
    h.press(side, {second, "+ hover##ashover"});
    CHECK(machine("hover").states.size() == 2);
    h.press(side, {second, "Delete machine##hover"});
    h.press(of("Delete machine##states"));
    CHECK(h.now().state_machines.empty());
    h.press(panel, {"Delete"});
    CHECK(h.now().animations.size() == 1);
    h.press(panel, {"Delete"});
    CHECK(h.now().animations.empty());
    s.frames(3);
    w.open_documents().close_all();
    s.frames(3);
}

// What is typed belongs to what it was typed for, also when a click on something else ends it.
void uidoc_typing(const AppPaths& paths, Window& window) {
    const TextRoom room(paths, "uidoc-typing");
    TextRoom::grow(window);
    Session s(room.local, window);
    room.open(s);
    UiWorkspace& w = s.editor.ui_documents();
    TextHands h(s, w);
    constexpr const char *list = "##sheetList", *body = "##sheetBody", *lanes = "##tlBody", *side = "##tlSide";
    using uidoc::UiDocument;
    // Two documents with the same sheet, clip and machine: what goes astray changes the other one.
    const struct {
        uidoc::TrackId fade{"play", "style:opacity"}, back{"play", "style:background-color"};
    } ids;
    const auto prepare = [&](UiDocument& d) {
        mason::ui::Clip clip = uidoc::create_clip("clip", 1);
        for (const double time : {0.25, 0.75}) {
            clip = uidoc::set_key(clip, ids.fade, time, mason::ui::Value(1.0));
            clip = uidoc::set_key(clip, ids.back, time, mason::ui::Value("#111111"));
        }
        CHECK(d.execute(uidoc::put_clip(clip)) && d.execute(uidoc::add_style_sheet("extra")) && d.execute(uidoc::add_rule("extra", ".panel", {{"border-radius", 1.0}})));
        CHECK(d.execute(uidoc::add_state_machine("states", false, "")));
        mason::ui::StateMachine m = d.archive().state_machines.at("states");
        m.transitions.push_back({.from = "*", .to = "normal", .clip = {}, .reduced = {}});
        CHECK(d.execute(uidoc::put_state_machine(m, "")));
    };
    const uidoc::UiDocumentPtr first = w.open_documents().active();
    prepare(*first);
    const uidoc::UiDocumentPtr second = w.open_documents().create(uidoc::Template::menu_screen, "menus:ui/second", "Second");
    prepare(*second);
    s.frames(3);
    w.open_documents().activate(first.get());
    s.frames(3);
    CHECK(w.open_documents().active() == first);
    const std::size_t made = h.steps();
    const auto taken_back = [&] {  // one step it was, of the first document
        CHECK(h.steps() == made + 1);
        first->history().undo();
        s.frames(2);
    };
    const auto click = [&](std::string_view in, const std::vector<std::string>& labels) {
        ImGuiID item = h.in(in, {});
        for (const std::string& l : labels) item = ImHashStr(l.c_str(), 0, item);
        const std::optional<ImVec2> at = h.reach(in, item);
        CHECK(at);
        if (at) s.click(*at);
    };
    const auto beside = [&] { s.click({ImGui::GetIO().DisplaySize.x / 2, ImGui::GetIO().DisplaySize.y - 4}); };  // the line at the bottom
    const auto rule = [&](const UiDocument& d, const char* sheet, std::size_t i) -> const mason::ui::Rule& { return d.archive().styles.at(sheet).rules[i]; };
    const auto radius = [&](const UiDocument& d, const char* sheet) { return *rule(d, sheet, 0).style.at("border-radius").number(); };
    const auto other_document = [&] {  // its tab is pressed, and that ends the typing
        const std::uint64_t untouched = second->revision();
        w.open_documents().activate(second.get());
        beside();
        CHECK(w.open_documents().active() == second && second->revision() == untouched);
        w.open_documents().activate(first.get());
        s.frames(3);
        CHECK(w.open_documents().active() == first);
    };

    // 1. Style sheets: a declaration, then another rule, another sheet, another element whose rules alone show, another panel, another document.
    h.show(uiw::StylesPanel::kTitle);
    const auto declare = [&] { h.fill(h.in(body, {"main#0", "##decl_main#0border-radius"}), "9", false); };
    declare();
    CHECK(radius(*first, "main") == 6 && h.steps() == made);
    click(body, {"main#1", "##sel"});
    CHECK(radius(*first, "main") == 9 && rule(*first, "main", 1).style.size() == 2 && ImGui::GetActiveID() == h.in(body, {"main#1", "##sel"}));
    h.leave();
    taken_back();
    declare();
    click(list, {"##shextra"});
    CHECK(radius(*first, "main") == 9 && radius(*first, "extra") == 1);
    CHECK(h.reach(body, h.in(body, {"extra#0", "##sel"})));  // that one shows now
    taken_back();
    h.press(list, {"##shmain"});
    declare();
    h.press(list, {"##shextra"});  // chosen while the field still has the keyboard, by keys
    beside();
    CHECK(radius(*first, "main") == 9 && radius(*first, "extra") == 1);
    taken_back();
    h.press(list, {"##shmain"});
    first->select({"panel"});
    s.frames(2);
    h.press(body, {"Only rules matching the selection"});
    declare();
    first->select({"title"});
    beside();
    CHECK(radius(*first, "main") == 9 && first->primary() == "title");
    taken_back();
    h.press(body, {"Only rules matching the selection"});
    declare();
    {
        const ImGuiTabBar* const tabs = ImGui::FindWindowByName(uiw::StylesPanel::kTitle)->DockNode->TabBar;
        const ImGuiTabItem* const tab = ImGui::TabBarFindTabByID(const_cast<ImGuiTabBar*>(tabs), ImGui::FindWindowByName(uiw::ScriptPanel::kTitle)->TabId);
        CHECK(tab);
        if (tab) s.click({tabs->BarRect.Min.x + tab->Offset + tab->Width / 2, tabs->BarRect.GetCenter().y});
    }
    CHECK(radius(*first, "main") == 9);
    taken_back();
    h.show(uiw::StylesPanel::kTitle);
    declare();
    other_document();
    CHECK(radius(*first, "main") == 9);
    taken_back();
    h.fill(h.in(body, {"main#0", "##sel"}), ".pane", false);
    other_document();
    CHECK(rule(*first, "main", 0).selector == ".pane");
    taken_back();
    h.fill(h.in(body, {"##var_main--accent"}), "#ABCDEF", false);
    other_document();
    CHECK(first->archive().styles.at("main").variables.at("--accent") == mason::ui::Value("#ABCDEF"));
    taken_back();

    // 2. The timeline: a key's value and time, then another key; it can be dragged on with the same press.
    h.show(uiw::TimelinePanel::kTitle);
    const auto at = [&](double time, int row) {
        const ImGuiWindow* const b = Session::window(lanes);
        const float left = b->DC.CursorStartPos.x + 220, width = b->ContentRegionRect.GetWidth() - 230;
        return ImVec2{left + static_cast<float>(time) * width, b->DC.CursorStartPos.y + 31 + 22 * static_cast<float>(row)};
    };
    const auto keys = [&](const UiDocument& d, const uidoc::TrackId& id) { return uidoc::track(d.archive().animations.at("clip"), id)->keys; };
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.02; };
    const auto chosen = [&] { return w.timeline().session(*first)->selection; };
    constexpr int kBack = 0, kFade = 1;  // tracks are kept by name
    const ImGuiID value = h.in(side, {"##tlkey"});
    s.click(at(0.25, kBack));
    h.fill(value, "#222222", false);
    CHECK(h.steps() == made);
    s.click(at(0.75, kBack));
    CHECK(keys(*first, ids.back)[0].value == mason::ui::Value("#222222") && keys(*first, ids.back)[1].value == mason::ui::Value("#111111"));
    CHECK(chosen().size() == 1 && near(chosen()[0].time, 0.75));
    taken_back();
    s.click(at(0.25, kBack));
    h.fill(value, "#333333", false);
    s.move(at(0.75, kFade));
    s.button(0, true);
    s.move(at(0.6, kFade));
    s.move(at(0.5, kFade));
    s.button(0, false);
    s.frames(2);
    CHECK(keys(*first, ids.back)[0].value == mason::ui::Value("#333333") && near(keys(*first, ids.fade)[1].time, 0.5) && keys(*first, ids.fade)[1].value == mason::ui::Value(1.0));
    CHECK(h.steps() == made + 2);
    first->history().undo();
    taken_back();
    s.click(at(0.25, kFade));
    h.fill(value, "0.5", false);
    s.click(at(0.75, kBack));
    CHECK(keys(*first, ids.fade)[0].value == mason::ui::Value(0.5) && keys(*first, ids.back)[1].value == mason::ui::Value("#111111"));
    taken_back();
    s.click(at(0.25, kFade));
    h.fill(h.in(side, {"time (s)##kt"}), "0.4", false);
    s.click(at(0.75, kFade));
    CHECK(near(keys(*first, ids.fade)[0].time, 0.4) && near(keys(*first, ids.fade)[1].time, 0.75) && chosen().size() == 1 && near(chosen()[0].time, 0.75));
    taken_back();
    s.click(at(0.25, kBack));
    h.fill(value, "#444444", false);
    other_document();
    CHECK(keys(*first, ids.back)[0].value == mason::ui::Value("#444444"));
    taken_back();
    h.fill(h.in(uiw::TimelinePanel::kTitle, {"s##duration"}), "3", false);
    other_document();
    CHECK(first->archive().animations.at("clip").duration == 3);
    taken_back();

    // 3. A state machine.
    const std::string node = "states  (manual)##mstates";
    h.press(side, {node});
    h.fill(h.in(side, {node, "##tbstates0"}), "0.5", false);
    other_document();
    CHECK(near(first->archive().state_machines.at("states").transitions[0].blend, 0.5));
    taken_back();
    w.open_documents().close_all();
    s.frames(3);
}
