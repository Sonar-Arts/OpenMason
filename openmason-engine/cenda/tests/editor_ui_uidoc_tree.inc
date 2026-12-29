// The lists of the UI workspace (OpenMason #210) - palette, files and dependencies, hierarchy with the menu of elements, history, diagnostics - and its
// dialogs, worked through their windows: every button, field, menu entry, key and drag at least once. What the edits do in detail is compared with
// the Java editor in the tests of uidoc/.

namespace {

// Hands for the lists: an item is found by its labels and worked with the mouse, where it is.
class ListHands {
public:
    ListHands(Session& s, UiWorkspace& w) : s_(s), w_(w) {}

    uidoc::UiDocument& doc() const { return *w_.shared().doc(); }
    uiwork::Shared& shared() const { return w_.shared(); }
    const mason::ui::Node* node(const std::string& id) const { return uidoc::find(doc().root(), id); }

    static ImGuiWindow* popup() { return GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr; }
    static ImGuiID below(ImGuiID at, std::initializer_list<const char*> labels) {
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        return at;
    }
    void show(const char* panel) {
        ImGui::SetWindowFocus(panel);
        s_.frames(2);
    }
    // ImGui notes where the item is that the keyboard would go to.
    ImRect place(ImGuiWindow* w, ImGuiID item) {
        CHECK(w);
        if (w == nullptr) return {};
        ImGui::SetNavWindow(w);
        GImGui->NavId = item;
        w->NavRectRel[0] = {};
        s_.frames(1);
        const ImRect found = w->NavRectRel[0];
        CHECK(found.GetWidth() > 0);
        return ImGui::WindowRectRelToAbs(w, found);
    }
    ImRect place(const char* window, std::initializer_list<const char*> labels) { return place(Session::window(window), below(Session::window(window) ? Session::window(window)->ID : 0, labels)); }
    // Buttons one does not see are none of the keyboard's: they are where the mouse finds them.
    ImVec2 find(const char* window, const std::string& item) {
        const ImGuiWindow* const w = Session::window(window);
        CHECK(w);
        if (w == nullptr) return {};
        const ImGuiID wanted = below(w->ID, {item.c_str()});
        const ImRect r = w->InnerClipRect;
        for (float y = r.Min.y + 3; y < r.Max.y; y += 8) {
            const ImVec2 at{r.Min.x + r.GetWidth() / 3, y};
            s_.move(at);
            if (GImGui->HoveredId == wanted) return at;
        }
        std::fprintf(stderr, "no %s\n", item.c_str());
        CHECK(false);
        return {};
    }
    ImRect row(const std::string& key) {
        s_.frames(1);
        const ImGuiWindow* const w = Session::window("##hierRows");
        const auto rows = uidoc::hierarchy(doc(), *shared().view(), shared().screen(), searched);
        const auto at = std::ranges::find(rows, key, &uidoc::HierarchyRow::key);
        CHECK(w && at != rows.end());
        if (w == nullptr) return {};
        const float h = ImGui::GetTextLineHeight() + 8, y = w->DC.CursorStartPos.y + static_cast<float>(at - rows.begin()) * h;
        return {{w->WorkRect.Min.x, y}, {w->WorkRect.Max.x, y + h}};
    }
    // By the cross at the end of the field, while that has the keyboard or not.
    void clear(const char* panel, const char* field) {
        const ImRect r = place(panel, {field});
        s_.click({r.Max.x - r.GetHeight() / 2, r.GetCenter().y});
    }
    std::string searched;  // what the hierarchy looks for
    void click(const char* window, std::initializer_list<const char*> labels) { s_.click(place(window, labels).GetCenter()); }
    void click_row(const std::string& key, ImGuiKey with = ImGuiKey_None) {
        const ImVec2 at = row(key).GetCenter();
        if (with != ImGuiKey_None) ImGui::GetIO().AddKeyEvent(with, true);
        s_.click(at);
        if (with != ImGuiKey_None) ImGui::GetIO().AddKeyEvent(with, false);
        s_.frames(1);
    }
    // An entry of the menu that is open, through its submenus.
    void choose(std::initializer_list<const char*> path) {
        for (const char* label : path) {
            ImGuiWindow* const menu = popup();
            CHECK(menu);
            if (menu == nullptr) return;
            s_.click(place(menu, below(menu->ID, {label})).GetCenter());
        }
        s_.frames(2);
    }
    void row_menu(const std::string& key, std::initializer_list<const char*> path) {
        s_.click(row(key).GetCenter(), 1);
        choose(path);
        CHECK(popup() == nullptr);
    }
    void drag(ImVec2 from, ImVec2 to) {
        s_.move(from);
        s_.frames(1);
        s_.button(0, true);
        s_.move({from.x + 8, from.y + 8});
        s_.move(to);
        s_.frames(2);
        s_.button(0, false);
        s_.frames(2);
    }
    // Types over what is in the field that has the keyboard.
    void type_over(const char* text) {
        s_.key(ImGuiKey_A, true);
        s_.type(text);
    }
    void fill(const char* window, std::initializer_list<const char*> labels, const char* text) {
        s_.press(window, labels);
        type_over(text);
    }
    // At the right end of a row, from the right: the lock, then the eye.
    void mark(const std::string& key, int which) {
        const ImRect r = row(key);
        const float s = r.GetHeight() - 10;
        const ImVec2 at{r.Max.x - 4 - s / 2 - 4 - static_cast<float>(which) * (s + 6), r.GetCenter().y};
        s_.click(at);
    }

private:
    Session& s_;
    UiWorkspace& w_;
};

// A game with a folder for its UI, and a project with two components and a texture.
struct ListWorld {
    explicit ListWorld(const fs::path& folder) : paths{folder / "config", folder / "data"}, root(paths.projects() / "Screens"), game(folder / "game") {
        const fs::path plugin = folder / "plugins/demo";
        CHECK(write_file(plugin / "plugin.json", R"({"id": "demo", "name": "Demo", "version": "1.0", "api": "1.4", "contributes": {
            "preferencePages": [{"id": "demo", "title": "Demo", "schema": {"type": "object", "properties": {"resources": {"type": "string"}}}}],
            "gameTargets": [{"id": "demo", "name": "Demo", "namespace": "demo", "uiContent": "ui", "resources": {"setting": {"page": "demo", "key": "resources"}}}],
            "uiHosts": [{"id": "demo.ui", "target": "demo", "host": "host.json", "fixture": "ui/fixture.json"}]}})"));
        CHECK(write_file(plugin / "host.json", R"({"uiApi": 1, "layoutSemantics": ["flex-1"], "hostApis": {}, "providers": {}})"));
        CHECK(write_file(game / "ui/fixture.json", "{}") && write_file(paths.plugin_settings() / "demo.properties", "resources=" + game.generic_string() + "\n"));
        ProjectSession made;
        std::string error;
        made.set_target("demo");
        CHECK(made.save_as(root / "Screens.omp", "Screens", &error));
        CHECK(write_file(root / "UI/demo/ui/textures/puff.omt", *read_file(fs::path(MASON_EDITOR_FIXTURES) / "fx/puff.omt")));
        CHECK(write_file(root / "UI/demo/ui/scripts/common.lua", "return {}\n") && write_file(root / "UI/demo/ui/broken.omui", "no archive"));
        uidoc::ProjectContext project([this] { return root; });
        uidoc::Documents documents(project, folder / "none");
        const uidoc::UiDocumentPtr card = documents.create(uidoc::Template::blank_component, "demo:ui/components/card", "Card");
        CHECK(card->execute(uidoc::create_node("Label", uidoc::end_of("root"), [](mason::ui::Node& n) { n.name = "heading"; })) && card->execute(uidoc::set_component_slot("body", "root")));
        heading = "/" + card->primary();
        CHECK(documents.save(*card).empty());
        const uidoc::UiDocumentPtr start = documents.create(uidoc::Template::menu_screen, "demo:ui/screens/start", "Start");
        CHECK(documents.save(*start).empty());
    }
    AppPaths paths;
    fs::path root, game;
    std::string heading;  // of the label in the card, behind the id of an instance
};

