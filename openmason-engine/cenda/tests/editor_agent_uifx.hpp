// What the tests of the ui_* and fx_* tools work in: a home folder with a project "T" and Stonebreak's plugin on a tree of its own (the files the calls were recorded with
// are copied there), and the desks without a window. The project is open from project_create on, as in the editor.
//
// The fixtures were recorded with ~/.cache/om-9/steps/uifx_*.py (duo.py): from the Java editor, but where it says "why".
#pragma once

#include "editor_agent_test.hpp"

#include "agent/fx_desk.hpp"
#include "agent/ui_desk.hpp"
#include "fx/fx_document.hpp"
#include "plugin/host.hpp"
#include "uidoc/game_ui.hpp"
#include "uidoc/picture.hpp"

namespace agent_test {

// Particles and glyphs are the same to the last bit only where the recording was made.
#if defined(__linux__) && defined(__x86_64__)
inline constexpr bool kSameNumbers = true;
#else
inline constexpr bool kSameNumbers = false;
#endif

struct UiFxHome {
    fs::path home;
    Contributions known;
    GameTargets targets{known.targets};
    PluginHost plugins{known, targets, fs::path()};
    MainThread main;
    WritePolicy policy = WritePolicy::never_ask;
    SaveSheetGate sheet;
    FileWriter files;
    bool open = false;
    std::unique_ptr<uidoc::GameUis> games;

    explicit UiFxHome(const std::string& name)
        : home(fresh(name)), files(main, WriteSandbox({[this] { return open ? project() : home / "projects"; }, [this] { return game(); }, [this] { return home / ".openmason/exports"; }}),
                                   [this] { return policy; }, &sheet, nullptr) {
        const fs::path from = MASON_EDITOR_FIXTURES, documents = UI_DOCUMENTS, tree = home / "game";
        fs::create_directories(tree / "sbo");
        fs::copy(fs::path(MASON_GAME_FIXTURES) / "fonts", tree / "fonts");
        fs::create_directories(tree / "ui");
        fs::copy(fs::path(MASON_GAME_FIXTURES) / "ui/fixtures", tree / "ui/fixtures");
        put(documents / "omui/pause_menu.omui", "UI/stonebreak/ui"), put(documents / "omui/stone_button.omui", "UI/stonebreak/ui/components");
        for (const char* f : {"scripted_pause.omui", "graph_pause.omui", "minigame.omui"}) put(documents / "script" / f, "UI/stonebreak/ui");
        put(documents / "omui/pause_menu.sbui", "in");
        for (const char* f : {"in/broken.omui", "in/broken.sbui"}) write_file(project() / f, "nothing");
        put(from / "textures/leaf-10x6.png", "UI/demo/art", "leaf.png"), put(from / "textures/names-24x16.omt", "UI/demo/art", "names.omt");
        for (const char* f : {"foreign.omfx", "library.omfx", "library-bad.omfx", "broken.omfx", "broken-zip.omfx", "dot.png", "leaf.png", "puff.omt", "broken.png", "broken.omt"}) put(from / "fx" / f, "FX");

        known.add_core_file_types();
        plugins.load({from / "plugins"});
        GameTarget& target = *known.targets.find("stonebreak");
        target.resources.environment.clear();
        target.resources.setting = [tree](std::string_view, std::string_view) { return to_utf8(tree); };
        targets.set_working_folder(home);
        games = std::make_unique<uidoc::GameUis>(known, targets);
    }
    ~UiFxHome() {
        std::error_code e;
        fs::remove_all(home, e);
    }
    UiFxHome(const UiFxHome&) = delete;
    UiFxHome& operator=(const UiFxHome&) = delete;

