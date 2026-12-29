// The panels at the right of the Texture Editor, its dialogs and its page of the preferences: every button at least once. In a workspace
// that has nothing but them.

struct TextureBench final : Workspace {
    static constexpr const char *kLayers = "Layers###bench.layers", *kNoise = "Noise Filter###bench.noise", *kSymmetry = "Symmetry###bench.symmetry";

    void build_layout(ImGuiID dock, ImVec2) override {
        ImGuiID left = 0, middle = 0, right = 0;
        ImGui::DockBuilderSplitNode(dock, ImGuiDir_Left, 0.33f, &left, &middle);
        ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.5f, &middle, &right);
        ImGui::DockBuilderDockWindow(kLayers, left);
        ImGui::DockBuilderDockWindow(kNoise, middle);
        ImGui::DockBuilderDockWindow(kSymmetry, right);
    }
    std::vector<std::string> panels() const override { return {kLayers, kNoise, kSymmetry}; }
    void draw_panels(float, bool shown) override {
        if (!shown) return;
        if (ImGui::Begin(kLayers) && texture) layers.draw(*texture);
        fresh.draw(), exporting.draw(), importing.draw(), resizing.draw();
        ImGui::End();
        if (ImGui::Begin(kNoise)) noise.draw(texture);
        ImGui::End();
        if (ImGui::Begin(kSymmetry)) draw_symmetry(symmetry, 16, 48);
        ImGui::End();
    }

    std::shared_ptr<paint::TextureDocument> texture = std::make_shared<paint::TextureDocument>("bench", 16, 16);
    LayersPanel layers;
    NoisePanel noise;
    paint::Symmetry symmetry;
    NewTextureDialog fresh;
    ExportTextureDialog exporting;
    ImportLayersDialog importing;
    ResizeFaceDialog resizing;
};

// Where a widget is, scrolled to: ImGui keeps the rectangle of what the keyboard is on.
static ImRect bench_rect(Session& s, const char* in, std::initializer_list<const char*> labels) {
    ImGuiWindow* const w = Session::window(in);
    CHECK(w != nullptr);
    if (!w) return {};
    ImGui::FocusWindow(w);
    ImGui::SetNavID(Session::id(in, labels), ImGuiNavLayer_Main, 0, {});
    s.frames(2);
    CHECK(GImGui->NavIdIsAlive);
    const float below = ImGui::WindowRectRelToAbs(w, w->NavRectRel[0]).Max.y - w->InnerRect.Max.y;
    if (below > 0) ImGui::SetScrollY(w, w->Scroll.y + below);
    s.frames(2);
    return ImGui::WindowRectRelToAbs(w, w->NavRectRel[0]);
}

static void bench_drag(Session& s, ImVec2 from, ImVec2 to) {
    s.move(from);
    s.button(0, true);
    for (int i = 1; i <= 4; ++i) {
        const float t = static_cast<float>(i) / 4;
        s.move({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t});
    }
    s.frames(1);
    s.button(0, false);
    s.frames(2);
}

// To this part of a slider, from the left.
static void bench_slide(Session& s, const char* in, const char* slider, float to) {
    const ImRect r = bench_rect(s, in, {slider});
    s.click({r.Min.x + r.GetWidth() * to, r.GetCenter().y});
}

static void bench_type(Session& s, const char* in, const char* field, const char* text) {
    s.press(in, {field});
    s.key(ImGuiKey_A, true);
    s.type(text);
}

static bool tooltip_shows(const char* text) {
    const ImGuiWindow* const tip = Session::window("##Tooltip");
    return tip && tip->ContentSize.x + 1 >= ImGui::CalcTextSize(text).x;
}

static std::string layer_names(const paint::TextureDocument& t) {
    std::string out;
    for (const paint::Layer& l : t.layers().all()) out += (out.empty() ? "" : "|") + l.name;
    return out;
}