void ui_files(Session& s, ListHands& h, const ListWorld& world) {
    using uiwork::AssetsPanel;
    using uidoc::ProjectContext;
    UiWorkspace& w = s.editor.ui_documents();
    const std::string start = to_utf8(normalized(world.root / "UI/demo/ui/screens/start.omui")), card = to_utf8(normalized(world.root / "UI/demo/ui/components/card.omui"));
    h.show(AssetsPanel::kTitle);
    CHECK(w.shared().project.entries().size() == 4);  // two documents, the script, and the one that cannot be read
    const auto entry = [&](const std::string& file) { return h.find("##assetList", "##ent" + file); };
    s.double_click(entry(start));
    CHECK(w.shared().doc() && h.doc().title() == "Start");
    h.show(AssetsPanel::kTitle);
    s.click(entry(card), 1);
    h.choose({"Open"});
    CHECK(w.open_documents().all().size() == 2 && h.doc().title() == "Card");
    h.show(AssetsPanel::kTitle);
    s.click(entry(card), 1);
    h.choose({"Copy Path"});
    CHECK(std::string(ImGui::GetClipboardText()) == "UI/demo/ui/components/card.omui");
    s.double_click(entry(start));
    CHECK(w.open_documents().all().size() == 2 && h.doc().title() == "Start");
    h.show(AssetsPanel::kTitle);
    s.click(entry(card), 1);
    h.choose({"Place in Current Document"});
    CHECK(h.node(h.doc().primary())->instance && h.doc().archive().dependencies.find("demo:ui/components/card"));

    // What is looked for shows, and what came meanwhile.
    s.press(AssetsPanel::kTitle, {"##assetTabs", "Project", "##assetSearch"});
    h.type_over("card");
    s.frames(2);
    CHECK(Session::window("##assetList")->ContentSize.y < ImGui::GetTextLineHeight() * 5);  // a caption and one file
    entry(card);
    s.press(AssetsPanel::kTitle, {"##assetTabs", "Project", "##assetSearch"});
    s.key(ImGuiKey_A, true);
    s.key(ImGuiKey_Backspace);
    CHECK(write_file(world.root / "UI/demo/ui/scripts/other.lua", "return {}\n"));
    s.press(AssetsPanel::kTitle, {"##assetTabs", "Project", "Refresh"});
    CHECK(w.shared().project.entries().size() == 5);
    s.press(AssetsPanel::kTitle, {"##assetTabs", "Project", "Import SBUI..."});
    CHECK(GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);
    h.show(AssetsPanel::kTitle);
    s.press(AssetsPanel::kTitle, {"##assetTabs", "Project", "+ New"});
    CHECK(Session::popup("New UI Document##uiNew"));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup("New UI Document##uiNew"));
}

