// The desks of the Animation, Animation Graph and Character workspaces without a window, and a project to work in: what the recorded calls of anim*.json, graph*.json and char*.json were made on.
#pragma once

#include "editor_agent_test.hpp"

#include "agent/animation_desk.hpp"
#include "agent/character_desk.hpp"
#include "agent/graph_desk.hpp"
#include "plugin/host.hpp"
#include "plugin/source.hpp"

namespace agent_test {

template <typename Desk>
class HeadlessDocuments : public Desk {
public:
    HeadlessDocuments(const Contributions& known, fs::path project) : known_(known), project_(std::move(project)) {}
    DocumentSet all;
    bool held = false;
    int shown = 0, written = 0;

    DocumentSet& documents() override { return all; }
    const Contributions& known() const override { return known_; }
    fs::path project() const override { return project_; }
    bool busy() const override { return held; }
    void show() override { ++shown; }
    void saved(const Document&) override { ++written; }

private:
    const Contributions& known_;
    fs::path project_;
};

class HeadlessAnimations final : public HeadlessDocuments<AnimationDesk> {
public:
    using HeadlessDocuments::HeadlessDocuments;
    struct Open final : AnimationDocument {
        using AnimationDocument::AnimationDocument;
        AnimationPlayer player{*this};
    };
    AnimationPlayer& player(AnimationDocument& a) override { return static_cast<Open&>(a).player; }
    std::shared_ptr<AnimationDocument> make(const AnimationDocument::Source& source, const fs::path& model) override { return std::make_shared<Open>(source, model, project(), known()); }
};

class HeadlessGraphs final : public HeadlessDocuments<GraphDesk> {
public:
    using HeadlessDocuments::HeadlessDocuments;
    struct Open final : GraphDocument {
        template <typename From>
        Open(const From& from, const fs::path& project, const Contributions& known) : GraphDocument(from, project), preview(*this, known) {}
        GraphPreview preview;
        bool playing = false;
    };
    GraphPreview& preview(GraphDocument& g) override { return static_cast<Open&>(g).preview; }
    void hold(GraphDocument& g) override { static_cast<Open&>(g).playing = false; }
    std::shared_ptr<GraphDocument> make(const fs::path& file) override { return std::make_shared<Open>(file, project(), known()); }
    std::shared_ptr<GraphDocument> make(const GraphDocument::New& start) override { return std::make_shared<Open>(start, project(), known()); }
};

class HeadlessCharacters final : public HeadlessDocuments<CharacterDesk> {
public:
    using HeadlessDocuments::HeadlessDocuments;
    std::shared_ptr<CharacterDocument> make(const fs::path& file) override { return std::make_shared<CharacterDocument>(file, project(), known()); }
};

// {home}/projects/T is the project. In it: the goblin and the player as models, the goblin's clips, and the animations, graphs and characters among the fixtures.
struct Motion {
    Headless base;  // for its folder, which goes with it
    const fs::path home = base.home, project = home / "projects/T";
    Contributions known;
    GameTargets targets{known.targets};
    PluginHost host{known, targets, home / "settings"};
    WritePolicy policy = WritePolicy::never_ask;
    FileWriter files{base.main, WriteSandbox({[this] { return project; }, [this] { return std::optional(WriteGame{"stonebreak", "Stonebreak", "stonebreak", {}, home / "game", true}); }, [this] { return home / ".openmason/exports"; }}),
                     [this] { return policy; }, nullptr, nullptr};
    HeadlessAnimations animations{known, project};
    HeadlessGraphs graphs{known, project};
    HeadlessCharacters characters{known, project};
    ToolBox tools;

    explicit Motion(const std::string& name) : base(name) {
        const fs::path fixtures = MASON_EDITOR_FIXTURES, mobs = fs::path(MASON_GAME_FIXTURES) / "sbe/Mobs";
        host.load({fixtures / "plugins"});
        fs::create_directories(home / "game");
        for (const char* const folder : {"Models", "Clips", "Animations", "Graphs", "Characters"}) fs::create_directories(project / folder);
        std::string error;
        for (const auto& [container, model] : {std::pair{"SB_Goblin.sbe", "goblin.omo"}, {"SB_Player.sbe", "SB_Player.omo"}}) {
            const auto archive = open_archive(mobs / container, &error);
            put("Models/" + std::string(model), archive->read("model.omo").value());
            for (const std::string& entry : archive->list("")) {
                if (std::string_view(container) == "SB_Goblin.sbe" && entry.ends_with("/clip.omanim")) put("Clips/" + to_utf8(from_utf8(entry).parent_path().filename()) + ".omanim", *archive->read(entry));
            }
        }
        for (const char* const container : {"SB_Goblin.sbe", "SB_Cow.sbe"}) put("Models/" + std::string(container), read_file(mobs / container).value());
        put("Models/cube.omo", read_file(fixtures / "animations/cube.omo").value());
        for (const auto& [from, to, extension] : {std::tuple{"animations", "Animations", ".omanim"}, {"graphs", "Graphs", ".omanimgraph"}, {"characters", "Characters", ".omchar"}}) {
            for (const auto& f : fs::directory_iterator(fixtures / from)) {
                if (f.path().extension() == extension) put(std::string(to) + "/" + to_utf8(f.path().filename()), read_file(f.path()).value());
            }
        }
        put("Characters/broken.omchar", "x"), put("Animations/broken.omanim", "x"), put("Graphs/broken.omanimgraph", "{"), put("Models/note.txt", "x");
        const Services s{.main = base.main, .files = files, .animations = &animations, .graphs = &graphs, .characters = &characters};
        tools.add(character_tools(s)), tools.add(animation_tools(s)), tools.add(graph_tools(s));
    }

    void put(const std::string& file, const std::string& bytes) const { CHECK(write_file(project / from_utf8(file), bytes)); }
    std::string in(const std::string& file) const { return to_utf8(project / from_utf8(file)); }
    std::string bytes(const std::string& file) const { return read_file(project / from_utf8(file)).value_or("(none)"); }

    // What it answers, and what it refuses.
    Value value(const std::string& tool, Object args = {}) const {
        const Value out = call(tools, tool, std::move(args));
        if (!out.find("value")) std::fprintf(stderr, "%s: %s\n", tool.c_str(), out["error"].as_string().c_str()), ++failures;
        return out["value"];
    }
    std::string refusal(const std::string& tool, Object args = {}) const { return call(tools, tool, std::move(args))["error"].as_string(); }
};

inline void replay(const char* name) {
    const Motion m(name);
    Replay(m.tools, m.home).run(fixtures() / (std::string(name) + ".json"));
}

}  // namespace agent_test
