// The tools for scenes against what the Java editor answered to the same calls, and what only this editor has: several scenes beside each other.
//
// fixtures/editor/agent/rigging has the models; fixtures/editor/agent/scenes: Old.omsc with two of them, as the Java editor saved it but for its names, Changed.omsc, where one
// of them is another file by now, and Lost.omsc, whose files are gone and which has its own copy of one alone.

#include "editor_agent_test.hpp"

#include "agent/scene_desk.hpp"

#include <thread>

using namespace agent_test;

namespace {

// What the scene viewer does, without one.
class HeadlessScenes final : public SceneDesk {
public:
    explicit HeadlessScenes(const fs::path& omp) {
        std::string error;
        CHECK(project_.save_as(omp, "T", &error));
        create();
    }
    DocumentSet documents;
    bool held = false;
    std::string seen;  // what the camera was sent to

    std::shared_ptr<SceneDocument> scene() override {
        for (const auto& d : documents.all()) {
            if (d.get() == documents.active()) return std::static_pointer_cast<SceneDocument>(d);
        }
        return nullptr;
    }
    SceneSelection& chosen() override {
        const auto s = scene();
        SceneSelection& chosen = chosen_[s.get()];
        for (const std::string& id : std::vector(chosen.ids())) {
            if (const SceneInstance* const i = s->instance(id); !i || s->is_missing(*i)) chosen.remove(id);
        }
        return chosen;
    }
    bool busy() override { return held; }
    fs::path project() const override { return project_.root(); }
    void create() override { documents.add(std::make_shared<SceneDocument>(project_, shelf_)); }
    bool open(const fs::path& file, std::string* error) override {
        if (const Document* const there = documents.find(file)) return documents.activate(there), true;
        try {
            documents.add(std::make_shared<SceneDocument>(project_, shelf_, file));
            return true;
        } catch (const std::exception& e) {
            *error = e.what();
            return false;
        }
    }
    void look_at_chosen() override { seen = scene()->instance(chosen().first())->name; }
    void look_at_all() override { seen = "all"; }

private:
    std::map<const SceneDocument*, SceneSelection> chosen_;
    ProjectSession project_;
    std::shared_ptr<ModelShelf> shelf_ = std::make_shared<ModelShelf>();
};

// {home}/projects/T is the project here.
struct Scenes {
    Headless base;
    const fs::path project = base.home / "projects/T";
    FileWriter files{base.main, WriteSandbox({[this] { return project; }, [this] { return std::optional(WriteGame{"stonebreak", "Stonebreak", "stonebreak", {}, base.home / "game", true}); },
                                              [this] { return base.home / ".openmason/exports"; }}), [] { return WritePolicy::never_ask; }, nullptr, nullptr};
    HeadlessScenes scenes{project / "T.omp"};
    ToolBox box;