void ui_dependencies(Session& s, ListHands& h, const ListWorld& world) {
    using uiwork::AssetsPanel;
    const std::string card = "demo:ui/components/card", texture = "demo:ui/textures/puff";
    const auto row = [&](const std::string& id) { return h.doc().archive().dependencies.find(id); };
    const std::vector<uidoc::ProjectImage> images = uidoc::project_images(h.shared().project);
    CHECK(images.size() == 1 && images[0].id == texture && h.shared().run(uidoc::add_image(h.shared().project, images[0])));
    h.show(AssetsPanel::kTitle);
    s.click(h.place(AssetsPanel::kTitle, {"##assetTabs", "Dependencies"}).GetCenter());
    const auto act = [&](const std::string& id, std::initializer_list<const char*> path) {
        h.show(AssetsPanel::kTitle);
        const auto& rows = h.doc().archive().dependencies.rows;
        const auto index = std::ranges::find(rows, id, &uidoc::author::Dependency::id) - rows.begin();
        const ImGuiWindow* const panel = Session::window(AssetsPanel::kTitle);
        const ImGuiTable* const table = ImGui::TableFindByID(h.below(panel->ID, {"##assetTabs", "Dependencies", "##deps"}));
        CHECK(table);
        if (table == nullptr) return;
        const float row_height = ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2;
        s.click({table->WorkRect.Max.x - ImGui::GetFrameHeight() / 2 - ImGui::GetStyle().CellPadding.x, table->OuterRect.Max.y - row_height * (static_cast<float>(rows.end() - rows.begin() - index) - 0.5f)});
        h.choose(path);
    };
    act(card, {"Embed Snapshot"});
    CHECK(row(card)->embedded());
    act(card, {"Refresh Snapshot from Project"});
    CHECK(row(card)->embedded() && h.doc().message.empty());
    act(card, {"Extract to Project", "Fail on a different copy"});
    CHECK(!row(card)->embedded());
    h.doc().history().undo();
    act(card, {"Extract to Project", "Keep the project's copy if different"});
    CHECK(!row(card)->embedded());
    h.doc().history().undo();
    act(card, {"Extract to Project", "Replace the project's copy"});
    CHECK(!row(card)->embedded());

    act(texture, {"Copy Id"});
    CHECK(ImGui::GetClipboardText() == texture);
    act(texture, {"Relink to Project File..."});
    CHECK(write_file(world.root / "UI/demo/ui/textures/other.omt", *read_file(world.root / "UI/demo/ui/textures/puff.omt")));
    const auto below_table = [&](const char* label) { s.press(AssetsPanel::kTitle, {"##assetTabs", "Dependencies", label}); };
    below_table("##relink");
    h.type_over("UI/demo/ui/textures/other.omt");
    below_table("Relink");
    CHECK(row(texture)->source_hint == "UI/demo/ui/textures/other.omt");
    act(texture, {"Relink to Project File..."});
    below_table("Cancel");
    CHECK(row(texture)->source_hint == "UI/demo/ui/textures/other.omt");

    // The file is another one now: the row says so until that is accepted.
    CHECK(write_file(world.root / "UI/demo/ui/textures/other.omt", *read_file(fs::path(MASON_EDITOR_FIXTURES) / "fx/dot.png")));
    h.shared().files_changed({});
    const std::string recorded = row(texture)->sha256;
    act(texture, {"Accept Current Version"});
    CHECK(row(texture)->sha256 != recorded);

    std::string opened;
    const auto before = std::exchange(h.shared().open_texture, [&](const fs::path& file) { return opened = to_utf8(file.filename()), std::string(); });
    act(texture, {"Edit Texture"});
    h.shared().open_texture = before;
    CHECK(opened == "other.omt" || !h.doc().message.empty());
    act(texture, {"Slice into Sprites..."});
    CHECK(row(texture + "_sprites") && fs::exists(world.root / "UI/demo/ui/textures/puff_sprites.sprites.json"));
    act(texture + "_sprites", {"Edit Sprites"});
    s.click(h.place(AssetsPanel::kTitle, {"##assetTabs", "Project"}).GetCenter());
}

