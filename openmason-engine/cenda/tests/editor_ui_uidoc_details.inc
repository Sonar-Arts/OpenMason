// The Details panel of the UI workspace (OpenMason #210), worked with mouse and keys: every field, list and button of it at least once, and what it did to
// the document. The panel is alone in the window, on documents of a small project.

namespace {

namespace udoc = mason::editor::uidoc;
namespace uauthor = mason::ui::author;

class DetailsBench {
public:
    DetailsBench(Window& window, const fs::path& root)
        : window_(window.handle()), ui_(window.handle(), {}), project_([root] { return root; }, [this] { return &game_; }), open_(project_, root / "recovery") {
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        game_.host = host();
    }

    udoc::Documents& open() { return open_; }
    uiwork::Shared& shared() { return shared_; }
    udoc::UiDocument& doc() { return *open_.active(); }
    const mason::ui::Node& node(const char* id) { return *udoc::find(doc().root(), id); }
    int steps() { return static_cast<int>(doc().steps().undo_labels().size()); }

    void frames(int n = 2) {
        for (int i = 0; i < n; ++i) {
            ui_.begin_frame();
            shared_.begin_frame();
            if (udoc::Stage* const stage = shared_.stage()) {
                stage->sync();
                if (stage->screen()) stage->screen()->layout({1280, 720, 1, 1});
            }
            if (with_canvas) {  // before the panel, as in the workspace
                ImGui::SetNextWindowPos({580, 0});
                ImGui::SetNextWindowSize({1000, 900});
                canvas_.draw(0.016f);
            }
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({570, ImGui::GetIO().DisplaySize.y});
            panel_.draw();
            ui_.end_frame();
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }
    void choose(udoc::Keys keys) {
        doc().select(std::move(keys));
        frames(3);
    }

    // Items of the part that scrolls by their labels; of what is above it with `head`.
    static ImGuiID in(std::initializer_list<const char*> labels) { return Session::id("##details", labels); }
    static ImGuiID head(const char* label) { return ImHashStr(label, 0, ImGui::FindWindowByName(uiwork::DetailsPanel::kTitle)->ID); }
    void press(ImGuiID item) {
        CHECK(item != 0);
        ImGui::ActivateItemByID(item);
        frames(3);
    }
    void press(std::initializer_list<const char*> labels) { press(in(labels)); }
    static ImGuiWindow* popup() { return GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr; }
    void press_in_popup(const char* label) {
        ImGuiWindow* const w = popup();
        CHECK(w);
        press(w ? w->GetID(label) : 0);
    }
    void pick(std::initializer_list<const char*> list, const char* entry) {
        press(list);
        press_in_popup(entry);
        if (popup()) key(ImGuiKey_Escape);
    }
    // Types into a field, also one that is dragged else, and leaves it with Enter.
    void fill(ImGuiID item, const char* text) {
        ImGui::ActivateItemByID(item);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        frames(2);
        key(ImGuiKey_A, true);
        if (*text == '\0') key(ImGuiKey_Delete);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
        key(ImGuiKey_Enter);
    }
    void fill(std::initializer_list<const char*> labels, const char* text) { fill(in(labels), text); }
    void key(ImGuiKey k, bool ctrl = false) {
        ImGuiIO& io = ImGui::GetIO();
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(k, true);
        frames(1);
        io.AddKeyEvent(k, false);
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frames(2);
    }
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
        frames(2);
    }
    // Types into a field and leaves it there.
    void begin(ImGuiID item, const char* text) {
        ImGui::ActivateItemByID(item);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        frames(2);
        key(ImGuiKey_A, true);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }
    // An element on the canvas, in the corner at the right, where none lies over it.
    void click_on_canvas(const char* key) {
        const mason::ui::Rect r = shared_.element(key).rect();
        const auto& t = shared_.view()->transform;
        click({t.to_screen_x(r.x + r.width - 4), t.to_screen_y(r.y + 4)});
    }
    // The middle of an item: the keyboard goes there.
    ImVec2 place(ImGuiID item, bool scrolls = true) {
        ImGuiWindow* const w = scrolls ? Session::window("##details") : ImGui::FindWindowByName(uiwork::DetailsPanel::kTitle);
        ImGui::ActivateItemByID(item);
        frames(1);
        const ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[0]);
        CHECK(w->NavLastIds[0] == item || GImGui->NavId == item);
        key(ImGuiKey_Escape);
        return r.GetCenter();
    }
    void undo(int n = 1) {
        for (int i = 0; i < n; ++i) shared_.undo();
        frames(3);
    }

private:
    static std::shared_ptr<const uauthor::Host> host() {
        auto h = std::make_shared<uauthor::Host>();
        h->layout_semantics = {"flex-1"};
        h->host_apis = {{"demo:session", 2}, {"demo:audio", 1}};
        h->providers = {{"demo:icon", 3}};
        return h;
    }