static void bench_layers(Session& s, TextureBench& b) {
    paint::TextureDocument& t = *b.texture;
    const auto menu = [&](const char* layer, const char* entry) {
        const ImRect r = bench_rect(s, layer, {"##opacity"});
        s.click(r.GetCenter(), 1);
        popup_press(s, entry);
    };
    const auto name_at = [&](const char* layer, const char* name) { return bench_rect(s, layer, {name}).GetCenter(); };

    s.press("##layers_panel", {"Delete"});  // the only one stays
    CHECK(layer_names(t) == "Background" && !t.history().can_undo());
    s.press("##layers_panel", {"+ Add"});
    s.press("##layers_panel", {"+ Add"});
    CHECK(layer_names(t) == "Background|Layer 2|Layer 3" && t.layers().active_index() == 2);
    s.press("##layer_1", {"Layer 2"});
    CHECK(t.layers().active_index() == 1);
    s.press("##layers_panel", {"Duplicate"});
    CHECK(layer_names(t) == "Background|Layer 2|Layer 2 (Copy)|Layer 3" && t.layers().active_index() == 2);
    s.press("##layers_panel", {"Delete"});
    CHECK(layer_names(t) == "Background|Layer 2|Layer 3");
    t.history().undo();
    CHECK(layer_names(t) == "Background|Layer 2|Layer 2 (Copy)|Layer 3");
    t.history().redo();

    // Up and down, and the ends, where there is no further.
    s.press("##layer_1", {"##up"});
    CHECK(layer_names(t) == "Background|Layer 3|Layer 2");
    s.press("##layer_2", {"##up"});
    CHECK(layer_names(t) == "Background|Layer 3|Layer 2");
    s.press("##layer_1", {"##down"});
    CHECK(layer_names(t) == "Layer 3|Background|Layer 2");
    s.press("##layer_0", {"##down"});
    CHECK(layer_names(t) == "Layer 3|Background|Layer 2");
    s.move(bench_rect(s, "##layer_1", {"##up"}).GetCenter());
    s.frames(2);
    CHECK(tooltip_shows("Move layer up"));

    // Dragged by its name onto another one.
    const ImVec2 from = name_at("##layer_2", "Layer 2"), to = name_at("##layer_0", "Layer 3");
    bench_drag(s, from, to);
    CHECK(layer_names(t) == "Layer 2|Layer 3|Background");
    t.history().undo();
    CHECK(layer_names(t) == "Layer 3|Background|Layer 2");

    // The eye and the opacity are no steps to undo.
    const std::string last = t.history().undo_label();
    s.press("##layer_2", {"##visible"});
    CHECK(!t.layers().at(2).visible);
    s.press("##layer_2", {"##visible"});
    CHECK(t.layers().at(2).visible);
    bench_slide(s, "##layer_2", "##opacity", 0.5f);
    CHECK(std::abs(t.layers().at(2).opacity - 0.5f) < 0.02f && t.history().undo_label() == last);

    // A name: Enter takes it, Escape and a blank one do not.
    s.double_click(name_at("##layer_2", "Layer 2"));
    bench_type(s, "##layer_2", "##rename", "Moss");
    s.key(ImGuiKey_Enter);
    CHECK(t.layers().at(2).name == "Moss");
    s.double_click(name_at("##layer_2", "Moss"));
    bench_type(s, "##layer_2", "##rename", "Stone");
    s.key(ImGuiKey_Escape);
    CHECK(t.layers().at(2).name == "Moss");
    menu("##layer_2", "Rename");
    bench_type(s, "##layer_2", "##rename", "  ");
    s.key(ImGuiKey_Enter);
    CHECK(t.layers().at(2).name == "Moss" && t.history().undo_label() == last);

    menu("##layer_2", "Hide Layer");
    CHECK(!t.layers().at(2).visible);
    menu("##layer_2", "Show Layer");
    CHECK(t.layers().at(2).visible);
    menu("##layer_2", "Reset Opacity to 100%");
    CHECK(t.layers().at(2).opacity == 1);
    menu("##layer_2", "Duplicate");
    CHECK(layer_names(t) == "Layer 3|Background|Moss|Moss (Copy)");
    menu("##layer_3", "Delete");
    CHECK(layer_names(t) == "Layer 3|Background|Moss");
    t.layers().at(2).pixels->put(3, 4, paint::pack(1, 2, 3, 255));
    menu("##layer_0", "Merge Down");  // nothing is below
    CHECK(t.layers().size() == 3);
    s.key(ImGuiKey_Escape);
    menu("##layer_2", "Merge Down");
    CHECK(layer_names(t) == "Layer 3|Background" && t.layers().at(1).pixels->at(3, 4) == paint::pack(1, 2, 3, 255));
    t.history().undo();
    CHECK(layer_names(t) == "Layer 3|Background|Moss" && t.layers().at(1).pixels->at(3, 4) == paint::kTransparent);
}