void ui_palette(Session& s, ListHands& h) {
    using uiwork::PalettePanel;
    h.show(PalettePanel::kTitle);
    const auto item = [&](const char* payload) { return h.find("##paletteList", std::string("##pal_") + payload); };
    const auto item_named = [&](const char* name) { return h.find("##paletteList", name); };
    h.doc().select({"panel"});
    s.move(item("widget:ScrollView"));
    s.frames(40, 0.05f);
    CHECK(Session::window("##Tooltip_"));
    s.double_click(item("widget:Label"));
    const std::string label = h.doc().primary();
    CHECK(h.node(label)->type == "Label" && uidoc::locate(h.doc().root(), label)->parent == "panel");
    // Onto an element, and behind everything else.
    h.drag(item("widget:Box"), h.row("panel").GetCenter());
    const std::string box = h.doc().primary();
    CHECK(h.node(box)->type == "Box" && uidoc::locate(h.doc().root(), box)->parent == "panel");
    h.drag(item("component:demo:ui/components/card"), h.row("root").GetCenter());
    CHECK(h.node(h.doc().primary())->instance && uidoc::locate(h.doc().root(), h.doc().primary())->parent == "root");
    for (int i = 0; i < 3; i++) h.doc().history().undo();

    h.fill(PalettePanel::kTitle, {"##paletteSearch"}, "scroll");
    s.frames(2);
    const float found = Session::window("##paletteList")->ContentSize.y;
    h.clear(PalettePanel::kTitle, "##paletteSearch");
    CHECK(Session::window("##paletteList")->ContentSize.y > found && !ImGui::GetIO().WantTextInput);
    h.fill(PalettePanel::kTitle, {"##paletteSearch"}, "scroll");
    s.key(ImGuiKey_Enter);  // now without the keyboard
    h.clear(PalettePanel::kTitle, "##paletteSearch");
    CHECK(Session::window("##paletteList")->ContentSize.y > found);
    const float open = Session::window("##paletteList")->ContentSize.y;
    s.click(item_named("Common"));
    CHECK(Session::window("##paletteList")->ContentSize.y < open);
    s.click(item_named("Common"));
}