    explicit Scenes(const std::string& name) : base(name) {
        fs::create_directories(project / "T/Sub"), fs::create_directories(base.home / "game");
        for (const char* const m : {"parts.omo", "rigged.omo"}) fs::copy_file(fixtures() / "rigging" / m, project / "T" / m);
        fs::copy_file(fixtures() / "rigging/parts.omo", project / "T/Sub/Well two.OMO");
        fs::copy(fixtures() / "scenes", project / "Scenes");
        CHECK(write_file(project / "T/broken.omo", "not a model\n") && write_file(project / "T/broken.omsc", "x\n"));
        box.add(scene_tools({.main = base.main, .files = files, .scenes = &scenes}));
        ToolGroup around{"around", "What the calls need besides", {}};
        around.tools.push_back({"project_open", "", Object{}, [](const Value&) -> Reply { return true; }});
        box.add(std::move(around));
    }
    Value call(const std::string& tool, Object args = {}) { return agent_test::call(box, tool, Value(std::move(args))); }
};

void test_recorded() {
    for (const char* const name : {"view_scene", "view_scene_files", "view_scene_old"}) {
        Scenes s(name);
        Replay(s.box, s.base.home).run(fixtures() / (std::string(name) + ".json"));
    }
}

void test_every_tool_is_there() {
    Scenes s("scene-tools");
    for (const Tool& t : contract_group("core.scene").tools) CHECK(!s.call(t.name)["error"].as_string().starts_with("not_ported"));
}

void test_beside_each_other() {
    Scenes s("scene-beside");
    const auto name = [&] { return s.call("scene_info")["value"]["name"].as_string(); };
    CHECK(s.call("scene_place", {{"omo_path", "T/parts.omo"}}).find("value"));
    CHECK(s.call("scene_new", {{"name", "Second"}})["value"]["instanceCount"].as_integer(9) == 0 && s.scenes.documents.all().size() == 2);
    // What was not saved is still there.
    CHECK(s.scenes.documents.all()[0]->unsaved());
    CHECK(s.call("scene_open", {{"path", "Old.omsc"}}).find("value") && name() == "Old Village" && s.scenes.documents.all().size() == 3);
    const auto old = s.scenes.scene();
    CHECK(s.call("scene_open", {{"path", "Changed.omsc"}}).find("value") && s.call("scene_open", {{"path", "Old.omsc"}}).find("value"));
    CHECK(s.scenes.scene() == old && s.scenes.documents.all().size() == 4);
}

// A placement is one step with all that was given, and comes back with it.
void test_steps() {
    Scenes s("scene-steps");
    const Value placed = s.call("scene_place", {{"omo_path", "T/parts.omo"}, {"position", Array{1, 2, 3}}, {"rotation", Array{0, 90, 0}}, {"scale", Array{2, 2, 2}}})["value"];
    const History& h = s.scenes.scene()->history();
    CHECK(h.undo_label() == "Place parts" && s.call("scene_undo")["value"]["canUndo"] == Value(false) && s.scenes.scene()->placed().empty());
    s.call("scene_redo");
    const Value again = s.call("scene_get", {{"id_or_name", placed["id"]}})["value"];
    CHECK(again["rotation"] == placed["rotation"] && again["scale"] == placed["scale"] && again["position"] == placed["position"]);
    CHECK(s.call("scene_focus")["value"]["ok"] == Value(true) && s.scenes.seen == "all");
    CHECK(s.call("scene_focus", {{"id_or_name", "parts"}})["value"]["ok"] == Value(true) && s.scenes.seen == "parts");
}

void test_hands() {
    Scenes s("scene-hands");
    s.call("scene_place", {{"omo_path", "T/parts.omo"}});
    s.scenes.held = true;
    for (const char* const t : {"scene_undo", "scene_redo", "scene_new"}) CHECK(s.call(t)["error"].as_string().starts_with("busy: "));
    CHECK(s.call("scene_place", {{"omo_path", "T/parts.omo"}})["error"].as_string().starts_with("busy: "));
    CHECK(s.call("scene_set_transform", {{"id_or_name", "parts"}, {"scale", Array{1, 1, 2}}})["error"].as_string().starts_with("busy: "));
    CHECK(s.call("scene_set_properties", {{"id_or_name", "parts"}, {"visible", false}})["error"].as_string().starts_with("busy: "));
    CHECK(s.call("scene_delete", {{"ids_or_names", Array{"parts"}}})["error"].as_string().starts_with("busy: "));
    CHECK(s.call("scene_list")["value"].array()->size() == 1);
}

// Somebody else wrote the file meanwhile: that is not thrown away without a word.
void test_changed_on_disk() {
    Scenes s("scene-changed");
    CHECK(s.call("scene_save", {{"path", "Mine"}})["value"]["path"].as_string().ends_with("Mine.omsc"));
    s.call("scene_place", {{"omo_path", "T/parts.omo"}});
    CHECK(write_file(s.scenes.scene()->path(), "somebody else's"));
    CHECK(s.call("scene_save")["error"].as_string().contains("Mine.omsc was changed on disk"));
    CHECK(read_file(s.scenes.scene()->path()) == "somebody else's");
    CHECK(s.call("scene_save", {{"path", "Mine"}, {"overwrite", true}})["value"]["dirty"] == Value(false));
    CHECK(read_file(s.scenes.scene()->path()) != "somebody else's");
}

// Nobody sits here who could be asked where it goes. Tools are called on a thread of their own.
void test_asking() {
    Scenes s("scene-asking");
    std::atomic<bool> done = false;
    Value answer;
    std::thread caller([&] {
        answer = s.call("scene_save", {{"prompt", true}})["value"];
        done = true;
    });
    while (!done) s.base.main.pump();
    caller.join();
    CHECK(answer["status"].as_string() == "declined" && answer["reason"].as_string() == "prompt_unavailable" && s.scenes.scene()->path().empty());
}

}  // namespace

int main() {
    test_recorded();
    test_every_tool_is_there();
    test_beside_each_other();
    test_steps();
    test_hands();
    test_changed_on_disk();
    test_asking();
    if (failures) std::fprintf(stderr, "%d failures\n", failures.load());
    return failures ? 1 : 0;
}