static void bench_noise(Session& s, TextureBench& b) {
    constexpr const char* panel = "##noise_filter_panel";
    using Kind = paint::NoiseSettings::Kind;
    paint::NoiseSettings& n = b.noise.settings();
    paint::TextureDocument& t = *b.texture;
    const auto pixels = [&] { return t.canvas().all(); };
    // What is on the layer now, for these settings.
    t.canvas().fill(paint::pack(100, 120, 140, 255));
    const auto before = pixels();
    const auto as_set = [&] {
        paint::Pixels p(16, 16, paint::pack(100, 120, 140, 255));
        paint::apply_noise({p, nullptr, nullptr}, n);
        return pixels() == p.all();
    };

    CHECK(n.seed != 0 && !b.noise.preview().active());
    s.press(panel, {"White"});
    CHECK(n.kind == Kind::white && pixels() == before);
    s.press(panel, {"Start Preview"});
    CHECK(b.noise.preview().active() && pixels() != before && as_set());
    s.press(panel, {"Value"});
    CHECK(n.kind == Kind::value && as_set());
    s.press(panel, {"Simplex"});
    CHECK(n.kind == Kind::simplex && as_set());
    s.press(panel, {"Gradient"});
    CHECK(n.gradient && as_set());
    s.press(panel, {"Uniform"});
    CHECK(!n.gradient && as_set());

    const std::int64_t clock = n.seed;
    s.press(panel, {"Randomize"});
    CHECK(n.seed != clock && as_set());
    bench_type(s, panel, "##seedInput", "-42");
    CHECK(n.seed != -42);  // not before Enter
    s.key(ImGuiKey_Enter);
    CHECK(n.seed == -42 && as_set());
    for (const char* wrong : {"4.5", "99999999999999999999", ""}) {
        bench_type(s, panel, "##seedInput", wrong);
        if (!*wrong) s.key(ImGuiKey_Backspace);
        s.key(ImGuiKey_Enter);
        CHECK(n.seed == -42 && as_set());
    }

    const auto slide = [&](const char* id, float to, const float& value) {
        bench_slide(s, panel, id, to);
        CHECK(std::abs(value - to) < 0.03f && as_set());
    };
    slide("##strength", 0.8f, n.strength);
    slide("##blur", 0.6f, n.blur);
    slide("##spread", 0.7f, n.spread);
    slide("##edgeSoftness", 0.9f, n.softness);
    bench_slide(s, panel, "##octaves", 0.99f);
    CHECK(n.octaves == 8 && as_set());
    s.press(panel, {"More Diffusions"});
    s.press(panel, {"More Diffusions"});

    s.press(panel, {"Cancel"});
    CHECK(!b.noise.preview().active() && pixels() == before);
    const std::string last = t.history().undo_label();
    s.press(panel, {"Start Preview"});
    s.press(panel, {"Accept"});
    CHECK(!b.noise.preview().active() && as_set() && t.history().undo_label() != last);
    t.history().undo();
    CHECK(pixels() == before);

    // A preview belongs to its texture: another one in front ends it.
    const auto first = b.texture;
    s.press(panel, {"Start Preview"});
    b.texture = std::make_shared<paint::TextureDocument>("other", 16, 16);
    s.frames(2);
    CHECK(!b.noise.preview().active() && first->canvas().all() == before);
    b.texture = nullptr;
    s.frames(2);
    s.press(panel, {"Start Preview"});
    CHECK(!b.noise.preview().active());
    s.move(bench_rect(s, panel, {"Start Preview"}).GetCenter());
    s.frames(2);
    CHECK(tooltip_shows("No active layer selected"));
    b.texture = first;
}