void ui_hierarchy(Session& s, ListHands& h, const ListWorld& world) {
    using uiwork::HierarchyPanel;
    const auto selected = [&](const uidoc::Keys& keys) { return h.doc().selection() == keys; };
    const auto at = [&](const std::string& id) { return uidoc::locate(h.doc().root(), id).value_or(uidoc::Place{}); };
    const auto undo = [&](int n = 1) {
        for (int i = 0; i < n; i++) CHECK(h.doc().history().undo());
        s.frames(1);
    };
    uidoc::DocumentView& view = *h.shared().view();
    h.show(HierarchyPanel::kTitle);
    std::string card;
    uidoc::author::each_node(h.doc().root(), [&](const mason::ui::Node& n) {
        if (n.instance) card = n.id;
    });
    CHECK(!card.empty());

    // 1. Choosing: one, one more, from there to here; and with the keys.
    h.click_row("title");
    CHECK(selected({"title"}));
    h.click_row("play", ImGuiMod_Ctrl);
    CHECK(selected({"title", "play"}));
    h.click_row("title");
    h.click_row("settings", ImGuiMod_Shift);
    CHECK(selected({"title", "play", "play_label", "settings"}));
    h.click_row(card + "#slot:body");
    CHECK(selected({card}));
    h.click_row("play");
    s.key(ImGuiKey_DownArrow);
    CHECK(selected({"play_label"}));
    s.key(ImGuiKey_UpArrow);
    s.key(ImGuiKey_LeftArrow);
    CHECK(selected({"play"}) && view.collapsed.contains("play"));
    s.key(ImGuiKey_LeftArrow);
    CHECK(selected({"panel"}));
    h.doc().select({"play"});
    s.frames(2);
    s.key(ImGuiKey_RightArrow);
    CHECK(!view.collapsed.contains("play"));

    // 2. Folding, hiding and locking: none of it is an edit.
    const std::uint64_t revision = h.doc().revision();
    const auto fold = [&](const std::string& key, int depth) {
        const ImRect r = h.row(key);
        s.click({r.Min.x + 4 + static_cast<float>(depth) * 14 + r.GetHeight() * 0.25f, r.GetCenter().y});
    };
    fold("panel", 1);
    CHECK(view.collapsed.contains("panel") && selected({"play"}));
    fold("panel", 1);
    CHECK(!view.collapsed.contains("panel"));
    h.mark("title", 0);
    h.mark("title", 1);
    CHECK(view.locked.contains("title") && view.hidden.contains("title") && selected({"play"}));
    h.mark("title", 0);
    h.mark("title", 1);
    CHECK(view.locked.empty() && view.hidden.empty() && h.doc().revision() == revision);

    // 3. A name, in place: by a double click, by F2 and by the menu; Escape leaves it.
    s.double_click(h.row("title").GetCenter());
    h.type_over("heading");
    s.key(ImGuiKey_Enter);
    CHECK(h.node("title")->name == "heading");
    s.key(ImGuiKey_F2);
    s.frames(2);
    h.type_over("other");
    s.key(ImGuiKey_Escape);
    CHECK(h.node("title")->name == "heading");
    h.row_menu("title", {"Rename"});
    s.frames(2);
    h.type_over("again");
    s.click(h.row("quit").GetCenter());  // leaving the field takes it
    CHECK(h.node("title")->name == "again");
    // The key alone, from the hierarchy and from the designer: the field has the keyboard, so its keys are no commands.
    const auto by_key = [&](const char* panel, const char* name, ImGuiKey end) {
        h.doc().select({"title"});
        h.show(panel);
        s.key(ImGuiKey_F2);
        s.frames(2);
        CHECK(ImGui::GetIO().WantTextInput);
        h.type_over(name);
        CHECK(selected({"title"}));
        s.key(end);
        CHECK(!ImGui::GetIO().WantTextInput);
    };
    by_key(HierarchyPanel::kTitle, "one", ImGuiKey_Enter);
    CHECK(h.node("title")->name == "one");
    by_key(uiwork::DesignerPanel::kTitle, "two", ImGuiKey_Enter);
    CHECK(h.node("title")->name == "two");
    by_key(HierarchyPanel::kTitle, "three", ImGuiKey_Escape);
    by_key(uiwork::DesignerPanel::kTitle, "four", ImGuiKey_Escape);
    CHECK(h.node("title")->name == "two" && selected({"title"}));
    undo(4);

    // 4. Dragged above, into and below another one, into a slot, and behind everything.
    const auto drop = [&](const std::string& key, const std::string& on, float height) {
        const ImRect to = h.row(on), from = h.row(key);
        h.drag(from.GetCenter(), {to.GetCenter().x, to.Min.y + to.GetHeight() * height});
    };
    const uidoc::Place was = at("quit");
    drop("quit", "title", 0.1f);
    CHECK(at("quit").index == at("title").index - 1 && selected({"quit"}));
    undo();
    drop("quit", "title", 0.9f);
    CHECK(at("quit").index == at("title").index + 1);
    undo();
    drop("title", "play", 0.5f);
    CHECK(at("title").parent == "play");
    undo();
    drop("title", card + "#slot:body", 0.5f);
    CHECK(at("title") == (uidoc::Place{card, "body", 0}));
    undo();
    CHECK(at("quit") == was);
    ImGuiWindow* const rows = Session::window("##hierRows");
    h.drag(h.row("quit").GetCenter(), {rows->WorkRect.GetCenter().x, rows->WorkRect.Max.y - 5});  // far below the last row
    CHECK(at("quit") == uidoc::child_at("root", static_cast<int>(h.doc().root().children.size()) - 1));
    undo();
    drop("panel", "title", 0.5f);  // into itself
    CHECK(at("panel").parent == "root" && !h.doc().message.empty());

    // 5. The menu of an element.
    h.doc().select({"panel"});
    h.row_menu("panel", {"Add Child", "Label"});
    CHECK(at(h.doc().primary()).parent == "panel" && h.node(h.doc().primary())->type == "Label");
    undo();
    h.row_menu("title", {"Wrap With", "ScrollView"});
    CHECK(h.node(at("title").parent)->type == "ScrollView");
    undo();
    h.row_menu("title", {"Copy"});
    h.row_menu("play", {"Paste"});
    CHECK(at(h.doc().primary()).parent == "play" && h.doc().primary() != "title");
    undo();
    h.row_menu("title", {"Cut"});
    CHECK(!h.node("title"));
    undo();
    h.row_menu("title", {"Duplicate"});
    CHECK(at(h.doc().primary()).index == at("title").index + 1);
    undo();
    h.row_menu("title", {"Delete"});
    CHECK(!h.node("title"));
    undo();
    const int place = at("title").index;
    h.row_menu("title", {"Arrange", "Bring to Front"});
    CHECK(at("title").index == static_cast<int>(h.node("panel")->children.size()) - 1);
    h.row_menu("title", {"Arrange", "Send Backward"});
    CHECK(at("title").index == static_cast<int>(h.node("panel")->children.size()) - 2);
    h.row_menu("title", {"Arrange", "Bring Forward"});
    h.row_menu("title", {"Arrange", "Send to Back"});
    CHECK(at("title").index == 0);
    undo(4);
    CHECK(at("title").index == place);
    h.row_menu("title", {"Select Parent"});
    CHECK(selected({"panel"}));
    h.row_menu("title", {"Frame Selection"});
    h.row_menu("play", {"Force State", ":hover"});
    CHECK(h.shared().stage()->forced_states("play").contains("hover"));
    h.row_menu("play", {"Force State", ":hover"});
    CHECK(h.shared().stage()->forced_states("play").empty());
    h.row_menu("play", {"Hide in Designer"});
    h.row_menu("play", {"Lock"});
    CHECK(view.hidden.contains("play") && view.locked.contains("play"));
    h.row_menu("play", {"Show in Designer"});
    h.row_menu("play", {"Unlock"});
    CHECK(view.hidden.empty() && view.locked.empty());
    h.row_menu("play", {"Copy ID"});
    CHECK(std::string(ImGui::GetClipboardText()) == "play");

    // 6. The inside of a component: to look at, and to take back what the document changed of it.
    h.row_menu(card, {"Show Component Internals"});
    const std::string heading = card + world.heading;
    h.click_row(heading);
    CHECK(selected({heading}));
    CHECK(h.shared().run(uidoc::override_prop(heading, "text", "Changed")));
    h.row_menu(heading, {"Reset Overrides"});
    CHECK(h.node(card)->instance->overrides.empty());
    undo();
    h.row_menu(heading, {"Reset to Component Source"});
    CHECK(h.node(card)->instance->overrides.empty());
    undo(2);
    h.row_menu(heading, {"Select Instance"});
    CHECK(selected({card}));
    h.row_menu(card, {"Hide Component Internals"});
    CHECK(view.show_internals.empty());

    // 7. Looked for: a flat list.
    h.fill(HierarchyPanel::kTitle, {"##hierSearch"}, "label");
    h.searched = "label";
    s.frames(2);
    h.click_row("quit_label");
    CHECK(selected({"quit_label"}));
    h.clear(HierarchyPanel::kTitle, "##hierSearch");
    h.searched.clear();
}