    GLFWwindow* window_;
    Ui ui_;
    udoc::Game game_;
    udoc::ProjectContext project_;
    udoc::Documents open_;
    uiwork::Shared shared_{open_, {}};
    uiwork::DetailsPanel panel_{shared_};
    uiwork::DesignerPanel canvas_{shared_, {}};

public:
    bool with_canvas = false;
};

uauthor::Archive details_document(const char* json) {
    mason::ui::Findings findings;
    const auto v = uauthor::parse_json(json, "test", findings);
    CHECK(v && !findings.has_errors());
    return uauthor::archive_from(v.value_or(mason::ui::Value()));
}

constexpr const char* kCard = R"({
  "manifest": {"format": "omui", "schemaVersion": "1.0", "documentId": "demo:ui/components/card", "kind": "component", "displayName": "Card", "uiApi": 1, "layoutSemantics": "flex-1"},
  "document": {
    "root": {"id": "card", "type": "Box", "classes": ["card"], "children": [
      {"id": "heading", "type": "Label", "name": "heading", "classes": ["heading"], "props": {"text": "Card"}, "bindings": [{"target": "prop:text", "path": ".title"}]},
      {"id": "content", "type": "Box"}]},
    "styleSheets": ["card"],
    "component": {
      "params": [{"name": "title", "type": "string", "default": "Card"}, {"name": "count", "type": "int", "default": 3}, {"name": "ratio", "type": "number", "default": 0.5},
                 {"name": "isOpen", "type": "bool", "default": true}, {"name": "tint", "type": "color", "default": "#E8A33D"}, {"name": "icon", "type": "asset"},
                 {"name": "rows", "type": "list", "default": [1, 2]}],
      "events": [{"name": "pressed"}], "slots": [{"name": "content", "host": "content"}]}},
  "styles": {"card": {"id": "card", "variables": {"--card": "#2B2F38"}, "rules": [{"selector": ".heading", "style": {"color": "#FFFFFF", "font-size": 18}}]}}})";

constexpr const char* kScreen = R"({
  "manifest": {"format": "omui", "schemaVersion": "1.0", "documentId": "demo:ui/screens/panels", "kind": "screen", "displayName": "Panels", "uiApi": 1, "layoutSemantics": "flex-1",
               "hostApis": [{"id": "demo:session", "version": 1}]},
  "document": {
    "root": {"id": "root", "type": "Box", "style": {"width": "100%", "height": "100%", "flex-direction": "column"}, "children": [
      {"id": "title", "name": "title", "type": "Label", "classes": ["big"], "props": {"text": "Hello"}, "style": {"color": "#FFE9B0", "text-align": "center"},
       "bindings": [{"target": "prop:text", "path": "session.mode", "converter": "upper"}]},
      {"id": "red", "name": "red", "type": "Box", "style": {"position": "absolute", "left": 20, "top": 30, "width": 120, "height": 80}},
      {"id": "green", "name": "green", "type": "Box", "style": {"position": "absolute", "left": 180, "top": 30, "width": 90, "height": 80}},
      {"id": "crest", "name": "crest", "type": "Image", "style": {"width": 48, "height": 48}},
      {"id": "field", "name": "field", "type": "TextField", "props": {"text": "Steve"}},
      {"id": "one", "name": "one", "type": "Instance", "style": {"width": 240}, "instance": {"component": "demo:ui/components/card", "params": {"title": "First"},
       "overrides": [{"target": "heading", "style": {"color": "#60C0FF"}, "addClasses": ["loud"]}], "slots": {"content": [{"id": "inside", "type": "Label"}]}}}]},
    "styleSheets": ["main"]},
  "styles": {"main": {"id": "main", "variables": {"--accent": "#E8A33D"}, "rules": [{"selector": ".big", "style": {"font-size": 24, "color": "#808080"}}]}}})";