static void bench_symmetry(Session& s, TextureBench& b) {
    constexpr const char* panel = "Symmetry";
    paint::Symmetry& y = b.symmetry;
    s.press(panel, {"Horizontal"});
    CHECK(y.mode == paint::Mirror::horizontal);
    s.press(panel, {"Vertical"});
    CHECK(y.mode == paint::Mirror::vertical);
    s.press(panel, {"Quadrant"});
    CHECK(y.mode == paint::Mirror::quadrant);
    bench_slide(s, panel, "##X Offset", 0.75f);
    CHECK(std::abs(y.offset_x - 50) < 4);
    bench_slide(s, panel, "##Y Offset", 0.25f);
    CHECK(std::abs(y.offset_y + 50) < 4);
    s.press(panel, {"Show Axis Lines"});
    CHECK(!y.show_axes);
    const paint::Symmetry fresh;
    for (const auto& [label, tool] : {std::pair{"Pencil", "PencilTool"}, {"Brush", "BrushTool"}, {"Eraser", "EraserTool"},
                                      {"Fill Bucket", "FillTool"}, {"Line", "LineTool"}, {"Shapes", "ShapeTool"}}) {
        s.press(panel, {label});
        CHECK(y.is_on_for(tool) != fresh.is_on_for(tool));
    }
    s.press(panel, {"Reset to Defaults"});
    CHECK(!y.active() && y.offset_x == 0 && y.offset_y == 0 && y.show_axes && y.tools == fresh.tools);
    s.press(panel, {"Horizontal"});
    s.press(panel, {"None"});
    CHECK(!y.active());
}

static void bench_dialogs(Session& s, TextureBench& b) {
    std::vector<std::string> said;
    const auto last = [&] { return said.empty() ? "" : std::exchange(said.back(), ""); };
    const auto size = [](int w, int h) { return std::to_string(w) + "x" + std::to_string(h); };
    b.fresh.on_create = [&](int w, int h) { said.push_back(size(w, h)); };
    b.exporting.on_export = [&](bool png) { said.push_back(png ? "png" : "omt"); };
    b.importing.on_import = [&](const fs::path& omt, bool flattened) { said.push_back(to_utf8(omt.filename()) + (flattened ? " as one" : "")); };
    b.resizing.on_resize = [&](int w, int h) { said.push_back(size(w, h)); };

    // A new texture: 16 x 16 whenever it opens, and only sizes there are.
    constexpr const char* create = "New Texture##newTexture";
    const auto ask = [&](auto& dialog, auto... with) { dialog.open(with...), s.frames(3); };
    ask(b.fresh);
    s.answer(create, "Create");
    CHECK(last() == "16x16" && !Session::popup(create));
    ask(b.fresh);
    s.press(create, {"##tex_w", "+"});
    s.press(create, {"##tex_h", "-"});
    s.answer(create, "Create");
    CHECK(last() == "17x15");
    ask(b.fresh);
    bench_type(s, create, "##tex_w", "99999");
    s.key(ImGuiKey_Tab);
    bench_type(s, create, "##tex_h", "0");
    s.key(ImGuiKey_Enter);  // also while somebody types
    CHECK(last() == "4096x1" && !Session::popup(create));
    ask(b.fresh);
    s.answer(create, "Cancel");
    CHECK(!Session::popup(create));
    ask(b.fresh);
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup(create) && last().empty());

    constexpr const char* exports = "Export Format##exportFormat";
    ask(b.exporting);
    s.press(exports, {"OMT Project"});
    s.answer(exports, "Export");
    CHECK(last() == "omt");
    ask(b.exporting);  // as a picture again
    s.key(ImGuiKey_Enter);
    CHECK(last() == "png");
    ask(b.exporting);
    s.press(exports, {"OMT Project"});
    s.press(exports, {"PNG Image"});
    s.answer(exports, "Export");
    CHECK(last() == "png");
    ask(b.exporting);
    s.answer(exports, "Cancel");
    ask(b.exporting);
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup(exports) && last().empty());

    constexpr const char* imports = "Import OMT File##importOmt";
    ask(b.importing, fs::path("a/bark.omt"));
    s.answer(imports, "Import All Layers");
    CHECK(last() == "bark.omt");
    ask(b.importing, fs::path("a/bark.omt"));
    s.answer(imports, "Flatten to Single Layer");
    CHECK(last() == "bark.omt as one");
    ask(b.importing, fs::path("a/bark.omt"));
    s.key(ImGuiKey_Enter);
    CHECK(last() == "bark.omt");
    ask(b.importing, fs::path("a/bark.omt"));
    s.answer(imports, "Cancel");
    ask(b.importing, fs::path("a/bark.omt"));
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup(imports) && last().empty());

    constexpr const char* resizes = "Resize Face Texture##FaceTextureResizeDialog";
    ask(b.resizing, 3, 16, 32);
    s.press(resizes, {"Width", "+"});
    s.press(resizes, {"Height", "-"});
    s.answer(resizes, "Apply");
    CHECK(last() == "17x31");
    ask(b.resizing, 3, 16, 32);
    bench_type(s, resizes, "Width", "5000");
    s.key(ImGuiKey_Tab);
    bench_type(s, resizes, "Height", "-3");
    s.key(ImGuiKey_Enter);
    CHECK(last() == "1024x1");
    ask(b.resizing, 3, 16, 32);
    s.answer(resizes, "Cancel");
    ask(b.resizing, 3, 16, 32);
    s.key(ImGuiKey_Escape);
    CHECK(!Session::popup(resizes) && last().empty());
}