void ui_history(Session& s, ListHands& h) {
    using uiwork::HistoryPanel;
    for (const char* text : {"One", "Two", "Three"}) CHECK(h.shared().run(uidoc::set_prop({"title"}, "text", text)) && (h.shared().end_interaction(), true));
    h.show(HistoryPanel::kTitle);
    const auto text = [&] { return *h.node("title")->props.at("text").string(); };
    const std::vector<std::string> undo = h.doc().steps().undo_labels();
    s.click(h.place(HistoryPanel::kTitle, {(undo[2] + "##u2").c_str()}).GetCenter());
    CHECK(text() == "One");
    const std::vector<std::string> redo = h.doc().steps().redo_labels();
    CHECK(redo.size() == 2);
    s.click(h.place(HistoryPanel::kTitle, {(redo[1] + "##r1").c_str()}).GetCenter());
    CHECK(text() == "Three" && !h.doc().history().can_redo());
    s.click(h.place(HistoryPanel::kTitle, {"Opened document##open"}).GetCenter());
    CHECK(!h.doc().history().can_undo() && !h.doc().unsaved());
    s.frames(2);
    const std::size_t all = h.doc().steps().redo_labels().size();
    s.click(h.place(HistoryPanel::kTitle, {(h.doc().steps().redo_labels()[all - 1] + "##r" + std::to_string(all - 1)).c_str()}).GetCenter());
    CHECK(!h.doc().history().can_redo() && text() == "Three");
}

void ui_diagnostics(Session& s, ListHands& h) {
    using uiwork::DiagnosticsPanel;
    CHECK(h.shared().run(uidoc::create_code_behind("start", "print('hello')\nlocal x = = 1\n")));
    CHECK(h.shared().run(uidoc::set_binding("title", "prop:text", mason::ui::Binding{.target = "prop:text", .path = "nowhere.name", .converter = {}})));
    h.show(DiagnosticsPanel::kTitle);
    uidoc::Diagnostics own(h.shared().project);
    const std::vector<uidoc::Trouble> all = own.of(h.doc().shared_archive(), nullptr);
    const auto script = std::ranges::find(all, uidoc::Trouble::Source::script, &uidoc::Trouble::source);
    CHECK(script != all.end() && script->line == 2);
    const auto box = [&](const char* label) { s.click(h.place(DiagnosticsPanel::kTitle, {"##diagTabs", "###problems", label}).GetCenter()); };
    box("Warnings");
    box("Info");
    // Only errors and notes show, so the script's is found by trying the numbers.
    const ImGuiID table = h.below(Session::window(DiagnosticsPanel::kTitle)->ID, {"##diagTabs", "###problems", "##problems"});
    bool jumped = false;
    for (std::size_t i = 0; i < all.size() + 4 && !jumped; i++) {
        ImGui::ActivateItemByID(ImHashStr((script->message + "##f" + std::to_string(i)).c_str(), 0, table));
        s.frames(3);
        jumped = ImGui::FindWindowByName(uiwork::ScriptPanel::kTitle)->DockTabIsVisible;
    }
    CHECK(jumped);
    h.show(DiagnosticsPanel::kTitle);
    box("Errors");
    for (const char* again : {"Errors", "Warnings", "Info"}) box(again);

    // What a preview prints.
    CHECK(h.shared().run(uidoc::set_script("start", "print('hello')\n")));
    h.shared().stage()->set_mode(uidoc::Stage::Mode::preview);
    s.frames(4);
    CHECK(h.shared().screen() && !h.shared().screen()->console().empty());
    h.show(DiagnosticsPanel::kTitle);
    s.click(h.place(DiagnosticsPanel::kTitle, {"##diagTabs", "###console"}).GetCenter());
    s.frames(2);
    s.press(DiagnosticsPanel::kTitle, {"##diagTabs", "###console", "Clear"});
    CHECK(h.shared().screen()->console().empty());
    h.shared().stage()->set_mode(uidoc::Stage::Mode::design);
    s.frames(2);
    h.doc().history().undo();
}

