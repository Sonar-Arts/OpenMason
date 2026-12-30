// The tools for bones, sockets, weights, shape keys and vertex groups against what the Java editor answered to the same calls, and what only this
// editor has: one history for all of a model.
//
// fixtures/editor/agent/rigging: parts.omo and rigged.omo with five parts, grid.omo with one of 3174 vertices, all saved by the Java editor.

#include "editor_agent_test.hpp"

#include "agent/args.hpp"

#include <thread>

using namespace agent_test;

namespace {

// What the calls need besides: a file that is opened and saved, a vertex that is moved, undo. The tools for those have tests of their own.
ToolGroup around(Headless& h) {
    ToolGroup g{"around", "What the calls need besides", {}};
    const auto tool = [&](const char* name, std::function<void(const Value&)> run) {
        g.tools.push_back({name, "", Object{}, [run = std::move(run)](const Value& a) -> Reply { return run(a), true; }});
    };
    const auto model = [&h] { return need_model(&h.models); };
    tool("project_open", [](const Value&) {});
    tool("model_open", [&h](const Value& a) {
        std::string error;
        if (!h.models.open(from_utf8(need_text(a, "file_path")), &error)) throw Refusal(error);
    });
    tool("model_save", [model](const Value& a) {
        std::string error;
        if (model()->save_as(from_utf8(need_text(a, "file_path")), &error) != SaveResult::saved) throw Refusal(error);
    });
    tool("part_move", [model](const Value& a) {
        const auto d = model();
        const auto part = static_cast<std::int32_t>(part_named(*d->state(), need_text(a, "id_or_name"))), vertex = need_int(a, "index");
        med_geometry now{};
        med_part_geometry(d->model(), part, &now);
        auto to = need_vec3(a, "xyz");
        for (std::size_t k = 0; k < 3; ++k) to[k] += now.positions[static_cast<std::size_t>(vertex) * 3 + k];
        d->edit("Move Vertex", [&](MeshDocument::Edit& e) { e.check(med_part_move_vertex(e.model(), part, vertex, to.data(), e.change())); });
    });
    tool("rename_part", [model](const Value& a) {
        const auto d = model();
        const auto part = static_cast<std::int32_t>(part_named(*d->state(), need_text(a, "id_or_name")));
        d->edit("Rename Part", [&](MeshDocument::Edit& e) { e.check(med_part_rename(e.model(), part, need_text(a, "new_name").c_str())); });
    });
    tool("undo", [model](const Value&) { CHECK(model()->history().undo()); });
    tool("redo", [model](const Value&) { CHECK(model()->history().redo()); });
    return g;
}

struct Rig {
    Headless home{"rig", "projects/T/T"};
    ToolBox box;

