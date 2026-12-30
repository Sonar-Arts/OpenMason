// The tools anim_* (apps/editor/src/agent/animation_tools.cpp): the calls recorded from the Java editor, and what only this one has.

#include "editor_agent_motion.hpp"

using namespace agent_test;

namespace {

// While a clip plays somebody sees it move; for tools it stays where they left it.
void test_playhead() {
    Motion m("animation-playhead");
    m.value("anim_new", {{"model", m.in("Models/goblin.omo")}});
    m.value("anim_transport", {{"action", "seek"}, {"time", 0.25}});
    m.value("anim_transport", {{"action", "play"}});
    AnimationPlayer& p = m.animations.player(*m.animations.animation());
    CHECK(p.playing);
    p.advance(0.5f);
    CHECK(std::abs(p.time() - 0.75f) < 1e-6f);
    CHECK(m.value("anim_get_info")["time"] == Value(0.25) && m.value("anim_get_pose")["time"] == Value(0.25));
    const Value paused = m.value("anim_transport", {{"action", "pause"}});
    CHECK(paused["time"] == Value(0.25) && !p.playing && p.time() == 0.25f);
    // Somebody else played it, and stopped: it is where that left it.
    p.playing = true;
    p.advance(0.25f);
    p.playing = false;
    CHECK(m.value("anim_get_info")["time"] == Value(0.5));
    // A clip that became shorter.
    m.value("anim_edit", {{"ops", Array{Object{{"op", "header"}, {"duration", 0.3}}}}});
    CHECK(m.value("anim_get_info")["time"] == Value(0.3));
}

void test_history_and_hands() {
    Motion m("animation-history");
    m.value("anim_new", {{"model", m.in("Models/goblin.omo")}});
    History& h = m.animations.animation()->history();
    CHECK(!h.can_undo() && m.animations.shown == 1);
    const Value key = Object{{"op", "key"}, {"joint", "neck"}, {"time", 0}, {"rot", Array{10, 0, 0}}}, marker = Object{{"op", "marker"}, {"name", "a"}, {"time", 0.5}};
    m.value("anim_edit", {{"ops", Array{key, marker}}, {"label", "Two"}});
    CHECK(h.undo_label() == "Two" && h.undo() && !h.can_undo() && m.animations.animation()->state()->markers.empty());
    m.animations.held = true;
    CHECK(m.refusal("anim_edit", {{"ops", Array{key}}}).starts_with("busy: ") && m.refusal("anim_open", {{"path", m.in("Animations/shapes.omanim")}, {"discard", true}}).starts_with("busy: "));
    m.value("anim_get_info");
    m.value("anim_open", {{"path", m.in("Animations/shapes.omanim")}});  // beside it, that is no harm
    CHECK(m.animations.all.all().size() == 2);
}

void test_files() {
    Motion m("animation-files");
    // Nothing changed: the same bytes; and what somebody else wrote meanwhile is not lost.
    m.value("anim_open", {{"path", m.in("Animations/finished.omanim")}});
    m.value("anim_save", {{"path", "Animations/copy"}});
    CHECK(m.bytes("Animations/copy.omanim") == m.bytes("Animations/finished.omanim") && m.animations.written == 1);
    m.put("Animations/copy.omanim", "another");
    const Value held = m.value("anim_save");
    CHECK(held["ok"] == Value(false) && held["reason"].as_string() == "write_failed" && held["message"].as_string().contains("overwrite:true"));
    CHECK(m.bytes("Animations/copy.omanim") == "another");
    CHECK(m.value("anim_save", {{"overwrite", true}})["ok"] == Value(true) && m.bytes("Animations/copy.omanim") == m.bytes("Animations/finished.omanim"));
    m.policy = WritePolicy::ask_never_in_project;
    CHECK(m.refusal("anim_save", {{"path", "Animations/finished"}}).starts_with("file_exists: "));
}

}  // namespace

int main() {
    replay("anim");
    replay("anim_files");
    replay("motion_beside");
    test_playhead();
    test_history_and_hands();
    test_files();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