void ui_dialogs(Session& s, ListHands& h, const ListWorld& world) {
    UiWorkspace& w = s.editor.ui_documents();
    constexpr const char *kNew = "New UI Document##uiNew", *kExport = "Export SBUI##uiExport", *kFiles = "Export SBUI###file-dialog";
    const auto in_file_menu = [&](const char* entry) {
        s.press("##main", {"File"});
        h.choose({entry});
        s.frames(2);
    };
    const auto designer_in_front = [] {
        const ImGuiWindow* const designer = ImGui::FindWindowByName(uiwork::DesignerPanel::kTitle);
        return designer != nullptr && designer->DockIsActive && designer->DockTabIsVisible;
    };
    // 1. A new document, from everywhere it is offered: what it is like, its name, and an id that follows the name until somebody types one.
    h.show(uiwork::AssetsPanel::kTitle);
    in_file_menu("New UI Component...");
    CHECK(Session::popup(kNew) && designer_in_front() && h.shared().focus.empty());
    s.type("Big Button!");  // the name has the keyboard, and the template is chosen
    s.key(ImGuiKey_Enter);
    CHECK(!Session::popup(kNew) && h.doc().id() == "demo:ui/components/big_button" && h.doc().archive().manifest.is_component && h.doc().title() == "Big Button!");
    in_file_menu("New UI Screen...");
    CHECK(Session::popup(kNew));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup(kNew));
    s.run("ui.new");
    CHECK(Session::popup(kNew));
    s.press(kNew, {"##cardBlank Screen"});
    s.press(kNew, {"##newName"});
    s.type("Mine");
    h.fill(kNew, {"##newId"}, "No Id");
    s.frames(2);
    s.key(ImGuiKey_Enter);
    CHECK(Session::popup(kNew));  // such an id cannot be
    h.fill(kNew, {"##newId"}, "demo:ui/screens/mine");
    s.press(kNew, {"Create"});
    CHECK(!Session::popup(kNew) && h.doc().id() == "demo:ui/screens/mine" && h.doc().path().empty() && designer_in_front());

    // 2. An export, by the menu and by the button beside it: the file with its report, and what the game makes of it.
    const uidoc::UiDocumentPtr mine = w.open_documents().active();
    const uiwork::Dialogs& dialogs = w.dialogs();
    in_file_menu("Export SBUI...");
    CHECK(Session::popup(kExport) && designer_in_front());
    s.press(kExport, {"Cancel"});
    s.press("##main", {"Export"});
    CHECK(Session::popup(kExport));
    s.press(kExport, {"Browse..."});
    CHECK(Session::popup(kFiles) && Session::popup(kExport));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup(kFiles) && Session::popup(kExport));
    s.press(kExport, {"Browse..."});
    h.fill(kFiles, {"Name"}, "browsed");
    s.press(kFiles, {"###save"});
    CHECK(!Session::popup(kFiles) && Session::popup(kExport));
    s.press(kExport, {"Collect all: one self-contained package"});
    const fs::path target = world.root / "Exports/mine";
    h.fill(kExport, {"##exportPath"}, to_utf8(target).c_str());
    s.press(kExport, {"Export"});
    const auto lines = [&] { return dialogs.exported() && dialogs.exported()->check ? dialogs.exported()->check->lines() : std::vector<std::string>{"no check"}; };
    CHECK(fs::exists(world.root / "Exports/mine.sbui") && Session::popup(kExport) && dialogs.exported() && dialogs.exported()->error.empty() && lines().empty());
    CHECK(read_file(world.root / "Exports/mine.report.json").value_or("").contains("demo:ui/screens/mine"));
    s.press(kExport, {"Shared: dependencies ship with the game or packs"});

    // 3. Into the game; over another file only when somebody agrees; and a document that is the game's own file is only checked.
    const fs::path deployed = world.game / "ui/demo/ui/screens/mine.omui";
    s.press(kExport, {"Deploy to Game"});
    CHECK(fs::exists(deployed) && dialogs.deploy_message() == "Deployed screen 'mine' (1 file(s) written)");
    CHECK(write_file(deployed, "somebody else's"));
    s.press(kExport, {"Deploy to Game"});
    s.press(kExport, {"Keep the game's files"});
    CHECK(read_file(deployed) == "somebody else's" && dialogs.deploy_message() == "Not deployed");
    s.press(kExport, {"Deploy to Game"});
    s.press(kExport, {"Replace and Deploy"});
    CHECK(read_file(deployed) != "somebody else's" && dialogs.deploy_message().starts_with("Deployed screen 'mine'"));
    s.press(kExport, {"Close"});
    CHECK(!Session::popup(kExport));

    const auto open_export = [&] {
        s.press("##main", {"Export"});
        CHECK(Session::popup(kExport));
    };
    const std::string shipped = *read_file(deployed);
    std::string error;
    CHECK(w.open_file(deployed, &error) && h.doc().path() == normalized(deployed));
    open_export();
    s.press(kExport, {"Deploy to Game"});
    CHECK(dialogs.deploy_message().starts_with("Checked screen 'mine': the game would open it (in place: ") && read_file(deployed) == shipped);
    s.press(kExport, {"Cancel"});

    // What the game lacks is said, and keeps the document out of it.
    w.open_documents().activate(mine.get());
    CHECK(h.shared().run(uidoc::set_host_requirement(false, "demo:session", 1, true)));
    open_export();
    h.fill(kExport, {"##exportPath"}, to_utf8(target).c_str());
    s.press(kExport, {"Export"});
    CHECK(lines().size() == 1 && lines()[0].starts_with("warning: Requires host API demo:session v1") && dialogs.exported()->check->runnable());
    s.press(kExport, {"Close"});
    CHECK(h.shared().run(uidoc::set_host_requirement(false, "demo:session", 1, false)));
    open_export();
    h.fill(kExport, {"##exportPath"}, to_utf8(target).c_str());
    s.press(kExport, {"Export"});
    CHECK(lines().size() == 1 && lines()[0].starts_with("error: ") && !dialogs.exported()->check->runnable());
    s.press(kExport, {"Deploy to Game"});
    CHECK(dialogs.deploy_message().starts_with("Not deployed: the game would refuse this screen (error: Requires host API demo:session v1") && read_file(deployed) == shipped);
    s.press(kExport, {"Close"});

    // 4. The export is a file of the project's list like any other; it opens as a copy, or comes into the project.
    CHECK(write_file(world.root / "UI/mine.sbui", *read_file(world.root / "Exports/mine.sbui")));
    h.show(uiwork::AssetsPanel::kTitle);
    s.press(uiwork::AssetsPanel::kTitle, {"##assetTabs", "Project", "Refresh"});
    s.click(h.find("##assetList", "##ent" + to_utf8(normalized(world.root / "UI/mine.sbui"))), 1);
    h.choose({"Import into Project"});
    CHECK(h.doc().id() == "demo:ui/screens/mine" && &h.doc() != mine.get());
}