    fs::path project() const { return home / "projects/T"; }
    void open_project() {
        open = true;
        targets.project_opened("stonebreak");
        games->forget();
    }

private:
    static fs::path fresh(const std::string& name) {
        const fs::path p = WriteSandbox::canonical(fs::temp_directory_path() / ("mason-agent-" + name));
        fs::remove_all(p);
        fs::create_directories(p / "projects/T");
        return p;
    }
    void put(const fs::path& file, const std::string& folder, const std::string& name = {}) const {
        fs::create_directories(project() / folder);
        fs::copy_file(file, project() / folder / (name.empty() ? file.filename() : fs::path(name)));
    }
    std::optional<WriteGame> game() {
        const GameTarget* const t = targets.active();
        if (!t) return std::nullopt;
        return WriteGame{t->id, t->name, t->name_space, {t->folders.begin(), t->folders.end()}, targets.place(*t).tree, t->confirm_writes};
    }
};

// Of project_create only what recorded calls begin with.
class OneProject final : public ProjectDesk {
public:
    explicit OneProject(UiFxHome& home) : home_(home) {}
    Now now() override {
        Now n;
        n.open = home_.open;
        return n;
    }
    fs::path folder() override { return home_.home / "projects"; }
    std::vector<Template> templates() override { return {}; }
    std::vector<Target> targets() override { return {{"stonebreak", "Stonebreak", true}}; }
    std::vector<Known> recent() override { return {}; }
    std::vector<Known> in_folder() override { return {}; }
    std::optional<fs::path> create(const std::string& name, const fs::path& folder, const std::string&, const std::string&) override {
        home_.open_project();
        return folder / (name + ".omp");
    }
    bool open(const fs::path&) override { return false; }

private:
    UiFxHome& home_;
};

// The UI workspace, without one. Nobody looks at its previews: time only passes there when a tool lets it.
class HeadlessUis : public UiDesk {
public:
    explicit HeadlessUis(UiFxHome& home)
        : home_(home), project_([&home] { return home.open ? home.project() : fs::path(); }, [&home] { return &home.games->now()->game(); }), open_(project_, home.home / "recovery") {
        open_.stamps = [this](const uidoc::UiDocument& d) { return uidoc::view_stamps(d, view(const_cast<uidoc::UiDocument&>(d))); };
    }
    uidoc::Documents& documents() override { return open_; }
    uidoc::Stage& stage(uidoc::UiDocument& d) override {
        auto& s = shown_[d.serial()].stage;
        if (!s) s = std::make_unique<uidoc::Stage>(d, project_, uidoc::StageGame{[this] { return look(); }, [this](const uidoc::author::Archive& a) { return home_.games->now()->fixture(a); }});
        return *s;
    }
    uidoc::DocumentView& view(uidoc::UiDocument& d) override {
        auto& v = shown_[d.serial()].view;
        if (!v) v = std::make_unique<uidoc::DocumentView>(uidoc::restore_view(d));
        return *v;
    }
    uidoc::HostLook look() override { return home_.games->now()->look(); }
    uidoc::Documents::Opened open(const fs::path& file) override {
        project_.game();
        return open_.open(file);
    }
    cenda::omformat::RgbaImage picture(uidoc::UiDocument& d, const mason::ui::Metrics& frame) override { return uidoc::picture_of(*stage(d).screen(), frame); }
    void files_written() override { std::this_thread::sleep_for(std::chrono::milliseconds(3)); }  // what a crash leaves later is newer than the file

private:
    struct Shown {
        std::unique_ptr<uidoc::Stage> stage;
        std::unique_ptr<uidoc::DocumentView> view;
    };
    UiFxHome& home_;
    uidoc::ProjectContext project_;
    uidoc::Documents open_;
    std::map<std::uint64_t, Shown> shown_;  // goes first: stages know their documents
};

// Draws nothing, but says what it would miss.
class HeadlessFx final : public FxDesk {
public:
    explicit HeadlessFx(UiFxHome& home) : exporter_(home.known, home.targets) {}
    const fx::FxExporter& exporter() override { return exporter_; }
    cenda::omformat::RgbaImage picture(const std::shared_ptr<mfx_system>&, const std::shared_ptr<const fx::omfx::Document>& of, const Shot& shot, std::vector<std::string>& missing) override {
        last = shot;
        missing = fx::external_textures(*of);
        return {1, 1, {0, 0, 0, 255}};
    }
    Shot last;

private:
    fx::FxExporter exporter_;
};

}  // namespace agent_test
