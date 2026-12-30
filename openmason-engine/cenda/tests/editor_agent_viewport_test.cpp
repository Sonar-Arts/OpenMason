// The tools for the camera, the gizmo and marks of the Model workspace against what the Java editor answered to the same calls. What pictures show is not looked at here.

#include "editor_agent_viewport.hpp"

#include "agent/args.hpp"
#include "agent/view_framing.hpp"
#include "agent/view_shapes.hpp"
#include "agent/view_sheet.hpp"

using namespace agent_test;

namespace {

struct Views {
    Headless home{"viewport", "projects/T/T"};
    HeadlessView view;
    ToolBox box;

    Views() {
        fs::copy(fixtures() / "rigging", home.project(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        Services s = home.services;
        s.view = &view;
        box.add(viewport_tools(s));
        ToolGroup around{"around", "What the calls need besides", {}};
        for (const char* const name : {"project_open", "scene_info"}) around.tools.push_back({name, "", Object{}, [](const Value&) -> Reply { return true; }});
        around.tools.push_back({"model_open", "", Object{}, [this](const Value& a) -> Reply {
                                    std::string error;
                                    if (!home.models.open(from_utf8(need_text(a, "file_path")), &error)) throw Refusal(error);
                                    return true;
                                }});
        box.add(std::move(around));
        home.models.create();
    }
    Value call(const std::string& tool, Object args = {}) { return agent_test::call(box, tool, Value(std::move(args))); }
};

void test_recorded() {
    Views v;
    Replay(v.box, v.home.home).run(fixtures() / "view_camera.json");
}

void test_every_tool_is_there() {
    Views v;
    for (const Tool& t : contract_group("core.viewport").tools) CHECK(!v.call(t.name)["error"].as_string().starts_with("not_ported"));
}

// Turning the camera is no change of the model, and somebody who walks goes round it from then on.
void test_looking() {
    Views v;
    v.view.eye.set_mode(Camera::Mode::walk);
    CHECK(v.call("viewport_camera_get")["value"]["mode"].as_string() == "first_person");
    CHECK(v.call("viewport_camera_set", {{"yaw", 90}})["value"]["mode"].as_string() == "arcball");
    CHECK(!v.home.models.model()->unsaved() && !v.home.models.model()->history().can_undo());
    v.view.panel = {300, 900};  // the narrower side counts
    const double upright = v.call("viewport_camera_frame", {{"point", Array{0, 0, 0}}})["value"]["distance"].as_number(0);
    v.view.panel = {900, 900};
    CHECK(upright > 2 * v.call("viewport_camera_frame", {{"point", Array{0, 0, 0}}})["value"]["distance"].as_number(0));
    v.view.open = false;
    CHECK(v.call("viewport_camera_get")["error"].as_string().starts_with("No model is open") && v.call("viewport_capture")["error"].as_string().starts_with("No model is open"));
}

void test_hands() {
    Views v;
    v.view.held = true;
    CHECK(v.call("viewport_gizmo", {{"mode", "scale"}})["error"].as_string().starts_with("busy: ") && v.view.tool.mode == Gizmo::Mode::move);
    CHECK(v.call("viewport_gizmo", {{"visible", true}})["value"]["visible"] == Value(true) && v.call("viewport_camera_get").find("value"));
}

// Marks go when their time is over, and not before they were seen.
void test_marks_in_time() {
    Views v;
    const Value sphere = Object{{"type", "sphere"}, {"center", Array{0, 0, 0}}, {"radius", 1}, {"seconds", 0.5}};
    const Value box = Object{{"type", "box"}, {"min", Array{0, 0, 0}}, {"max", Array{1, 1, 1}}};
    const auto lines = [&] { return v.call("viewport_debug_draw")["value"]["lines"].as_integer(-1); };
    v.call("viewport_debug_draw", {{"shapes", Array{sphere, box}}});
    CHECK(lines() == 96 + 12);
    CHECK(v.call("viewport_debug_draw", {{"shapes", Array{box, Object{{"type", "sphere"}}}}}).find("error") && lines() == 96 + 12);
    CHECK(v.call("viewport_debug_draw", {{"clear", true}, {"shapes", Array{box}}})["value"]["lines"].as_integer(-1) == 12);
}

void test_capture() {
    Views v;
    CHECK(v.call("viewport_capture")["picture"] == Value(true) && v.view.pictures == 1);
    const Reply r = v.box.find("viewport_capture")->run(Object{{"max_size", 100}});
    const auto side = [&](std::size_t at) { return static_cast<unsigned char>(r.picture->png[at + 2]) << 8 | static_cast<unsigned char>(r.picture->png[at + 3]); };
    CHECK(side(16) == 100 && side(20) == 56);
}

void test_sheet() {
    ViewSheet sheet(3, 2);
    const auto plain = [](unsigned char c) { return ViewSheet::Image{40, 30, std::vector<unsigned char>(40 * 30 * 4, c)}; };
    sheet.add(plain(255), "f1"), sheet.add(plain(200), ""), sheet.add(plain(100), "");
    const auto all = sheet.take();
    const auto at = [&](int x, int y) { return all.pixels[static_cast<std::size_t>(y * all.width + x) * 4]; };
    CHECK(all.width == 80 && all.height == 60 && at(0, 0) == 64 && at(39, 29) == 64 && at(30, 25) == 255 && at(70, 25) == 200 && at(20, 50) == 100 && at(60, 50) == 0);
    // The upper bar of the f, yellow, with a shadow.
    const std::size_t f = static_cast<std::size_t>(8 * all.width + 10) * 4;
    CHECK(all.pixels[f] == 255 && all.pixels[f + 1] == 255 && all.pixels[f + 2] == 0);
}

}  // namespace

int main() {
    test_recorded();
    test_every_tool_is_there();
    test_looking();
    test_hands();
    test_marks_in_time();
    test_capture();
    test_sheet();
    if (failures) std::fprintf(stderr, "%d failures\n", failures.load());
    return failures ? 1 : 0;
}
