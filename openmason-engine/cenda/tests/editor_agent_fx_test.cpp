// The fx_* tools: calls recorded from the Java editor, and what it cannot show.
#include "editor_agent_uifx.hpp"

using namespace agent_test;

namespace {

struct World : UiFxHome {
    OneProject projects{*this};
    HeadlessFx fx{*this};
    ToolBox box;

    explicit World(const std::string& name) : UiFxHome(name) {
        const Services s{.main = main, .files = files, .projects = &projects, .fx = &fx};
        box.add(project_tools(s));
        box.add(fx_tools(s));
    }
    Value ask(const std::string& tool, Object args) { return call(box, tool, args); }
};

void replay(const std::string& name) {
    World w(name);
    Replay(w.box, w.home).run(fixtures() / (name + ".json"));
}

// No step may be lost: 64 are kept, and what is done from another thread meanwhile waits.
void test_history() {
    World w("fx-history");
    w.ask("fx_new", {{"id", "a"}});
    for (int i = 1; i <= 70; ++i) CHECK(w.ask("fx_set", {{"effects", Array{Object{{"name", "a"}, {"rate", i}}}}}).at_pointer("/value/ok").as_bool(false));
    CHECK(w.ask("fx_undo", {})["value"]["undo"].as_integer(0) == 63);
    std::vector<std::thread> all;
    for (int i = 0; i < 4; ++i) {
        all.emplace_back([&w, i] {
            for (int k = 0; k < 10; ++k) w.ask("fx_set", {{"emitters", Array{Object{{"name", "e" + std::to_string(i) + "_" + std::to_string(k)}, {"effect", "a"}}}}});
        });
    }
    for (std::thread& t : all) t.join();
    CHECK(w.ask("fx_get", {})["value"]["system"]["emitters"].array()->size() == 41);
}

// The rest of the frame of a capture that says nothing about it.
void test_shot() {
    World w("fx-shot");
    w.ask("fx_new", {{"id", "a"}, {"preset", "campfire"}});
    w.ask("fx_capture", {{"floor", 2}});
    CHECK(!w.fx.last.floor && w.fx.last.size == 512 && w.fx.last.yaw == 0.6f);  // it is only drawn at 0
    w.ask("fx_capture", {{"size", 9999}, {"yaw", 1}, {"distance", 3}});
    CHECK(w.fx.last.floor && w.fx.last.size == 1024 && w.fx.last.yaw == 1 && w.fx.last.distance == 3);
}

}  // namespace

int main() {
    replay("fx");
    replay("fx_files");
    if (kSameNumbers) replay("fx_play"), replay("fx_pictures");
    test_history();
    test_shot();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