using Style = mason::ui::Value;
const Style* styled(const mason::ui::Node& n, const char* property) {
    const auto it = n.style.find(property);
    return it == n.style.end() ? nullptr : &it->second;
}
bool styled(const mason::ui::Node& n, const char* property, const Style& value) { return styled(n, property) != nullptr && *styled(n, property) == value; }

}  // namespace

void uidoc_details(const AppPaths& paths, Window& window) {
    const fs::path root = paths.data / "details", ui_folder = root / "UI/demo/ui";
    CHECK(write_file(ui_folder / "components/card.omui", uauthor::write_omui(details_document(kCard))));
    CHECK(write_file(ui_folder / "images/dot.png", *read_file(fs::path(MASON_EDITOR_FIXTURES) / "fx/dot.png")));
    int width = 0, height = 0;
    glfwGetWindowSize(window.handle(), &width, &height);
    glfwSetWindowSize(window.handle(), 800, 6000);  // what is out of sight cannot be pressed
    DetailsBench b(window, root);

    // 1. Nothing open; then a document with nothing chosen: its own settings and the contracts with its host.
    b.frames(3);
    {
        uauthor::Archive a = details_document(kScreen);
        for (const uauthor::Dependency& row : b.open().project().component_rows("demo:ui/components/card")) a.dependencies.rows.push_back(row);
        CHECK(!a.dependencies.rows.empty());
        CHECK(write_file(ui_folder / "screens/panels.omui", uauthor::write_omui(a)));
    }
    const auto opened = b.open().open(ui_folder / "screens/panels.omui");
    CHECK(opened.document && opened.error.empty());
    b.frames(4);
    CHECK(b.shared().screen() && b.shared().element("one/heading"));
    b.fill(DetailsBench::head("##docName"), "All Panels");
    CHECK(b.doc().archive().manifest.display_name == "All Panels" && b.steps() == 1);
    b.press(DetailsBench::head("+ host API##addHostApi"));
    b.press_in_popup("demo:audio v1");
    b.press(DetailsBench::head("+ provider##addProvider"));
    b.press_in_popup("demo:icon v3");
    CHECK(b.doc().archive().manifest.host_apis.size() == 2 && b.doc().archive().manifest.providers.at(0).version == 3);
    b.press(DetailsBench::head("x##hostdemo:icon"));
    b.press(DetailsBench::head("x##hostdemo:session"));
    CHECK(b.doc().archive().manifest.host_apis.size() == 1 && b.doc().archive().manifest.host_apis[0].id == "demo:audio" && b.doc().archive().manifest.providers.empty());
    b.undo(5);

    // 2. The head: name, id, classes.
    b.choose({"title"});
    b.fill(DetailsBench::head("##elName"), "headline");
    CHECK(b.node("title").name == "headline");
    b.fill(DetailsBench::head("##addClass"), ".wide");
    CHECK(b.node("title").classes == (std::vector<std::string>{"big", "wide"}));
    const ImGuiWindow* const outer = ImGui::FindWindowByName(uiwork::DetailsPanel::kTitle);
    const float line = ImGui::GetTextLineHeight(), field = ImGui::GetFrameHeight(), chips = outer->DC.CursorStartPos.y + field * 1.6f + 6, left = outer->DC.CursorStartPos.x;
    b.click({left + ImGui::CalcTextSize(".big").x + 14 + line / 2, chips + (line + 6) / 2});  // its cross
    CHECK(b.node("title").classes == std::vector<std::string>{"wide"});
    b.click({left + field * 1.6f + 8 + 20, outer->DC.CursorStartPos.y + field + 2 + line / 2});
    CHECK(std::string_view(ImGui::GetClipboardText()) == "title");
    b.undo(3);

    // 3. Lengths: typed, another unit, dragged as one step, reset.
    b.choose({"red"});
    b.fill({"##st_width"}, "200");
    CHECK(styled(b.node("red"), "width", 200));
    b.pick({"px##unitst_width"}, "%");
    CHECK(styled(b.node("red"), "width", "200%"));
    b.pick({"%##unitst_width"}, "auto");
    CHECK(styled(b.node("red"), "width", "auto"));
    b.pick({"auto##unitst_width"}, "px");
    CHECK(styled(b.node("red"), "width", 0));
    b.press({"##reset_width"});
    CHECK(!styled(b.node("red"), "width") && b.doc().steps().undo_label() == "Reset width");
    b.undo(5);
    CHECK(styled(b.node("red"), "width", 120) && b.steps() == 0);
    const ImVec2 at = b.place(DetailsBench::in({"##st_left"}));
    b.move(at);
    b.button(0, true);
    for (int i = 1; i <= 6; ++i) b.move({at.x + static_cast<float>(i) * 5, at.y});
    b.button(0, false);
    CHECK(b.steps() == 1 && !styled(b.node("red"), "left", 20));
    b.undo();

    // Its position, the flex settings of what it holds and its own, the box.
    b.press({"pos_0"});
    CHECK(styled(b.node("red"), "position", "relative") && b.doc().steps().undo_label() == "Make relative");
    b.press({"pos_1"});
    CHECK(styled(b.node("red"), "position", "absolute") && b.doc().steps().undo_label() == "Make absolute");
    b.press({"##reset_position"});
    CHECK(!styled(b.node("red"), "position"));
    b.undo(3);
    b.fill({"##st_-sb-layer"}, "3");
    b.press({"seg_flex-direction_0"});
    b.press({"seg_justify-content_3"});
    b.press({"seg_align-items_1"});
    b.press({"seg_align-self_4"});
    b.pick({"##st_flex-wrap"}, "wrap");
    b.pick({"##st_align-content"}, "center");
    b.fill({"##st_flex-grow"}, "2.5");
    for (const auto& [property, value] : {std::pair<const char*, Style>{"-sb-layer", 3}, {"flex-direction", "row"}, {"justify-content", "space-between"}, {"align-items", "center"},
                                          {"align-self", "stretch"}, {"flex-wrap", "wrap"}, {"align-content", "center"}, {"flex-grow", 2.5}}) {
        CHECK(styled(b.node("red"), property, value));
    }
    b.pick({"##st_flex-wrap"}, "(unset)");
    CHECK(!styled(b.node("red"), "flex-wrap"));
    for (const char* side : {"margin-top", "margin-bottom", "margin-left", "margin-right", "padding-top", "padding-bottom", "padding-left", "padding-right"}) {
        b.fill({("##bm_" + std::string(side)).c_str()}, "7");
        CHECK(styled(b.node("red"), side, 7));
    }
    b.click(b.place(DetailsBench::in({"##bm_margin-top"})), 1);
    CHECK(!styled(b.node("red"), "margin-top") && b.doc().steps().undo_label() == "Reset margin-top");
    b.undo(18);
    CHECK(b.steps() == 0);

    // 4. Looks: a colour as text, from the picker, as a variable; a slider, a list.
    b.fill({"##st_background-color"}, "102030");
    CHECK(styled(b.node("red"), "background-color", "#102030"));
    b.press({"$##tokst_background-color"});
    b.press_in_popup("--accent");
    CHECK(styled(b.node("red"), "background-color", "var(--accent)"));
    b.fill({"##st_background-color"}, "");
    CHECK(!styled(b.node("red"), "background-color"));
    b.press({"##swst_border-color"});
    CHECK(DetailsBench::popup());
    b.key(ImGuiKey_Escape);
    b.fill({"##st_opacity"}, "0.25");
    CHECK(styled(b.node("red"), "opacity", 0.25));
    b.pick({"##st_overflow"}, "hidden");
    CHECK(styled(b.node("red"), "overflow", "hidden"));
    b.undo(b.steps());

    // 5. Two at once: what differs shows as mixed, and an edit goes to both.
    b.choose({"red", "green"});
    b.fill({"##st_left"}, "50");
    CHECK(styled(b.node("red"), "left", 50) && styled(b.node("green"), "left", 50) && b.steps() == 1);
    b.press({"##reset_top"});
    CHECK(!styled(b.node("red"), "top") && !styled(b.node("green"), "top") && b.steps() == 2);
    b.undo(2);
    b.choose({"red", "title"});  // of different types

    // 6. An image: a file of the project becomes a dependency first; a sheet is made of it.
    b.choose({"crest"});
    b.press({"...##imgpr_source"});
    b.press_in_popup("Add from Project");
    b.press_in_popup("UI/demo/ui/images/dot.png  [image]");
    const auto source = [&] {
        const auto it = b.node("crest").props.find("source");
        return it == b.node("crest").props.end() || it->second.string() == nullptr ? std::string() : *it->second.string();
    };
    CHECK(source() == "demo:ui/images/dot" && b.steps() == 2 && b.doc().archive().dependencies.find("demo:ui/images/dot"));
    b.key(ImGuiKey_Escape);
    b.choose({"crest"});
    b.press({"Edit Texture##demo:ui/images/dot"});
    CHECK(!b.doc().message.empty());
    b.press({"Slice into Sprites##demo:ui/images/dot"});
    CHECK(b.shared().edit_sheet == "demo:ui/images/dot_sprites" && fs::exists(ui_folder / "images/dot_sprites.sprites.json"));
    b.fill({"##pr_source"}, "demo:ui/images/dot_sprites#gone");
    b.press({"Edit Sprites##demo:ui/images/dot_sprites#gone"});
    CHECK(b.shared().edit_sheet == "demo:ui/images/dot_sprites#gone");
    b.press({"...##imgpr_source"});
    b.press_in_popup("demo:ui/images/dot");
    CHECK(source() == "demo:ui/images/dot");
    b.press({"...##imgpr_source"});
    b.press_in_popup("none");
    CHECK(source() == "none");
    b.undo(b.steps());

    // 7. Properties of a widget, those for input in a section of their own, and the search that opens it.
    b.choose({"field"});
    b.fill({"##pr_text"}, "Alex");
    b.fill({"##pr_maxLength"}, "12");
    b.press({"Interaction & Accessibility"});
    b.press({"##pr_focusable"});
    b.fill({"##pr_tooltip"}, "Your name");
    const auto prop = [&](const char* id, const char* name) {
        const auto it = b.node(id).props.find(name);
        return it == b.node(id).props.end() ? Style() : it->second;
    };
    CHECK(prop("field", "text") == Style("Alex") && prop("field", "maxLength") == Style(12) && prop("field", "focusable").boolean() && prop("field", "tooltip") == Style("Your name"));
    b.press({"##reset_text"});
    CHECK(prop("field", "text").is_null());
    b.undo(b.steps());
    b.fill(DetailsBench::head("##detailsSearch"), "pad");
    CHECK(GImGui->Tables.GetByKey(DetailsBench::in({"##computed"})));  // all sections are open now
    b.press(DetailsBench::head("##detailsSearch_clear"));

    // 8. Bindings.
    b.choose({"title"});
    b.fill({"##dataSource"}, "session");
    CHECK(b.node("title").data_source == "session");
    const auto bindings = [&]() -> const std::vector<mason::ui::Binding>& { return b.node("title").bindings; };
    b.press({"##bindings", "##modeprop:text"});
    b.press_in_popup("once");
    CHECK(bindings()[0].mode == mason::ui::BindingMode::kOnce && bindings()[0].converter == "upper");
    b.pick({"##bindTarget"}, "class:big");
    b.fill({"##bindPath"}, " .hosting ");
    b.press({"##addBinding"});
    CHECK(bindings().size() == 2 && udoc::binding(b.node("title"), "class:big")->path == ".hosting");
    b.press({"##bindings", "##unbindprop:text"});
    CHECK(bindings().size() == 1);
    b.undo(b.steps());

    // 9. The style as it is written, and as it came out: with a way to the rule. The search has opened both.
    b.fill({"##inline", "##raw_color"}, "#112233");
    CHECK(styled(b.node("title"), "color", "#112233"));
    b.press({"##inline", "##rmcolor"});
    CHECK(!styled(b.node("title"), "color"));
    b.pick({"##newProp"}, "opacity");
    b.fill({"##newValue"}, "wide");
    CHECK(!styled(b.node("title"), "opacity"));
    b.fill({"##newValue"}, "0.5");
    CHECK(styled(b.node("title"), "opacity", 0.5));
    b.undo(b.steps());
    b.press({"##computed", ".big##cmpfont-size"});
    CHECK(b.shared().jump_sheet.ends_with("main") && b.shared().jump_rule == 0 && b.shared().focus == uiwork::StylesPanel::kTitle);

    // 10. An instance: its parameters, and what it overrides.
    b.choose({"one"});
    const auto use = [&]() -> const mason::ui::ComponentUse& { return *b.node("one").instance; };
    b.fill({"##par_title"}, "Second");
    b.fill({"##par_count"}, "9");
    b.fill({"##par_ratio"}, "0.75");
    b.press({"##par_isOpen"});
    b.fill({"##par_tint"}, "#010203");
    b.fill({"##par_rows"}, "[3, 4, 5]");
    CHECK(use().params.at("title") == Style("Second") && use().params.at("count") == Style(9) && use().params.at("ratio") == Style(0.75) && use().params.at("isOpen") == Style(false) &&
          use().params.at("tint") == Style("#010203") && use().params.at("rows").array()->size() == 3);
    b.fill({"##par_rows"}, "[3, 4");  // not JSON: it stays
    CHECK(use().params.at("rows").array()->size() == 3);
    b.press({"##reset_title"});
    CHECK(!use().params.contains("title"));
    b.undo(b.steps());
    b.press({"heading:  1 style, classes##ovheading"});
    CHECK(b.doc().selection() == udoc::Keys{"one/heading"});

    // 11. Inside the component every edit is an override.
    b.fill({"##st_font-size"}, "30");
    b.fill({"##pr_text"}, "Deep");
    CHECK(use().overrides.size() == 1 && use().overrides[0].style.at("font-size") == Style(30) && use().overrides[0].props.at("text") == Style("Deep"));
    b.fill(DetailsBench::head("##addClass"), "tall");
    CHECK(use().overrides[0].add_classes == (std::vector<std::string>{"loud", "tall"}));
    b.press({"##reset_color"});
    CHECK(!use().overrides[0].style.contains("color") && b.doc().steps().undo_label() == "Reset color");
    b.press({"Reset All to Component Source"});
    CHECK(use().overrides.empty());
    b.undo(b.steps());
    b.choose({"one"});
    b.press({"Reset##ovheading"});
    CHECK(use().overrides.empty());
    b.undo();
    b.press({"Open Component"});
    CHECK(b.open().all().size() == 2 && b.doc().archive().manifest.is_component);
    b.frames(3);  // its contract

    // 12. What is typed belongs to what was chosen then, also when a click on another element ends it. The click chooses at once.
    b.open().activate(opened.document.get());
    b.shared().gpu = false;
    b.with_canvas = true;
    glfwSetWindowSize(window.handle(), 1600, 6000);
    b.frames(4);
    b.undo(b.steps());
    const auto leave = [&](const char* chosen, ImGuiID (*item)(), const char* text, const char* next) {
        b.choose({chosen});
        const int before = b.steps();
        b.begin(item(), text);
        CHECK(b.steps() == before);
        b.click_on_canvas(next);
        CHECK(b.doc().selection() == udoc::Keys{next} && b.steps() == before + 1);
    };
    const udoc::NodePtr whole = b.doc().archive().document.root;
    const auto only = [&](const char* id) {  // nothing else has changed
        for (const char* other : {"title", "red", "green", "one"}) CHECK(std::string_view(other) == id || udoc::find(whole, other) == udoc::find(b.doc().archive().document.root, other));
        b.undo();
    };
    leave("green", [] { return DetailsBench::head("##elName"); }, "meadow", "red");
    CHECK(b.node("green").name == "meadow" && b.node("red").name == "red");
    only("green");
    leave("title", [] { return DetailsBench::in({"##pr_text"}); }, "Bye", "red");
    CHECK(prop("title", "text") == Style("Bye"));
    only("title");
    leave("green", [] { return DetailsBench::in({"##st_background-color"}); }, "#00FF00", "red");
    CHECK(styled(b.node("green"), "background-color", "#00FF00"));
    only("green");
    leave("green", [] { return DetailsBench::in({"##st_width"}); }, "77", "red");
    CHECK(styled(b.node("green"), "width", 77));
    only("green");
    leave("title", [] { return DetailsBench::in({"##inline", "##raw_text-align"}); }, "right", "red");
    CHECK(styled(b.node("title"), "text-align", "right"));
    only("title");
    leave("title", [] { return DetailsBench::in({"##dataSource"}); }, "session", "green");
    CHECK(b.node("title").data_source == "session");
    only("title");
    leave("one", [] { return DetailsBench::in({"##par_title"}); }, "Third", "red");
    CHECK(use().params.at("title") == Style("Third"));
    only("one");
    // Inside a component, and of several.
    leave("one/heading", [] { return DetailsBench::in({"##pr_text"}); }, "Deep", "red");
    CHECK(use().overrides[0].props.at("text") == Style("Deep") && !b.node("red").props.contains("text"));
    only("one");
    b.choose({"red", "green"});
    b.begin(DetailsBench::in({"##st_height"}), "55");
    b.click_on_canvas("title");
    CHECK(styled(b.node("red"), "height", 55) && styled(b.node("green"), "height", 55) && !styled(b.node("title"), "height"));
    b.undo();

    // The other document comes to the front while something is typed: the text goes where it was meant to, and the other one stays there.
    const auto& all = b.open().all();
    const udoc::UiDocumentPtr card = all[0] == opened.document ? all[1] : all[0];
    const auto switched = [&](ImGuiID item, const char* text) {
        const std::uint64_t untouched = card->revision();
        b.begin(item, text);
        b.open().activate(card.get());
        b.click({1500, 1500});  // beside everything
        CHECK(b.open().active() == card && card->revision() == untouched);
        b.open().activate(opened.document.get());
        b.frames(3);
    };
    b.choose({"green"});
    switched(DetailsBench::head("##elName"), "meadow");
    CHECK(b.node("green").name == "meadow");
    b.choose({});
    switched(DetailsBench::head("##docName"), "Other");
    CHECK(b.doc().archive().manifest.display_name == "Other" && card->archive().manifest.display_name == "Card");
    glfwSetWindowSize(window.handle(), width, height);
}