    explicit Rig(const char* file = nullptr) {
        fs::copy(fixtures() / "rigging", home.project(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        box.add(bone_tools(home.services));
        box.add(skin_tools(home.services));
        box.add(socket_tools(home.services));
        box.add(around(home));
        home.models.create();
        if (file) call("model_open", {{"file_path", to_utf8(home.project() / file)}});
    }
    Value call(const std::string& tool, Object args = {}) { return agent_test::call(box, tool, Value(std::move(args))); }
    MeshDocument& model() { return *home.models.model(); }
    std::string next_undo() { return model().history().undo_label(); }
};

void test_recorded() {
    for (const char* const name : {"rig_bones", "rig_sockets", "rig_weights", "rig_weights2", "rig_keys", "rig_groups", "rig_capture", "rig_undo"}) {
        Rig r;
        Replay(r.box, r.home.home).run(fixtures() / (std::string(name) + ".json"));
    }
}

void test_every_tool_is_there() {
    Rig r;
    for (const char* const group : {"core.bones", "core.skin", "core.attachments"}) {
        for (const Tool& t : contract_group(group).tools) CHECK(!r.call(t.name)["error"].as_string().starts_with("not_ported"));
    }
}

void test_one_step_each() {
    Rig r("rigged.omo");
    CHECK(!r.model().history().can_undo());
    r.call("bone_create", {{"name", "tail"}});
    CHECK(r.next_undo() == "Create Bone: tail");
    r.call("bone_clear");
    CHECK(r.next_undo() == "Clear Bones" && r.model().state()->bones.empty());
    r.call("attach_create", {{"name", "here"}});
    r.call("skin_clear");
    CHECK(r.next_undo() == "Clear Weights" && r.model().state()->parts[0].weighted == 0);
    r.call("vgroup_set", {{"name", "covered"}, {"rename", "x"}, {"part", "body"}, {"vertices", Array{5}}});
    r.call("morph_set", {{"name", "smile"}, {"rename", "y"}, {"max", 2}});
    // In the order they were made, whatever they were on.
    for (const char* const label : {"Shape Key", "Vertex Group", "Clear Weights", "Create Socket: here", "Clear Bones", "Create Bone: tail"}) {
        CHECK(r.next_undo() == label);
        r.model().history().undo();
    }
    CHECK(!r.model().history().can_undo() && !r.model().unsaved());
    CHECK(r.model().state()->bones.size() == 4 && r.model().state()->parts[0].weighted == 24);

    // What changes nothing, or is refused, is no step.
    r.call("bone_rename", {{"id_or_name", "spine"}, {"new_name", "spine"}});
    r.call("morph_set", {{"name", "smile"}, {"rename", "z"}, {"min", 5}});
    r.call("morph_set", {{"name", "smile"}, {"value", 0.5}});
    r.call("skin_set_weights", {{"part", "body"}, {"entries", Array{Object{{"vertex", 0}, {"joints", Array{"hat"}}, {"weights", Array{1}}}, Object{{"vertex", 99}}}}});
    r.call("bone_select", {{"id_or_name", "spine"}});
    CHECK(!r.model().history().can_undo() && r.model().state()->keys[0].name == "smile");
}

void test_captured_key_is_one_step() {
    Rig r("rigged.omo");
    const auto positions = [&] {
        med_geometry g{};
        med_part_geometry(r.model().model(), 3, &g);
        return std::vector<float>(g.positions, g.positions + std::ptrdiff_t{g.vertex_count} * 3);
    };
    const auto at_rest = positions();
    const Value move = Object{{"id_or_name", "Head"}, {"index", 0}, {"xyz", Array{0.1, 0, 0}}};
    for (const bool keep : {false, true}) {
        r.call("morph_capture", {{"mode", "begin"}});
        r.call("part_move", *move.object());
        const auto moved = positions();
        CHECK(moved != at_rest);
        const Value made = r.call("morph_capture", {{"mode", "mesh"}, {"name", "new"}, {"keep_mesh", keep}});
        CHECK(made["value"]["restored_parts"].as_integer(-1) == (keep ? 0 : 1));
        CHECK(positions() == (keep ? moved : at_rest) && r.model().state()->key("new") == 2);
        r.model().history().undo();
        CHECK(positions() == moved && r.model().state()->key("new") == -1);
        r.model().history().undo();
        CHECK(positions() == at_rest);
    }
}

void test_many_rows() {
    Rig r("grid.omo");
    const std::string part = r.model().state()->parts[0].name;
    CHECK(r.model().state()->parts[0].vertices == 3174);
    const auto cut = [&](const Value& answer, const char* rows) {
        const Value& v = answer["value"];
        CHECK(v["truncated"].as_bool(false) && v[rows].array() && v[rows].array()->size() == 512);
    };
    cut(r.call("skin_get_weights", {{"part", part}}), "vertices");
    cut(r.call("morph_list", {{"key", "up"}, {"part", part}}), "rows");
    cut(r.call("vgroup_list", {{"group", "all"}, {"part", part}}), "rows");
    Array all;
    for (int i = 0; i < 600; ++i) all.emplace_back(i);
    const Value listed = r.call("skin_get_weights", {{"part", part}, {"vertices", std::move(all)}});
    CHECK(listed["value"]["vertices"].array()->size() == 600 && !listed["value"].find("truncated"));
}

// A corner of a cube is three vertices of the part, and one row in the file. Java kept only what was said of the first, and lost the rest with the save.
void test_every_vertex_of_a_point_is_saved() {
    Rig r("rigged.omo");
    const auto rows = [&](const char* tool, Object args, const char* list) { return r.call(tool, std::move(args))["value"][list]; };
    r.call("skin_clear");
    for (int v = 0; v < 24; ++v) {
        const std::string name = "one " + std::to_string(v);
        r.call("vgroup_set", {{"name", name}, {"create", true}, {"part", "body"}, {"vertices", Array{v}}, {"weights", Array{0.5}}});
        r.call("morph_capture", {{"mode", "deltas"}, {"name", name}, {"part", "body"}, {"vertices", Array{v}}, {"deltas", Array{0, 0.25, 0}}});
        CHECK(rows("vgroup_list", {{"group", name}, {"part", "body"}}, "rows").array()->size() == 3);
        CHECK(rows("morph_list", {{"key", name}, {"part", "body"}}, "rows").array()->size() == 3);
    }
    r.call("skin_set_weights", {{"part", "body"}, {"entries", Array{Object{{"vertex", 23}, {"joints", Array{"spine"}}, {"weights", Array{1}}}}}});
    const std::string file = to_utf8(r.home.project() / "again.omo");
    r.call("model_save", {{"file_path", file}});
    r.home.models.documents.close_all();
    r.call("model_open", {{"file_path", file}});
    CHECK(r.model().state()->parts[0].weighted == 3);
    for (int v = 0; v < 24; ++v) {
        const std::string name = "one " + std::to_string(v);
        const Value members = rows("vgroup_list", {{"group", name}, {"part", "body"}}, "rows"), moved = rows("morph_list", {{"key", name}, {"part", "body"}}, "rows");
        CHECK(members.array() && members.array()->size() == 3 && members.array()->at(0)["w"].as_number(0) == 0.5);
        CHECK(moved.array() && moved.array()->size() == 3);
    }
    // All of a point goes at once.
    r.call("vgroup_set", {{"name", "one 23"}, {"part", "body"}, {"vertices", Array{23}}, {"unassign", true}});
    CHECK(r.call("vgroup_list", {{"group", "one 23"}, {"part", "body"}})["value"]["rows"].array()->empty());
}

void test_what_is_chosen() {
    Rig r("rigged.omo");
    const auto spine = r.model().state()->bones[0].id, face = r.model().state()->sockets[0].id;
    r.home.models.choose({{"a part"}, "", ""});
    r.call("bone_select", {{"id_or_name", "spine"}});
    r.call("attach_select", {{"id_or_name", "FACE"}});
    CHECK(r.home.models.chosen.bone == spine && r.home.models.chosen.socket == face && r.home.models.chosen.parts.size() == 1);
    r.call("bone_delete", {{"id_or_name", "hat"}});
    CHECK(r.home.models.chosen.bone == spine);
    r.call("bone_delete", {{"id_or_name", "spine"}});
    r.call("attach_delete", {{"id_or_name", "face"}});
    CHECK(r.home.models.chosen.bone.empty() && r.home.models.chosen.socket.empty());
    const Value made = r.call("attach_create", {{"name", "new"}});
    CHECK(r.home.models.chosen.socket == made["value"]["id"].as_string());
    r.call("attach_clear");
    CHECK(r.home.models.chosen.socket.empty());
}

void test_hidden_groups_are_told() {
    Rig r("rigged.omo");
    r.home.models.shown.hide("covered", true);
    CHECK(r.call("vgroup_list")["value"]["groups"].array()->at(0)["hidden"].as_bool(false));
    CHECK(r.call("vgroup_set", {{"name", "covered"}, {"rename", "under"}})["value"]["group"]["hidden"].as_bool(false));
}

void test_not_now() {
    Rig r("rigged.omo");
    r.model().begin("A drag");
    CHECK(r.call("bone_clear")["error"].as_string().starts_with("busy: "));
    CHECK(r.call("skin_info")["error"].as_string().starts_with("busy: "));
    r.model().cancel();
    r.home.models.documents.close_all();
    for (const char* const tool : {"bone_list", "attach_list", "skin_info", "morph_list", "vgroup_list"}) CHECK(r.call(tool)["error"].as_string().starts_with("No model is open"));
}

void test_from_another_thread() {
    Rig r("rigged.omo");
    std::atomic<bool> done = false;
    Value got;
    std::thread caller([&] {
        got = r.call("bone_rename", {{"id_or_name", "spine"}, {"new_name", "back"}});
        done = true;
    });
    while (!done) r.home.main.pump();
    caller.join();
    CHECK(got["value"]["name"].as_string() == "back" && r.model().state()->bones[0].name == "back");
}

}  // namespace

int main() {
    test_recorded();
    test_every_tool_is_there();
    test_one_step_each();
    test_captured_key_is_one_step();
    test_many_rows();
    test_every_vertex_of_a_point_is_saved();
    test_what_is_chosen();
    test_hidden_groups_are_told();
    test_not_now();
    test_from_another_thread();
    if (failures) std::fprintf(stderr, "%d failures\n", failures.load());
    return failures ? 1 : 0;
}
