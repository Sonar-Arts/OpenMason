// The tools char_* (apps/editor/src/agent/character_tools.cpp): the calls recorded from the Java editor, and what only this one has.

#include "editor_agent_motion.hpp"

#include "agent/loose_args.hpp"

using namespace agent_test;

namespace {

void test_steps() {
    Motion m("character-steps");
    m.value("char_open", {{"model", m.in("Models/goblin.omo")}});
    History& h = m.characters.character()->history();
    m.value("char_auto_map");
    const auto step = [&](const char* label, const std::string& tool, Object args = {}) {
        m.value(tool, std::move(args));
        CHECK(h.undo_label() == label);
    };
    step("auto-map", "char_get");
    step("Hands", "char_edit", {{"ops", Array{Object{{"op", "pose"}, {"joint", "role:hand_l"}, {"rot", Array{1, 2, 3}}}, Object{{"op", "limit"}, {"joint", "wrist_l"}, {"min", Array{0, 0, 0}}, {"max", Array{1, 1, 1}}}}}, {"label", "Hands"}});
    step("mirror left", "char_mirror", {{"from", "left"}, {"what", Array{"limits"}}});
    step("place sockets", "char_sockets", {{"place", Array{"all"}}});
    step("reference pose", "char_reference_pose", {{"fit", "T"}, {"clear", true}});
    step("reference pose", "char_sockets");  // which only lists them
    // One operation that is refused: nothing of the others is left.
    const auto before = m.characters.character()->state();
    CHECK(m.refusal("char_edit", {{"ops", Array{Object{{"op", "goal"}, {"name", "x"}, {"joint", "neck"}}, Object{{"op", "goal"}, {"name", "y"}, {"joint", "nope"}}}}}) == "ops[1] (goal): no joint nope");
    CHECK(m.characters.character()->state()->goals.size() == before->goals.size() && h.undo_label() == "reference pose");
    CHECK(m.value("char_edit", {{"ops", Array{Object{{"op", "metrics"}, {"hip_height", 1}, {"width", "0.5"}}}}})["ok"] == Value(true));
    CHECK(m.value("char_get", {{"section", "metrics"}})["overridden"] == Value(Array{"width", "hip_height"}));
    m.characters.held = true;
    CHECK(m.refusal("char_undo").starts_with("busy: ") && m.refusal("char_close", {{"discard", true}}).starts_with("busy: "));
}

void test_loose() {
    CHECK(loose_number("0.5") == 0.5 && loose_number("x") == 0 && loose_number(true) == 1 && loose_number(Array{1}) == 0);
    CHECK(loose_flag("true") && loose_flag(2) && !loose_flag("yes") && !loose_flag(Value()));
    CHECK(loose_text(5) == "5" && loose_text(Object{}).empty() && loose_texts("a") == std::vector<std::string>{"a"} && loose_texts(Value()).empty());
    CHECK(without_nulls(Object{{"a", Value()}, {"b", Array{Value(), Object{{"c", Value()}}}}}) == Value(Object{{"b", Array{Value(), Object{}}}}));
}

}  // namespace

int main() {
    replay("char");
    replay("char_files");
    test_steps();
    test_loose();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
