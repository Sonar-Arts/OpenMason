// The colour column, the strip of tools and the row of their options: every button at least once. In a workspace that has nothing but them.

struct ColorBench final : Workspace {
    explicit ColorBench(const fs::path& kept_in) : file(kept_in), preferences(kept_in), colors(preferences) {}

    void build_layout(ImGuiID, ImVec2) override {}
    std::vector<std::string> panels() const override { return {}; }
    void draw_toolbar() override { draw_tool_options(painter, preferences); }
    float draw_beside(float height) override {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6, 4});  // the Texture Editor's
        ImGui::BeginChild("##color_column", {kWidth, height});
        colors.draw(painter);
        ImGui::EndChild();
        ImGui::SameLine(0, 0);
        ImGui::BeginChild("##tools_column", {48, height});
        strip.draw(painter);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return kWidth + 48;
    }
    void draw_panels(float, bool) override {}
    Preferences kept() const { return Preferences(file); }  // as another editor would read them

    static constexpr float kWidth = 320;
    fs::path file;
    Preferences preferences;
    paint::Painter painter;
    ColorColumn colors;
    ToolStrip strip;
};

namespace color_bench {

constexpr const char *kColumn = "##color_panel", *kOptions = "##ToolOptionsBar", *kTools = "##toolbar_panel";

// Where the Java editor has them in a column of this width, from its upper left corner.
constexpr ImRect kSquare{8, 97, 288, 377}, kHue{296, 97, 314, 377}, kAlpha{8, 385, 314, 399}, kPrevious{50, 4, 88, 42}, kRed{84, 125, 284, 153};

ImVec2 corner(const char* window) {
    const ImGuiWindow* const w = Session::window(window);
    CHECK(w != nullptr);
    return w ? w->Pos : ImVec2{};
}
// From 0 to 1 over it, or past its edges.
ImVec2 along(const ImRect& r, float x, float y) {
    const ImVec2 at = corner(kColumn);
    return {at.x + r.Min.x + r.GetWidth() * x, at.y + r.Min.y + r.GetHeight() * y};
}
ImVec2 middle(const ImRect& r) { return along(r, 0.5f, 0.5f); }
ImVec2 recent_at(int i) { return along({8, 433, 30, 455}, 0.5f + 25.f / 22 * static_cast<float>(i), 0.5f); }
ImVec2 palette_at(int i) { return along({8, 521, 32, 545}, 0.5f + 27.f / 24 * static_cast<float>(i % 11), 0.5f + 28.f / 24 * static_cast<float>(i / 11)); }

// Whether this can be reached with the keyboard, and where it is.
std::optional<ImRect> shows(Session& s, const char* label, const char* in = kColumn) {
    ImGuiWindow* const w = Session::window(in);
    if (!w) return std::nullopt;
    ImGui::FocusWindow(w);
    ImGui::SetNavID(Session::id(in, {label}), ImGuiNavLayer_Main, 0, {});
    s.frames(2);
    return GImGui->NavIdIsAlive ? std::optional(ImGui::WindowRectRelToAbs(w, w->NavRectRel[0])) : std::nullopt;
}

void drag(Session& s, ImVec2 from, ImVec2 to) {
    s.move(from);
    s.button(0, true);
    s.move({(from.x + to.x) / 2, (from.y + to.y) / 2});
    s.move(to);
    s.button(0, false);
    s.frames(1);
}
void wheel(Session& s, ImVec2 at, float by) {
    s.move(at);
    ImGui::GetIO().AddMouseWheelEvent(0, by);
    s.frames(2);
}
void type(Session& s, const char* field, const char* text) {
    s.press(kColumn, {field});
    s.key(ImGuiKey_A, true);
    s.type(text);
    s.key(ImGuiKey_Enter);
}
bool close_to(paint::Color c, int r, int g, int b, int by = 6) {
    return std::abs(paint::red(c) - r) <= by && std::abs(paint::green(c) - g) <= by && std::abs(paint::blue(c) - b) <= by;
}

void picker(Session& s, ColorBench& b) {
    const paint::Color& now = b.painter.color;
    CHECK(now == paint::kBlack);
    type(s, "##hex", "3366CC");
    CHECK(now == paint::pack(0x33, 0x66, 0xCC, 255));
    type(s, "##hex", "80");  // what is missing is F
    CHECK(now == paint::pack(0x80, 255, 255, 255));

    // The square, and past its edge.
    s.click(along(kHue, 0.5f, 1 / 3.f));
    drag(s, middle(kSquare), along(kSquare, 1.1f, -0.1f));
    CHECK(close_to(now, 0, 255, 0));
    // Black and white keep the hue.
    drag(s, middle(kSquare), along(kSquare, -0.02f, 1.1f));
    CHECK(now == paint::kBlack);
    drag(s, along(kSquare, 0.01f, 0.01f), along(kSquare, 1.02f, -0.02f));
    CHECK(close_to(now, 0, 255, 0));
    // Hue: anywhere on the bar, and six degrees a notch.
    drag(s, middle(kHue), along(kHue, 0.5f, 2 / 3.f));
    CHECK(close_to(now, 0, 0, 255));
    wheel(s, middle(kHue), 10);
    CHECK(close_to(now, 0, 255, 255));
    // Alpha: eight a notch.
    drag(s, along(kAlpha, 0.9f, 0.5f), middle(kAlpha));
    CHECK(std::abs(paint::alpha(now) - 128) <= 1);
    const int before = paint::alpha(now);
    wheel(s, middle(kAlpha), -2);
    CHECK(paint::alpha(now) == before - 16 && Session::window("##Tooltip"));
    drag(s, middle(kAlpha), along(kAlpha, 1.1f, 1));
    CHECK(paint::alpha(now) == 255);
}

void sliders(Session& s, ColorBench& b) {
    const paint::Color& now = b.painter.color;
    type(s, "##hex", "102030FF");
    s.press(kColumn, {"RGB"});
    for (int i = 0; i < 3; ++i) {
        ImRect r = kRed;
        r.TranslateY(40 * static_cast<float>(i));
        drag(s, along(r, 0.2f, 0.5f), along(r, 0.6f, 0.5f));
        CHECK(static_cast<int>(now >> i * 8 & 0xFF) == 153);
        wheel(s, along(r, 0.6f, 0.5f), 1);
        CHECK(static_cast<int>(now >> i * 8 & 0xFF) == 154);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        wheel(s, along(r, 0.6f, 0.5f), -1);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        CHECK(static_cast<int>(now >> i * 8 & 0xFF) == 144);
    }
    s.click(along({8, 241, 314, 255}, 0.5f, 0.5f));  // alpha follows the sliders
    CHECK(paint::alpha(now) == 128);
    s.press(kColumn, {"HSV"});
    CHECK(now == paint::pack(144, 144, 144, 128));
}

void recent(Session& s, ColorBench& b) {
    const paint::Color red = paint::pack(255, 0, 0, 255), green = paint::pack(0, 255, 0, 128);
    CHECK(b.colors.recent().empty());
    for (const paint::Color c : {red, green}) {
        b.colors.take(c);
        s.frames(1);
        CHECK(b.painter.color == c);
        b.colors.used(c);
        s.frames(1);
    }
    CHECK((b.colors.recent() == std::vector{green, red}) && b.kept().text(paint::pref::kColorHistory) == "8000FF00,FF0000FF");
    // The one before, and back.
    s.click(middle(kPrevious));
    CHECK(b.painter.color == red);
    s.click(middle(kPrevious));
    CHECK(b.painter.color == green);
    // What is pressed goes to the front.
    s.click(recent_at(1));
    CHECK(b.painter.color == red && b.colors.recent().front() == red);
    for (int i = 0; i < 12; ++i) b.colors.used(paint::pack(i, 0, 0, 255));
    CHECK(b.colors.recent().size() == 10 && paint::read_colors(b.kept().text(paint::pref::kColorHistory)) == b.colors.recent());
}

void palettes(Session& s, ColorBench& b) {
    const paint::Palettes& all = b.colors.palettes();
    const auto kept = [&] { return paint::Palettes::read(b.kept()).all() == all.all() && paint::Palettes::read(b.kept()).active() == all.active(); };
    s.click(palette_at(5));
    CHECK(b.painter.color == all.colors()[5] && all.chosen() == 5);
    const paint::Color mine = paint::pack(1, 2, 3, 100);
    b.colors.take(mine);
    s.frames(1);
    s.click(palette_at(32));
    CHECK(all.colors().size() == 33 && close_to(all.colors().back(), 1, 2, 3, 0) && all.chosen() == 32 && kept());
    const auto menu = [&](int i, const char* entry) {
        s.click(palette_at(i), 1);
        s.press("##Popup", {entry});
    };
    menu(0, "Replace with current color");
    CHECK(all.colors()[0] == mine && kept());
    menu(1, "Remove");
    CHECK(all.colors().size() == 32 && kept());

    // A new one: not without a name, nor with one that is taken.
    s.press(kColumn, {"+##pal_new"});
    s.press(kColumn, {"Create##pal_create"});
    CHECK(shows(s, "##pal_name"));
    type(s, "##pal_name", " Default ");
    CHECK(all.all().size() == 1);
    type(s, "##pal_name", " Moss");
    CHECK(all.all().size() == 2 && all.active().name == "Moss" && all.colors() == paint::Palettes::db32() && kept());
    for (const bool by_key : {false, true}) {
        s.press(kColumn, {"+##pal_new"});
        if (by_key) s.key(ImGuiKey_Escape);
        else s.press(kColumn, {"Cancel##pal_create_cancel"});
        CHECK(shows(s, "##palette_select"));
    }
    s.press(kColumn, {"##palette_select"});
    s.press("##Combo_", {"Default"});
    CHECK(all.active().name == "Default" && all.colors()[0] == mine && kept());

    for (const bool by_key : {false, true}) {
        s.press(kColumn, {"-##pal_delete"});
        if (by_key) s.key(ImGuiKey_Escape);
        else s.press(kColumn, {"Cancel##pal_delete_no"});
        CHECK(shows(s, "##palette_select"));
    }
    s.press(kColumn, {"-##pal_delete"});
    s.press(kColumn, {"Delete##pal_delete_yes"});
    CHECK(all.all().size() == 1 && all.active().name == "Moss" && kept());
    s.press(kColumn, {"-##pal_delete"});  // not the last one
    CHECK(shows(s, "##palette_select"));
}

void tools(Session& s, ColorBench& b) {
    const ImVec2 strip = corner(kTools);
    const auto cell = [&](int i) { return ImVec2{strip.x + 6 + 17, strip.y + 4 + 17 + 38 * static_cast<float>(i)}; };
    for (int i = 9; i >= 0; --i) {
        s.click(cell(i));
        CHECK(b.painter.tool().id() == static_cast<paint::ToolId>(i));
        CHECK(Session::window("##Tooltip"));
        s.move({cell(i).x, cell(i).y + 19});  // between two of them there is nothing
        s.click({cell(i).x, cell(i).y + 19});
        CHECK(b.painter.tool().id() == static_cast<paint::ToolId>(i));
    }
    // The other shapes are behind the right button, which does not take the tool.
    for (const int shape : {1, 2, 0}) {
        s.click(cell(7), 1);
        s.press("##Popup", {paint::Shapes::kNames[static_cast<std::size_t>(shape)]});
        CHECK(static_cast<int>(b.painter.shapes().shape) == shape && b.painter.tool().id() == paint::ToolId::grabber);
    }
    CHECK(!Session::window("##Popup"));

    // Their options.
    CHECK(b.painter.fill_shapes);  // unless somebody said otherwise
    b.painter.take(paint::ToolId::shapes);
    s.frames(2);
    for (const bool filled : {false, true}) {
        s.press(kOptions, {"Fill"});
        CHECK(b.painter.fill_shapes == filled && b.kept().flag(paint::pref::kFillShapes, !filled) == filled);
    }
    for (const auto id : {paint::ToolId::pencil, paint::ToolId::eraser, paint::ToolId::selection_brush}) {
        b.painter.take(id);
        s.frames(2);
        const auto slider = shows(s, "##BrushSize", kOptions);
        CHECK(slider && slider->GetWidth() == 150);
        if (!slider) continue;
        s.click({slider->Max.x - 2, slider->GetCenter().y});
        CHECK(*b.painter.tool().brush() == 20);
        s.click({slider->Min.x + 2, slider->GetCenter().y});
        CHECK(*b.painter.tool().brush() == 1);
    }
    b.painter.take(paint::ToolId::move);
    s.frames(2);
}

}  // namespace color_bench

void texture_color(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const auto bench = std::make_shared<ColorBench>(paths.config / "colors.properties");
    s.editor.workspaces().registry().add("test", {"colors", "Colors", true, 1, bench});
    s.run("model.new");  // out of the hub
    s.editor.workspaces().open("colors");
    s.frames(4);
    color_bench::picker(s, *bench);
    color_bench::sliders(s, *bench);
    color_bench::recent(s, *bench);
    color_bench::palettes(s, *bench);
    color_bench::tools(s, *bench);
}