// What a crash left is asked about one by one, until nothing of it is.
void ui_recovery(Session& s, ListHands& h, const ListWorld& world) {
    constexpr const char* kRecover = "Recover UI Documents##uiRecover";
    UiWorkspace& w = s.editor.ui_documents();
    uidoc::Recovery& recovery = w.open_documents().recovery();
    for (const char* const name : {"first", "second", "third"}) {
        uidoc::ProjectContext project([&] { return world.root; });
        uidoc::Documents crashed(project, recovery.folder());
        CHECK(crashed.recovery().write(*crashed.create(uidoc::Template::blank_screen, std::string("demo:ui/") + name, name)));
    }
    std::vector<uidoc::Recovery::Slot> slots = recovery.slots();
    std::erase_if(slots, [](const uidoc::Recovery::Slot& slot) { return slot.title != "first" && slot.title != "second" && slot.title != "third"; });
    CHECK(slots.size() == 3);
    if (slots.size() != 3) return;
    const auto press = [&](int slot, const char* button) { s.press(kRecover, {to_utf8(slots[static_cast<std::size_t>(slot)].archive).c_str(), button}); };
    w.dialogs().offer_recovered(slots);
    s.frames(3);
    CHECK(Session::popup(kRecover));
    press(1, "Discard");
    CHECK(Session::popup(kRecover) && !fs::exists(slots[1].archive) && fs::exists(slots[0].archive));
    press(0, "Restore");
    CHECK(Session::popup(kRecover) && h.doc().title() == slots[0].title && h.doc().origin() == uidoc::UiDocument::Origin::recovered);
    s.press(kRecover, {"Close"});
    CHECK(!Session::popup(kRecover) && fs::exists(slots[2].archive));  // it is offered again another time
    w.dialogs().offer_recovered({slots[2]});
    s.frames(3);
    press(2, "Restore");
    CHECK(!Session::popup(kRecover) && h.doc().title() == slots[2].title);
}

}  // namespace

void uidoc_tree(const AppPaths& paths, Window& window) {
    const ListWorld world(paths.config / "uidoc_tree");
    int width = 0, height = 0;
    glfwGetWindowSize(window.handle(), &width, &height);
    glfwSetWindowSize(window.handle(), 1900, 3200);  // so that every row of a list is in sight
    {
        Session s(world.paths, window, {world.paths.config.parent_path() / "plugins"});
        CHECK(s.editor.open_project(world.root / "Screens.omp"));
        s.editor.workspaces().open(UiWorkspace::kId);
        s.frames(4);
        ListHands h(s, s.editor.ui_documents());
        ui_files(s, h, world);
        ui_dependencies(s, h, world);
        ui_palette(s, h);
        ui_hierarchy(s, h, world);
        ui_history(s, h);
        ui_diagnostics(s, h);
        ui_dialogs(s, h, world);
        ui_recovery(s, h, world);
    }
    glfwSetWindowSize(window.handle(), width, height);
}
