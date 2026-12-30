// The windows of a game's asset containers (OpenMason #211), worked as somebody would, with the Stonebreak plugin: every tab, button, list and dialog
// at least once, and what was saved read back. What is written, and every rule, is in editor_asset_*_test.cpp; the sections with scripts are in
// editor_ui_assets_forms.inc.

namespace {

// Hands for one of the windows. Labels are below its ID; a number is a row.
class AssetHands {
public:
    using Label = std::variant<const char*, int>;
    AssetHands(Session& s, const char* window) : s_(s), window_(window) {}

    static ImGuiID below(ImGuiID at, std::initializer_list<Label> labels) {
        for (const Label& l : labels) at = std::holds_alternative<int>(l) ? ImHashData(&std::get<int>(l), sizeof(int), at) : ImHashStr(std::get<const char*>(l), 0, at);
        return at;
    }
    ImGuiID in(std::initializer_list<Label> labels) const {
        const ImGuiWindow* const w = Session::window(window_);
        CHECK(w);
        return w ? below(w->ID, labels) : 0;
    }
    void press(ImGuiID item) {
        ImGui::ActivateItemByID(item);
        s_.frames(3);
    }
    void press(std::initializer_list<Label> labels) { press(in(labels)); }
    void fill(ImGuiID item, const char* text) {
        ImGui::ActivateItemByID(item);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        s_.frames(2);
        s_.key(ImGuiKey_A, true);
        if (*text) s_.type(text);
        else s_.key(ImGuiKey_Backspace);
        s_.key(ImGuiKey_Enter);
        s_.frames(1);
    }
    void fill(std::initializer_list<Label> labels, const char* text) { fill(in(labels), text); }
    void pick(std::initializer_list<Label> list, std::initializer_list<Label> entry) {
        press(list);
        const ImGuiWindow* const popup = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr;
        CHECK(popup);
        press(popup ? below(popup->ID, entry) : 0);
        CHECK(GImGui->OpenPopupStack.Size == 0);
    }
    // A part of something painted, the first that has it.
    void part(const char* strip, const char* id) {
        assetui::Strip::press_next(strip, id);
        s_.frames(3);
    }
    // In the file dialog with this title.
    void choose(const char* title, const fs::path& file) {
        const std::string dialog = std::string(title) + "###file-dialog";
        CHECK(Session::popup(dialog.c_str()));
        s_.press(dialog, {"##path"});
        s_.key(ImGuiKey_A, true);
        s_.type(to_utf8(file).c_str());
        s_.key(ImGuiKey_Enter);
    }
    void save_as(const char* title, const char* name) {
        const std::string dialog = std::string(title) + "###file-dialog";
        CHECK(Session::popup(dialog.c_str()));
        s_.press(dialog, {"Name"});
        s_.key(ImGuiKey_A, true);
        s_.type(name);
        s_.key(ImGuiKey_Enter);
    }
    bool shows() const { return Session::window(window_) != nullptr; }

private:
    Session& s_;
    const char* window_;
};

// A project beside a small game, whose files can be written.
struct AssetBench {
    AssetBench(const AppPaths& all, const char* name)
        : paths{all.config / name, all.data / name}, root(paths.projects() / name), game(paths.data / "game") {
        for (const char* file : {"sbo/blocks/SB_Oak_Door.sbo", "sbo/blocks/SB_Grass.sbo", "sbo/items/SB_Fishing_Rod.sbo", "sbe/Mobs/SB_Cow.sbe"}) {
            CHECK(write_file(game / file, *read_file(fs::path(MASON_GAME_FIXTURES) / file)));
        }
        CHECK(write_file(paths.plugin_settings() / "stonebreak.properties", write_properties({{"resources", to_utf8(game)}}, "")));
        const std::string door = *read_file(game / "sbo/blocks/SB_Oak_Door.sbo"), rod = *read_file(game / "sbo/items/SB_Fishing_Rod.sbo");
        CHECK(write_file(root / "Door.omo", entry(door, "states/Open/model.omo")) && write_file(root / "Swing.omanim", entry(door, "states/Open/clip.omanim")));
        CHECK(write_file(root / "Rod.omt", entry(rod, "texture.omt")) && write_file(root / "Step.wav", wave()));
    }
    // A tenth of a second of a tone.
    static std::string wave() {
        std::string samples;
        for (int i = 0; i < 800; ++i) {
            const auto v = static_cast<std::int16_t>(8000 * std::sin(i * 0.3));
            samples.append(reinterpret_cast<const char*>(&v), 2);
        }
        const auto number = [](std::uint32_t n, std::size_t bytes) { return std::string(reinterpret_cast<const char*>(&n), bytes); };
        const auto size = static_cast<std::uint32_t>(samples.size());
        const std::string format = number(16, 4) + number(1, 2) + number(1, 2) + number(8000, 4) + number(16000, 4) + number(2, 2) + number(16, 2);
        return "RIFF" + number(36 + size, 4) + "WAVEfmt " + format + "data" + number(size, 4) + samples;
    }
    static std::string entry(const std::string& zip, std::string_view name) {
        for (const auto& e : cenda::omformat::read_zip(std::as_bytes(std::span(zip)))) {
            if (e.name == name) return {reinterpret_cast<const char*>(e.data.data()), e.data.size()};
        }
        CHECK(!"the entry is there");
        return {};
    }
    asset::AssetState read(Session& s, const char* type, const fs::path& file) const {
        const std::string bytes = read_file(file).value_or("");
        CHECK(!bytes.empty());
        if (bytes.empty()) return {};
        return asset::read_container(*s.editor.known().asset_containers.find(type), std::as_bytes(std::span(bytes)), to_utf8(file));
    }

