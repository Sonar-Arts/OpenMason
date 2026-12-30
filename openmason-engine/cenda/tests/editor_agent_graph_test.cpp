// The tools animgraph_* (apps/editor/src/agent/graph_tools.cpp): the calls recorded from the Java editor, and what only this one has.

#include "editor_agent_motion.hpp"

using namespace agent_test;

namespace {

void test_preview() {
    Motion m("graph-preview");
    m.value("char_open", {{"model", m.in("Models/goblin.omo")}});
    m.value("char_auto_map");
    m.value("char_save");
    m.value("animgraph_open", {{"path", m.in("Graphs/preview.omanimgraph")}});
    auto& g = static_cast<HeadlessGraphs::Open&>(*m.graphs.graph());
    CHECK(!g.playing && m.graphs.shown == 1);
    const Object run{{"params", Object{{"speed", 2}}}, {"frames", 12}, {"restart", true}};
    const Value first = m.value("animgraph_evaluate", run);
    CHECK(first["nodes"].array() && m.value("animgraph_evaluate", run) == first);
    // A rehearsal: the same numbers as from the beginning, and the one that is seen stays where it is, also for whom it is played to.
    const std::vector<float> skin(g.preview.skin(), g.preview.skin() + g.preview.character()->joints().size() * 16);
    CHECK(m.value("animgraph_evaluate", {{"frames", 12}, {"headless", true}}) == first);
    CHECK(std::equal(skin.begin(), skin.end(), g.preview.skin()) && m.value("animgraph_evaluate", {{"frames", 0}}) == first);
    g.playing = true;
    m.value("animgraph_evaluate", {{"frames", 1}, {"headless", true}});
    CHECK(g.playing);
    m.value("animgraph_evaluate", {{"frames", 1}});
    CHECK(!g.playing);
    // Setting it up is one step.
    History& h = g.history();
    m.value("animgraph_preview", {{"character", "Models/SB_Goblin.sbe"}, {"slots", Object{{"idle", "model:Idle"}, {"walk", Value()}}}});
    CHECK(g.state()->character == "Models/SB_Goblin.sbe" && !g.state()->clips.contains("walk") && g.state()->clips.at("idle") == "model:Idle");
    CHECK(h.undo_label() == "preview setup" && h.undo() && !h.can_undo() && g.state()->character == "Characters/goblin.omchar");
}

// A file that was chosen by its whole path is named from the project once the graph has a place; operations about the preview still mean the same file then.
void test_preview_paths() {
    Motion m("graph-paths");
    m.value("animgraph_new", {{"name", "Paths"}});
    m.value("animgraph_preview", {{"character", m.in("Models/goblin.omo")}});
    m.value("animgraph_save");
    CHECK(m.value("animgraph_preview")["character"].as_string() == "Models/goblin.omo");
    CHECK(m.value("animgraph_get")["preview"]["character"].as_string() == "Models/goblin.omo");
    const Value preview = Object{{"character", m.in("Models/goblin.omo")}, {"later", 7}, {"slots", Object{{"a", "file:" + m.in("Clips/Idle.omanim")}}}};
    m.value("animgraph_apply", {{"ops", Array{Object{{"op", "editor"}, {"key", "preview"}, {"value", preview}}}}});
    CHECK(m.value("animgraph_get", {{"section", "json"}})["editor"]["preview"] == preview);
}

void test_hands() {
    Motion m("graph-hands");
    m.value("animgraph_new");
    m.graphs.held = true;
    CHECK(m.refusal("animgraph_apply", {{"ops", Array{}}}).starts_with("busy: ") && m.refusal("animgraph_undo").starts_with("busy: "));
    m.value("animgraph_get");
}

}  // namespace

int main() {
    replay("graph");
    replay("graph_files");
    replay("graph_reload");
    test_preview();
    test_preview_paths();
    test_hands();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
