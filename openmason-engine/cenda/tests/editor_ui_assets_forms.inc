// What a game's scripts draw parts of its assets with (app/asset/form_ui, strip, object_picker; OpenMason #211), worked in a window of its own. The
// objects and the scripts are those of the small game in editor_asset_small_game.hpp. Included by editor_ui_test.cpp.

// The document of one file in the window "Form", and hands for it.
class FormSession {
public:
    explicit FormSession(Window& window)
        : window_(window.handle()), ui_(window.handle(), {}), objects(game.known, game.targets), forms(game.known, objects), icons(objects), picker(objects, objects.recents, icons), ids(objects),
          form("thg", picker, ids, icons), cat(*game.known.asset_containers.find("bst"), game.folder / "game/beasts/cat.bst", forms, objects),
          stick(game.things_container(), game.things / "items/stick.thg", forms, objects) {
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        frames(3);
    }

    void frames(int n = 2) {
        for (int i = 0; i < n; ++i) {
            ui_.begin_frame();
            ImGui::SetNextWindowPos({10, 10});
            ImGui::SetNextWindowSize({900, 1000});
            ImGui::Begin("Form");
            assetui::draw_section(forms, cat.container(), game.section("small.widgets"), &cat, unused_, form, false);
            for (const char* id : more) assetui::draw_section(forms, stick.container(), game.section(id), &stick, unused_, form, false);
            assetui::Strip s;
            for (const char* part : {"a", "b"}) {
                s.add(part, part[0] == 'a' ? 0.f : 50.f, 0, 50, 20, [](assetui::Painter& g, float x, float y, float w, float h, const assetui::Strip::Ease& e) {
                    g.round(x, y, w, h, 4, assetui::mix(g.theme.surface, g.theme.hover, e.hover));
                }, part[0] == 'a');
            }
            if (const auto asked = std::exchange(once, nullptr)) asked();
            place = ImGui::GetCursorScreenPos();
            if (const auto use = s.draw("own", 100, 20); !use.clicked.empty()) clicked += use.clicked;
            picker.draw();
            ids.draw();
            CHECK(ImGui::GetCurrentWindow() == ImGui::FindWindowByName("Form") && GImGui->GroupStack.empty() && !GImGui->CurrentTable);
            ImGui::End();
            ui_.end_frame();
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }

    // In the section of the widgets, or in a window by its name.
    void press(std::initializer_list<const char*> labels) { activate(Session::id("Form", {"small.widgets"}), labels); }
    void press_in(const char* window, std::initializer_list<const char*> labels) {
        const ImGuiWindow* const w = ImGui::FindWindowByName(window);
        CHECK(w && w->Active);
        if (w) activate(w->ID, labels);
    }
    void press_on_top(std::initializer_list<const char*> labels) {  // the popup or list that opened last
        CHECK(!GImGui->OpenPopupStack.empty());
        if (!GImGui->OpenPopupStack.empty()) activate(GImGui->OpenPopupStack.back().Window->ID, labels);
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }
    void key(ImGuiKey k, bool ctrl = false) {
        ImGuiIO& io = ImGui::GetIO();
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(k, true);
        frames(1);
        io.AddKeyEvent(k, false);
        if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frames(2);
    }
    void click(ImVec2 at) {
        ImGui_ImplGlfw_CursorEnterCallback(window_, 1);
        ImGui_ImplGlfw_CursorPosCallback(window_, static_cast<double>(at.x), static_cast<double>(at.y));
        frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        frames(1);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        frames(2);
    }

    const Value& now() const { return cat.state().forms.at("small.widgets"); }
    std::string last() const { return now()["pressed"].array()->empty() ? "" : now()["pressed"].array()->back().as_string(); }
    static bool open(const char* popup) { return ImGui::FindWindowByName(popup) && ImGui::FindWindowByName(popup)->Active; }

    void activate(ImGuiID at, std::initializer_list<const char*> labels) {
        for (const char* l : labels) at = ImHashStr(l, 0, at);
        ImGui::ActivateItemByID(at);
        frames(3);
    }

private:
    GLFWwindow* window_;
    Ui ui_;
    asset::AssetState unused_;

public:
    small_game::Game game;
    asset::ObjectIndex objects;
    asset::Forms forms;
    assetui::ObjectIcons icons;
    assetui::ObjectPicker picker;
    assetui::IdPopups ids;
    assetui::ImGuiForm form;
    asset::AssetDocument cat, stick;
    std::vector<const char*> more;  // sections of the other document, drawn below
    std::function<void()> once;     // done in the window in the next frame
    ImVec2 place{};                 // of a strip that is the editor's own
    std::string clicked;            // in it
};

void form_widgets(FormSession& s) {
    const auto pressed = [&](std::initializer_list<const char*> labels, const char* what) {
        s.press(labels);
        CHECK(s.last() == what && s.cat.history().undo_label() == std::string("Press ") + what);
    };
    pressed({"Button"}, "button");
    pressed({"Small"}, "small");
    pressed({"Remove"}, "remove");
    pressed({"inner", "Button"}, "inner");
    s.press({"Check"});
    CHECK(s.now()["on"].as_bool(false) && s.cat.history().undo_label() == "Edit Widgets");

    // Typing is one step, with Enter or without.
    const auto& steps = static_cast<const StepHistory&>(s.cat.history());
    std::size_t before = steps.done();
    s.press({"Text"});
    s.type("x");
    s.type("y");
    CHECK(s.now()["text"].as_string() == "xy" && steps.done() == before + 1 && steps.undo_label() == "Type");
    s.press({"Typed"});
    s.type("so");
    CHECK(s.now()["typed"].as_string() == "so" && s.last() == "inner");
    s.key(ImGuiKey_Enter);
    CHECK(s.last() == "entered so");

    s.press({"Int", "+"});
    CHECK(s.now()["int"].is_integer() && s.now()["int"].as_integer(0) == 6);
    s.press({"Number", "-"});
    CHECK(s.now()["number"].as_number(0) == 0.2);  // not 0.20000000298
    const int second = 1;
    s.activate(ImHashStr("", 0, ImHashData(&second, sizeof second, ImHashStr("Place", 0, Session::id("Form", {"small.widgets"})))), {});
    s.type("7.5");
    s.key(ImGuiKey_Enter);
    CHECK((*s.now()["xyz"].array())[1].as_number(0) == 7.5 && (*s.now()["xyz"].array())[2].as_number(0) == 3);

    // A list and a menu.
    s.press({"Combo"});
    s.press_on_top({"two"});
    CHECK(s.now()["choice"].as_string() == "two" && steps.undo_label() == "Choose");
    s.press({"Menu"});
    s.press_on_top({"Paste"});  // it is grey
    s.press_on_top({"Copy"});
    CHECK(s.last() == "copy");
    CHECK(s.cat.history().undo() && s.last() == "entered so" && s.cat.history().redo());
    s.frames();
}

void form_strips(FormSession& s) {
    for (const bool right : {false, true}) {
        assetui::Strip::press_next("strip", "two", right);
        s.frames();
        CHECK(s.last() == (right ? "strip right two" : "strip two"));
    }
    // With the mouse: a click counts when the button goes down, on the part on top.
    s.click({s.place.x + points(60), s.place.y + points(10)});
    CHECK(s.clicked == "b");
    s.click({s.place.x + points(50), s.place.y + points(10)});  // the edge belongs to both
    CHECK(s.clicked == "bb");
    s.click({s.place.x + points(10), s.place.y + points(30)});
    CHECK(s.clicked == "bb");

    // Colours as Java counts them: cut off, not rounded; but alpha is rounded.
    using namespace assetui;
    CHECK(mix(0xFF000000, 0xFFFFFFFF, 0.5f) == 0xFF7F7F7F && mix(0xFF0A0A0A, 0xFF000000, 0.25f) == 0xFF070707 && mix(1, 2, 7) == 2);
    CHECK(shade(0x80646464, 0.1f) == 0x80737373 && shade(0xFF646464, -0.05f) == 0xFF5F5F5F);
    CHECK(alpha(0xFF123456, 0.5f) == 0x80123456 && readable_on(0xFFFFFFFF) == 0xFF15171B && readable_on(0xFF202020) == 0xFFFFFFFF);
}

void form_picker(FormSession& s) {
    s.press({"###tile"});
    const char* const kPopup = assetui::ObjectPicker::kPopup;
    CHECK(FormSession::open(kPopup) && std::string_view(ImGui::FindWindowByName(kPopup)->Name).starts_with("Pick Ingredient"));
    s.type("oa");  // the field has the keys already
    s.key(ImGuiKey_Enter);
    CHECK(!FormSession::open(kPopup) && s.now()["picked"].as_string() == "small:oak" && s.cat.history().undo_label() == "Pick");
    CHECK(s.objects.recents.all() == std::vector<std::string>{"small:oak"});

    // A set, by its button and its row; then what was picked last; then nothing at all.
    s.press({"###tile"});
    s.press_in(kPopup, {"Dictionaries"});
    s.key(ImGuiKey_Enter);
    CHECK(s.now()["picked"].as_string() == "#small:planks");
    s.press({"###tile"});  // the button stays chosen
    s.press_in(kPopup, {"Items"});
    CHECK(Session::window("##picker_table"));
    s.press_in(kPopup, {"recent_1", "##ric"});
    CHECK(s.now()["picked"].as_string() == "small:oak" && s.objects.recents.all().front() == "small:oak");
    s.press({"###tile"});
    s.press_in(kPopup, {"All"});
    s.press_in(kPopup, {"Clear Slot"});
    CHECK(s.now()["picked"].as_string("?").empty());
    s.press({"###tile"});
    s.key(ImGuiKey_Escape);
    CHECK(!FormSession::open(kPopup) && s.now()["picked"].as_string().empty());
}

void form_lists(FormSession& s) {
    s.press({"Taken"});
    CHECK(FormSession::open(assetui::IdPopups::kTaken));
    s.key(ImGuiKey_Escape);
    CHECK(!FormSession::open(assetui::IdPopups::kTaken));

    s.once = [&] { s.ids.show_ids(s.cat.container()); };
    s.frames();
    CHECK(FormSession::open(assetui::IdPopups::kIds));
    s.key(ImGuiKey_Enter);
    CHECK(!FormSession::open(assetui::IdPopups::kIds));

    // Somebody has the number: only who says that he understands gets it.
    bool overridden = false;
    s.once = [&] { s.ids.ask({1000, "small:stick", "Stick"}, [&] { overridden = true; }); };
    s.frames();
    const char* const kConflict = assetui::IdPopups::kConflict;
    CHECK(FormSession::open(kConflict));
    s.press_in(kConflict, {"Override"});
    CHECK(FormSession::open(kConflict) && !overridden);
    s.press_in(kConflict, {"I understand - override anyway"});
    s.press_in(kConflict, {"Override"});
    CHECK(!FormSession::open(kConflict) && overridden);
}

// A script that fails in the middle of a table leaves ImGui as it was (FormSession::frames looks), and the others are drawn.
void form_failures(FormSession& s) {
    s.more = {"small.bad", "small.slow", "small.drops"};
    s.frames(2);
    s.activate(Session::id("Form", {"small.drops"}), {"Add"});
    CHECK(s.stick.state().forms.at("small.drops")["lines"].array()->size() == 2 && s.stick.history().undo_label() == "Edit Drops");
    s.more.clear();
}

void asset_forms(const AppPaths&, Window& window) {
    FormSession s(window);
    form_widgets(s);
    form_strips(s);
    form_picker(s);
    form_lists(s);
    form_failures(s);
}