static void bench_preferences(Session& s) {
    namespace keys = paint::pref;
    const Preferences& kept = s.editor.preferences();
    const auto page = [&] {
        s.key(ImGuiKey_Comma, true);
        s.press("##Sidebar", {"Texture Editor##texture_editor"});
    };
    const auto slide = [&](const char* slider, float to) {
        const ImRect r = bench_rect(s, "##Content", {"texture_editor", slider});
        s.click({r.Min.x + r.GetWidth() * to, r.GetCenter().y});
    };
    const auto set_all = [&] {
        slide("##Grid Opacity", 0.99f);
        slide("##Reference Opacity", 0.01f);
        slide("##Rotation Speed", 0.99f);
        s.press("##Content", {"texture_editor", "##Skip Transparent Pixels"});
    };
    page();
    set_all();
    s.press("Preferences", {"Cancel"});
    CHECK(kept.text(keys::kGridOpacity).empty() && kept.text(keys::kSkipTransparent).empty());
    page();
    set_all();
    s.press("Preferences", {"Apply"});
    // As the Java editor writes them.
    CHECK(kept.text(keys::kGridOpacity) == "1.0" && kept.text(keys::kNetOpacity) == "0.0" && kept.text(keys::kTurnSpeed) == "2.0");
    CHECK(kept.text(keys::kSkipTransparent) == "false");
    s.press("##Content", {"texture_editor", "Reset to Defaults"});
    CHECK(kept.text(keys::kGridOpacity) == "1.0");
    s.press("Preferences", {"OK"});
    CHECK(kept.text(keys::kGridOpacity) == "0.5" && kept.text(keys::kNetOpacity) == "0.5" && kept.text(keys::kTurnSpeed) == "0.5");
    CHECK(kept.text(keys::kSkipTransparent) == "true" && !Session::popup("Preferences"));
}

void texture_panels(const AppPaths& paths, Window& window) {
    Session s(paths, window);
    const auto bench = std::make_shared<TextureBench>();
    s.editor.workspaces().registry().add("test", {"bench", "Bench", true, 1, bench});
    s.run("model.new");  // out of the hub
    s.editor.workspaces().open("bench");
    s.frames(4);
    bench_layers(s, *bench);
    bench_noise(s, *bench);
    bench_symmetry(s, *bench);
    bench_dialogs(s, *bench);
    bench_preferences(s);
}