    AppPaths paths;
    fs::path root, game;
};

void asset_window_size(const char* name) { ImGui::SetWindowSize(name, {1000, 1900}); }

}  // namespace

// The one of a game's objects: files, metadata, states with clips, sounds, FX.
static void asset_objects(Session& s, const AssetBench& b) {
    AssetEditors& assets = s.editor.assets();
    AssetHands h(s, "SBO Editor");
    const fs::path door = b.game / "sbo/blocks/SB_Oak_Door.sbo", grass = b.game / "sbo/blocks/SB_Grass.sbo";
    const auto state = [&]() -> const asset::AssetState& { return assets.document("sbo")->state(); };
    const auto status = [&](std::string_view text) {
        const bool good = s.editor.status().starts_with(text);
        if (!good) std::fprintf(stderr, "status: %s\n", s.editor.status().c_str());
        return good;
    };

    // 1. By its entry in "Tools", which begins among the game's files.
    s.run("asset.sbo.editor");
    CHECK(!h.shows());
    h.choose("Open SBO", door);
    CHECK(h.shows() && assets.document("sbo") && status("Opened SBO: SB_Oak_Door.sbo") && s.editor.document() == assets.document("sbo"));
    if (!assets.document("sbo")) return;
    asset_window_size(Session::window("SBO Editor")->Name);
    s.frames(2);
    CHECK(!s.editor.document()->unsaved() && !s.editor.known().commands.find("edit.undo")->enabled());

    // 2. What is typed is in the document at once, and a field is one step.
    const std::string name = state().name;
    h.fill({"Object Name"}, "Side Door");
    CHECK(state().name == "Side Door" && s.editor.document()->unsaved() && s.editor.document()->history().undo_label() == "Edit Object Name");
    s.run("edit.undo");
    CHECK(state().name == name && !s.editor.document()->unsaved());
    s.run("edit.redo");
    h.fill({"Object ID"}, "stonebreak:side_door");
    h.fill({"Pack"}, "extra");
    h.fill({"Author"}, "Somebody");
    h.press({"##desc"});
    s.type("Opens.");
    s.key(ImGuiKey_Enter, true);
    h.pick({"Object Type"}, {"decoration"});
    CHECK(state().id == "stonebreak:side_door" && state().pack == "extra" && state().author == "Somebody" && state().type == "decoration");
    h.pick({"Object Type"}, {"block"});

    // 3. A copy of its model.
    const std::size_t models = s.editor.models().document_sets().front()->all().size();
    h.press({"Open Model in Editor"});
    CHECK(s.editor.workspaces().active() == MeshWorkspace::kId && s.editor.models().active()->title() == "Side Door" && s.editor.models().active()->unsaved());
    CHECK(s.editor.models().document_sets().front()->all().size() >= models);
    s.editor.models().document_sets().front()->close_all();
    s.frames(2);

    // 4. States: the tab by its pill, a new one with its file, names, the default, a clip, loops, and taking one away.
    const auto shown = [&](const char* tab) {
        assets.show_tab("sbo", tab);
        s.frames(3);
    };
    shown("States");
    const std::size_t rows = state().states.size();
    CHECK(rows == 2);
    h.press({"+ Add state"});
    CHECK(state().states.size() == 3 && state().states[2].name == "state3" && !state().states[2].content);
    h.choose("Open Model", b.root / "Door.omo");
    CHECK(state().states[2].content.label == "Door.omo" && s.editor.document()->history().undo_label() == "Replace Asset");
    h.fill({2, "Name##state"}, "Open");
    CHECK(state().states[2].name == "Open");
    shown("Metadata");
    h.part("##bar", "act.save");  // two of a name
    CHECK(status("Cannot save: Duplicate state name: Open") && s.editor.document()->unsaved());
    CHECK(Session::window("SBO Editor")->ContentSize.y > 200);  // the tab where that is mended
    h.fill({2, "Name##state"}, "Ajar");
    h.press({2, "Set clip..."});
    h.choose("Open Animation", b.root / "Swing.omanim");
    CHECK(state().states[2].clip && state().states[2].clip.label == "Swing.omanim" && state().states[2].loop == asset::Loop::clip);
    h.pick({2, "##clip_loop"}, {2, "Play once"});
    CHECK(state().states[2].loop == asset::Loop::once);
    h.press({2, "animBridge", "Edit in editor"});
    CHECK(s.editor.workspaces().active() == AnimationWorkspace::kId && s.editor.animations().active() && status("Opened SBO state 'Ajar' Swing.omanim"));
    s.editor.animations().active()->edit("Faster", "", {operation("header", {{"fps", 12}})});
    h.press({2, "animBridge", "From editor"});
    CHECK(state().states[2].clip.label.starts_with("(editor: ") && asset::clip_info(*state().states[2].clip.bytes).fps == 12);
    s.editor.animations().close_documents();
    h.press({2, "animBridge", "From editor"});
    CHECK(status("No clip is open"));
    h.press({2, "Clear clip"});
    CHECK(!state().states[2].clip);
    s.run("edit.undo");
    h.press({2, "Replace clip..."});
    h.choose("Open Animation", b.root / "Swing.omanim");
    h.part("##head2", "default");
    CHECK(state().default_state == 2);
    h.part("##head2", "default");  // it is
    CHECK(state().default_state == 2);
    h.part("##head0", "asset");
    h.choose("Open Model", b.root / "Door.omo");
    CHECK(state().states[0].content.label == "Door.omo");
    h.part("##head0", "remove");
    CHECK(state().states.size() == 2 && state().default_state == 1);

    // 5. Sounds.
    shown("Sounds");
    h.part("##chips", "step");
    h.part("##chips", "custom");
    CHECK(state().sounds.size() == 2 && state().sounds[0].event == "step" && state().sounds[1].event.empty());
    h.fill({0, "##resource"}, "/sounds/None.wav");
    h.part("##head0", "play");
    h.part("##head0", "embedded");
    h.choose("Open Audio Sample", b.root / "Step.wav");
    CHECK(state().sounds[0].embedded && state().sounds[0].sample.label == "Step.wav" && state().sounds[0].extension == "wav");
    h.part("##head0", "play");
    h.fill({0, "Volume"}, "0.5");
    h.fill({0, "Min##pitch"}, "0.8");
    h.fill({0, "Max##pitch"}, "1.4");
    h.press({0, "Pitch variation"});
    CHECK(std::abs(state().sounds[0].volume - 0.5f) < 0.001f && std::abs(state().sounds[0].pitch_max - 1.4f) < 0.001f && !state().sounds[0].variation);
    h.part("##head0", "resource");
    CHECK(!state().sounds[0].embedded && state().sounds[0].sample);
    h.part("##head0", "embedded");  // it has one already
    CHECK(state().sounds[0].embedded && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    h.press({0, "Replace audio..."});
    h.choose("Open Audio Sample", b.root / "Step.wav");
    h.fill({1, "Event##name"}, "creak");
    h.fill({1, "##resource"}, "/sounds/Creak.wav");

    // 6. FX.
    shown("FX");
    h.press({"break"});
    h.press({"+ custom"});
    h.press({"Rescan"});
    CHECK(state().fx.size() == 2 && state().fx[0].event == "break");
    h.press({0, "##pick_fx"});
    const ImGuiWindow* const list = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr;
    CHECK(list);
    const auto known = fx::FxCatalog::presets().entries();
    CHECK(!known.empty());
    const auto with = std::ranges::find_if(known, [](const auto& e) { return !e.params.empty(); });
    if (list) h.press(AssetHands::below(list->ID, {(with->id + "  (engine preset)").c_str()}));
    CHECK(state().fx[0].fx == with->id);
    h.press({0, "##add_param"});
    const ImGuiWindow* const params = GImGui->OpenPopupStack.Size > 0 ? GImGui->OpenPopupStack.back().Window : nullptr;
    const auto& first = with->params.front();
    if (params) h.press(AssetHands::below(params->ID, {(first.name + "  (" + fx::FxCatalog::kind_name(first.components) + ")").c_str()}));
    CHECK(state().fx[0].params.size() == 1 && state().fx[0].params[0].name == first.name && state().fx[0].params[0].components == first.components);
    h.pick({0, 0, "##kind"}, {first.components == 1 ? "vector" : "scalar"});
    CHECK(state().fx[0].params[0].components != first.components);
    h.part("##bar", "act.save");
    CHECK(status("Cannot save: FX binding 1 (break): '" + first.name + "' of "));  // of the wrong kind
    h.press({0, 0, "x"});
    h.pick({0, "##add_param"}, {"Custom..."});
    h.fill({0, 0, "##name"}, "heat");
    h.fill({0, 0, "##v"}, "0.25");
    h.press({0, "Tint from texture"});
    CHECK(state().fx[0].params[0].name == "heat" && std::abs(state().fx[0].params[0].values[0] - 0.25f) < 0.001f && state().fx[0].tint);
    h.press({1, "Remove"});
    CHECK(state().fx.size() == 1);

    // 7. The sections are there, and a number that is taken is asked about: Java's words, and only a yes writes.
    for (const AssetSection* const section : s.editor.known().asset_sections.all()) {
        if (section->file_type == "sbo" && section->in_editor && !section->metadata) shown(section->title.c_str());
    }
    s.key(ImGuiKey_S, true);
    // Its number belongs to the door there is, which has another id now.
    const auto conflict = [] { return GImGui->OpenPopupStack.Size == 1 && ImGui::FindWindowByName(assetui::IdPopups::kConflict) == GImGui->OpenPopupStack.back().Window; };
    CHECK(conflict());
    s.press(assetui::IdPopups::kConflict, {"Cancel"});
    CHECK(!conflict() && s.editor.document()->unsaved());
    h.part("##bar", "act.save");
    CHECK(conflict());
    s.press(assetui::IdPopups::kConflict, {"Override"});  // not before somebody understood
    CHECK(conflict());
    s.press(assetui::IdPopups::kConflict, {"I understand - override anyway"});
    s.press(assetui::IdPopups::kConflict, {"Override"});
    CHECK(!conflict() && !s.editor.document()->unsaved() && status("Saved SBO: SB_Oak_Door.sbo"));
    const asset::AssetState saved = b.read(s, "sbo", door);
    CHECK(saved.name == "Side Door" && saved.description.starts_with("Opens.") && saved.states.size() == 2 && saved.sounds.size() == 2 && saved.fx.size() == 1);
    CHECK(saved.sounds[0].embedded && *saved.sounds[0].sample.bytes == AssetBench::wave());

    // 8. Another file asks about this one; and so does closing the project.
    shown("Metadata");
    h.fill({"Pack"}, "third");
    CHECK(s.editor.open_path(grass));
    s.frames(3);
    CHECK(state().pack == "third" && Session::popup("Unsaved Stonebreak Object"));
    s.press("Unsaved Stonebreak Object", {"Cancel"});
    CHECK(state().pack == "third");
    h.part("##bar", "act.open");
    h.choose("Open SBO", grass);
    s.press("Unsaved Stonebreak Object", {"Don't Save"});
    CHECK(assets.document("sbo")->path() == grass && b.read(s, "sbo", door).pack == "extra");
    // Its cross hides the window, and it still counts.
    h.fill({"Pack"}, "fourth");
    s.press("SBO Editor", {"#CLOSE"});
    CHECK(!h.shows() && assets.document("sbo") && s.editor.document() != assets.document("sbo"));
    s.editor.ask_to_quit();
    s.frames(3);
    CHECK(Session::popup("Unsaved Changes") && !s.editor.wants_to_quit());
    s.key(ImGuiKey_Escape);

    // 9. "Save As" begins where the game has such files, with the name of a new one.
    CHECK(s.editor.open_path(grass));
    s.frames(3);
    if (Session::popup("Unsaved Stonebreak Object")) s.press("Unsaved Stonebreak Object", {"Don't Save"});
    s.frames(2);
    h.part("##bar", "act.saveAs");
    h.save_as("Save SB_Grass As", "SB_Lawn");
    CHECK(fs::exists(b.game / "sbo/blocks/SB_Lawn.sbo") && assets.document("sbo")->title() == "SB_Lawn");
    s.press("SBO Editor", {"#CLOSE"});  // or it would take what is meant for the other window
    CHECK(!h.shows());
}

// The one of its entities: a base model, states and variants with models of their own, a character, the ids there are.
static void asset_entities(Session& s, const AssetBench& b) {
    AssetEditors& assets = s.editor.assets();
    AssetHands h(s, "SBE Editor");
    const fs::path cow = b.game / "sbe/Mobs/SB_Cow.sbe";
    CHECK(s.editor.open_path(cow) && assets.document("sbe"));
    if (!assets.document("sbe")) return;
    s.frames(3);
    asset_window_size(Session::window("SBE Editor")->Name);
    s.frames(2);
    const auto state = [&]() -> const asset::AssetState& { return assets.document("sbe")->state(); };
    const auto shown = [&](const char* tab) {
        assets.show_tab("sbe", tab);
        s.frames(3);
    };

    h.press({"Taken IDs...##taken"});
    CHECK(Session::popup("Registered SBE Entities##sbe_index_popup") || GImGui->OpenPopupStack.Size == 1);
    s.key(ImGuiKey_Escape);
    CHECK(GImGui->OpenPopupStack.Size == 0);
    h.press({"Replace..."});
    h.choose("Open Model", b.root / "Door.omo");
    CHECK(state().content.label == "Door.omo" && s.editor.status() == "Base model set to Door.omo");
    s.run("edit.undo");
    CHECK(state().content.label == asset::kOriginal);

    shown("States");
    const std::size_t states = state().states.size();
    h.press({"+ Add state"});
    const int row = static_cast<int>(states);
    CHECK(state().states.size() == states + 1);
    h.fill({row, "Name##state"}, "Resting");
    h.press({row, "Model:", "Set..."});
    h.choose("Open Model", b.root / "Door.omo");
    h.press({row, "Clip:", "Set..."});
    h.choose("Open Animation", b.root / "Swing.omanim");
    CHECK(state().states.back().content.label == "Door.omo" && state().states.back().clip.label == "Swing.omanim");
    h.press({row, "animBridge", "Edit in editor"});
    CHECK(s.editor.animations().active());
    s.editor.animations().close_documents();
    h.press({row, "Model:", "Clear"});
    h.press({row, "Clip:", "Clear"});
    CHECK(!state().states.back().content && !state().states.back().clip);
    h.part("##head0", "remove");
    CHECK(state().states.size() == states);

    shown("Variants");
    const std::size_t variants = state().variants.size();
    h.press({"+ Add variant"});
    const int variant = static_cast<int>(variants);
    h.fill({variant, "Name##variant"}, "wooden");
    h.press({variant, "Model:", "Set..."});
    h.choose("Open Model", b.root / "Door.omo");
    h.press({variant, "Model:", "Replace..."});
    h.choose("Open Model", b.root / "Door.omo");
    CHECK(state().variants.size() == variants + 1 && state().variants.back().model.label == "Door.omo");
    h.part("##head0", "remove");
    CHECK(state().variants.size() == variants);

    shown("Sounds");
    h.part("##chips", "hurt");
    shown("FX");
    h.press({"hurt"});
    shown("Character");
    h.press({"Embed .omchar..."});
    h.choose("Open Character", fs::path(MASON_EDITOR_FIXTURES) / "characters/finished.omchar");
    CHECK(state().character);
    h.press({"Remove"});
    CHECK(!state().character);
    // "Save As" too refuses what cannot be saved.
    h.part("##bar", "act.saveAs");
    h.save_as("Save SB_Cow As", "SB_Other");
    CHECK(s.editor.status().starts_with("Cannot save: Sound 'hurt' has no resource path.") && !fs::exists(b.game / "sbe/SB_Other.sbe"));
    s.run("edit.undo"), s.run("edit.undo"), s.run("edit.undo"), s.run("edit.undo");
    s.run("file.save_all");
    CHECK(!assets.document("sbe")->unsaved());
    CHECK(b.read(s, "sbe", cow).variants.back().name == "wooden");
}

// Which document a command is for, and whose an answer is.
static void asset_among_others(Session& s, const AssetBench& b) {
    AssetEditors& assets = s.editor.assets();
    AssetHands h(s, "SBO Editor"), e(s, "SBE Editor");
    const fs::path door = b.game / "sbo/blocks/SB_Oak_Door.sbo", grass = b.game / "sbo/blocks/SB_Grass.sbo";
    const auto open = [&](const fs::path& file) {
        CHECK(s.editor.open_path(file));
        s.frames(6);
        CHECK(!Session::popup("Unsaved Stonebreak Object"));
    };
    if (assets.document("sbo")->unsaved()) assets.document("sbo")->history().undo();
    open(door);
    assets.show_tab("sbo", "Metadata");
    s.frames(2);

    // 1. "Undo" of the menu bar is for this window, though the menu has the focus meanwhile; afterwards the window has it again.
    const std::string pack = assets.document("sbo")->state().pack;
    h.fill({"Pack"}, "by hand");
    CHECK(s.editor.document() == assets.document("sbo") && assets.document("sbo")->unsaved());
    s.click({ImGui::GetFontSize() * 4.6f, ImGui::GetFontSize() * 0.8f});  // the second menu
    s.frames(2);
    const ImGuiWindow* const menu = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
    CHECK(menu && std::string_view(menu->Name).starts_with("Edit") && s.editor.document() == assets.document("sbo"));
    if (menu) h.press(ImHashStr("Undo", 0, menu->ID));
    CHECK(GImGui->OpenPopupStack.empty() && assets.document("sbo")->history().can_redo());  // it was this one's step
    s.frames(3);
    while (assets.document("sbo")->unsaved() && assets.document("sbo")->history().can_undo()) assets.document("sbo")->history().undo();
    CHECK(assets.document("sbo")->state().pack == pack);
    CHECK(GImGui->NavWindow && GImGui->NavWindow->RootWindow == Session::window("SBO Editor") && s.editor.document() == assets.document("sbo"));

    // 2. The file that is open is not read again: what there is to undo stays.
    h.fill({"Pack"}, "kept");
    const auto* const same = assets.document("sbo");
    open(door);
    CHECK(assets.document("sbo") == same && same->state().pack == "kept" && same->history().can_undo());

    // 3. Of several to save, one that cannot be saved does not keep the others.
    CHECK(s.editor.open_path(b.game / "sbe/Mobs/SB_Cow.sbe"));
    s.frames(6);
    assets.show_tab("sbe", "Metadata");
    s.frames(2);
    e.fill({"Pack"}, "with others");
    assets.document("sbo")->edit("Break", "", [](asset::AssetState& a) { a.states.front().name.clear(); });
    s.run("file.save_all");
    s.frames(4);
    CHECK(!assets.document("sbe")->unsaved() && assets.document("sbo")->unsaved());
    CHECK(s.editor.status().starts_with("Not saved: SB_Oak_Door"));
    s.press("SBE Editor", {"#CLOSE"});
    while (assets.document("sbo")->history().can_undo()) assets.document("sbo")->history().undo();

    // 4. What was asked for one file is not answered in the next.
    assets.show_tab("sbo", "Smelting");
    s.frames(3);
    h.press({"stonebreak.sbo.smelting", "+ Add smelting recipe"});
    h.press({"stonebreak.sbo.smelting", "smelt_1", "###" "##smelt_in"});
    CHECK(GImGui->OpenPopupStack.Size == 1 && std::string_view(GImGui->OpenPopupStack.back().Window->Name).ends_with(assetui::ObjectPicker::kPopup));
    while (assets.document("sbo")->history().can_undo()) assets.document("sbo")->history().undo();
    open(grass);
    CHECK(assets.document("sbo")->path() == grass && !assets.document("sbo")->unsaved() && GImGui->OpenPopupStack.empty());

    // 5. A game's texture opens where it is painted, from the viewer's browser too: there is nothing to look at in it.
    CHECK(write_file(b.game / "ui/Panel.sbt", *read_file(fs::path(MASON_GAME_FIXTURES) / "ui/recipeScreen/Elm_UI.sbt")));
    s.editor.workspaces().open(Viewer::kId);
    CHECK(s.editor.look_at(b.game / "ui/Panel.sbt") && s.editor.workspaces().active() == TextureWorkspace::kId);
    s.press("SBO Editor", {"#CLOSE"});
}

void asset_editors(const AppPaths& paths, Window& window) {
    assetui::SoundPreview::device = CA_DEVICE_NULL;
    glfwSetWindowSize(window.handle(), 1700, 2000);
    const AssetBench b(paths, "Assets");
    Session s(b.paths, window);
    ProjectSession fresh;
    fresh.set_target("stonebreak");
    std::string error;
    CHECK(fresh.save_as(b.root / "Assets.omp", "Assets", &error) && s.editor.open_project(b.root / "Assets.omp"));
    s.frames(4);
    asset_objects(s, b);
    asset_entities(s, b);
    asset_among_others(s, b);

    // The viewer's own browser, and what is dropped on its picture, still only show a model.
    s.editor.workspaces().open(Viewer::kId);
    CHECK(s.editor.look_at(b.game / "sbe/Mobs/SB_Cow.sbe") && s.editor.viewer().file()->object_id() == "stonebreak:cow");
    s.run("project.close");
    if (Session::popup("Return to Home Screen")) s.press("Return to Home Screen", {"Don't Save"});
    CHECK(s.editor.in_hub() && !s.editor.assets().document("sbo") && !s.editor.assets().document("sbe"));
}

void asset_export(const AppPaths& paths, Window& window) {
    glfwSetWindowSize(window.handle(), 1700, 2000);
    const AssetBench b(paths, "Exports");
    Session s(b.paths, window);
    ProjectSession fresh;
    fresh.set_target("stonebreak");
    std::string error;
    CHECK(fresh.save_as(b.root / "Exports.omp", "Exports", &error) && s.editor.open_project(b.root / "Exports.omp"));
    s.frames(4);
    AssetEditors& assets = s.editor.assets();

    // "Tools" has them behind the editor's own, the exports and the editors each below a line.
    std::string menu;
    auto listed = std::as_const(s.editor.known().menu_entries).all();
    std::ranges::stable_sort(listed, {}, &MenuEntry::order);
    for (const MenuEntry* const m : listed) {
        if (m->menu == "Tools" && m->command.starts_with("asset.")) menu += (m->separator ? "|" : "") + s.editor.known().commands.find(m->command)->title + " ";
    }
    CHECK(menu == "|Export SBO... Export SBE... |SBO Editor... SBE Editor... ");

    // 1. A model without a file is saved first.
    s.run("asset.sbo.export");
    CHECK(s.editor.status() == "Save model as .OMO before exporting to .SBO" && !assets.exporting("sbo"));
    s.key(ImGuiKey_Escape);
    CHECK(s.editor.open_path(b.root / "Door.omo"));
    s.run("asset.sbo.export");
    AssetHands h(s, "Export SBO");
    const std::string kInside = "Untitled Block";  // what the model calls itself, whatever its file is called
    CHECK(h.shows() && assets.exporting("sbo") && assets.exporting("sbo")->form.name == kInside && assets.exporting("sbo")->form.id == "stonebreak:untitled_block");
    if (!assets.exporting("sbo")) return;
    asset_window_size(Session::window("Export SBO")->Name);
    s.frames(2);

    // 2. What is missing is said, on its tab; states each with a file.
    h.part("##bar", "act.export");
    CHECK(assets.exporting("sbo") && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    // A number counts while it is typed. One that is taken is asked about before the author is missed.
    const auto number = [&]() { return assets.exporting("sbo")->form.forms["stonebreak.sbo-export.game-properties"]["numericId"]; };
    assets.show_tab("sbo", "Game Properties");
    s.frames(3);
    const auto free = number();
    ImGui::ActivateItemByID(h.in({"stonebreak.sbo-export.game-properties", "Numeric ID"}));
    GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
    s.frames(2);
    s.key(ImGuiKey_A, true);
    s.type("8");
    CHECK(number().as_number(0) == 8);  // water has it
    s.key(ImGuiKey_Enter);
    h.part("##bar", "act.export");
    CHECK(GImGui->OpenPopupStack.Size == 1);
    s.press(assetui::IdPopups::kConflict, {"I understand - override anyway"});
    s.press(assetui::IdPopups::kConflict, {"Override"});
    CHECK(assets.exporting("sbo") && GImGui->OpenPopupStack.empty());
    assets.exporting("sbo")->form.forms["stonebreak.sbo-export.game-properties"].set("numericId", free);
    assets.show_tab("sbo", "Metadata");
    s.frames(3);
    h.fill({"Object ID"}, "stonebreak:hatch");
    h.fill({"Object Name"}, "Hatch");
    h.fill({"Author"}, "Somebody");
    h.pick({"Object Type"}, {"Block"});
    assets.show_tab("sbo", "States");
    s.frames(3);
    h.press({"Enable named states"});
    CHECK(assets.exporting("sbo")->states.size() == 2 && assets.exporting("sbo")->states[0].name == "door");
    h.fill({1, "Name##state"}, "ajar");
    h.fill({1, "Source##state"}, to_utf8(b.root / "Door.omo").c_str());
    h.press({1, "Browse...##clip"});
    h.choose("Open Animation", b.root / "Swing.omanim");
    h.pick({1, "Loop mode##state"}, {1, "Loop"});
    CHECK(assets.exporting("sbo")->states[1].loop == asset::Loop::loop);
    h.press({"+ Add state"});
    h.part("##head0", "asset");
    h.choose("Open Model", b.root / "Door.omo");
    h.part("##head1", "default");
    CHECK(assets.exporting("sbo")->default_state == 1);
    h.part("##bar", "act.export");  // the third has nothing
    CHECK(assets.exporting("sbo") && assets.exporting("sbo")->states.size() == 3 && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    assets.exporting("sbo")->states.pop_back();

    // 3. It is written among the game's files and opens in its editor.
    h.part("##bar", "act.export");
    h.save_as("Export SBO", "SB_Hatch");
    const fs::path hatch = b.game / "sbo/blocks/SB_Hatch.sbo";
    CHECK(fs::exists(hatch) && !assets.exporting("sbo") && assets.document("sbo") && assets.document("sbo")->path() == hatch);
    const asset::AssetState made = b.read(s, "sbo", hatch);
    CHECK(made.id == "stonebreak:hatch" && made.states.size() == 2 && made.default_state == 1 && made.states[1].clip);

    // 4. An entity: files instead of the model's, by name.
    s.run("asset.sbe.export");
    AssetHands e(s, "Export SBE");
    CHECK(e.shows());
    asset_window_size(Session::window("Export SBE")->Name);
    s.frames(2);
    e.fill({"Author"}, "Somebody");
    assets.show_tab("sbe", "States");
    s.frames(3);
    e.press({"+ Add State##state_add"});
    e.press({"+ Add State##state_add"});
    e.fill({0, "##name"}, "idle");
    e.press({0, "Clip:", "Set..."});
    e.choose("Open Animation", b.root / "Swing.omanim");
    e.press({0, "Model:", "Set..."});
    e.choose("Open Model", b.root / "Door.omo");
    e.press({0, "Model:", "Clear"});
    e.press({1, "Remove"});
    assets.show_tab("sbe", "Variants");
    s.frames(3);
    e.press({"+ Add Variant##variant_add"});
    e.part("##bar", "act.export");
    CHECK(assets.exporting("sbe") && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));  // it has no name
    e.fill({0, "##name"}, "red");
    e.part("##bar", "act.export");
    e.save_as("Export SBE", "SB_Door");
    CHECK(!assets.exporting("sbe") && assets.document("sbe") && assets.document("sbe")->state().variants.size() == 1 && assets.document("sbe")->state().states[0].clip);

    // 5. A texture: an object without a model, whose mesh is made, and a texture container, which has no editor and one page.
    CHECK(s.editor.open_path(b.root / "Rod.omt"));
    s.frames(3);
    const auto entries = s.editor.textures().plugin_entries();
    CHECK(entries.size() == 3 && entries[0].title == "Export SBT..." && entries[1].title == "Export SBO..." && entries[2].title == "SBO Editor..." && entries[2].divided);
    s.run("asset.sbo.texture_export");
    CHECK(assets.exporting("sbo") && !assets.exporting("sbo")->model && assets.exporting("sbo")->form.type == "item");
    h.fill({"Author"}, "Somebody");
    h.press({"Object Type"});
    s.key(ImGuiKey_Escape);
    h.part("##bar", "act.export");
    h.save_as("Export SBO", "SB_Rod");
    const fs::path rod = b.game / "sbo/items/SB_Rod.sbo";
    CHECK(fs::exists(rod) && b.read(s, "sbo", rod).mesh);

    s.run("asset.sbt.texture_export");
    AssetHands t(s, "Export SBT");
    CHECK(t.shows() && assets.exporting("sbt"));
    t.fill({"Author"}, "Somebody");
    t.pick({"Texture Type"}, {"UI"});
    t.part("##bar", "act.export");
    t.choose("Export SBT", b.root);
    t.save_as("Export SBT", "rod");
    CHECK(fs::exists(b.root / "rod.sbt") && !assets.exporting("sbt"));

    // 6. That one is edited through the texture in it, and saving that writes it anew.
    s.editor.textures().close_documents();
    CHECK(s.editor.open_path(b.root / "rod.sbt") && s.editor.textures().active() && s.editor.textures().active()->path().filename() == "rod.omt");
    const std::string before = *read_file(b.root / "rod.sbt");
    if (paint::TextureDocument* const texture = s.editor.textures().active()) texture->add_layer("Shine");
    ImGui::SetWindowFocus(TextureWorkspace::kCanvas);
    s.frames(2);
    CHECK(s.editor.document() == s.editor.textures().active());
    s.run("file.save");
    CHECK(*read_file(b.root / "rod.sbt") != before && s.editor.status().starts_with("Saved"));
    s.run("asset.sbt.texture_export");
    t.part("##bar", "act.cancel");
    CHECK(!assets.exporting("sbt"));
}
