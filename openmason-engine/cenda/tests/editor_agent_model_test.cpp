// The tools for models, their files, what they look like and undo, on a model without a window: the calls of tests/fixtures/editor/agent/model_*.json, recorded from the Java editor.

#include "editor_agent_test.hpp"

using namespace agent_test;

namespace {

// The project and the game the calls were recorded with.
struct Editor {
    fs::path home;
    MainThread main;
    FileWriter files;
    HeadlessModels models;
    History* texture = nullptr;  // of the Texture Editor, and what it shows
    std::shared_ptr<const paint::Pixels> painted;
    Services services;
    ToolBox box;

    explicit Editor(const std::string& name)
        : home(WriteSandbox::canonical(fs::temp_directory_path() / ("mason-agent-" + name))),
          files(main, WriteSandbox({[this] { return home / "projects/T"; }, [this] { return std::optional(WriteGame{"stonebreak", "Stonebreak", "stonebreak", {}, home / "game", false}); },
                                    [this] { return home / ".openmason/exports"; }}),
                [] { return WritePolicy::never_ask; }, nullptr, nullptr),
          services{.main = main, .files = files, .models = &models,
                   .history = [this](std::string_view domain) { return domain == "texture" ? texture : nullptr; }, .painted = [this] { return painted; }} {
        fs::remove_all(home);
        for (const char* const folder : {"projects/T/in", "game", ".openmason/exports"}) fs::create_directories(home / folder);
        models.create();
        box.add(model_file_tools(services));
        box.add(model_tools(services));
        box.add(inspection_tools(services));
        ToolGroup meta = meta_tools(services);
        meta.handle("describe_api", [](const Value&) { return Reply::words(""); });
        box.add(std::move(meta));
        box.add(projects());
    }
    ~Editor() {
        std::error_code e;
        fs::remove_all(home, e);
    }

    // As far as the calls ask for one.
    ToolGroup projects() {
        ToolGroup g{"project", "The project there is", {}};
        const std::string file = to_utf8(home / "projects/T/T.omp"), all = to_utf8(home / "projects");
        g.tools.push_back({"project_create", "", Object{}, [file](const Value&) -> Reply {
                               return Object{{"opened", true}, {"name", "T"}, {"path", file}, {"target", "stonebreak"}, {"template", "blank"}};
                           }});
        g.tools.push_back({"project_info", "", Object{}, [this, file, all](const Value&) -> Reply {
                               return Object{{"screen", "editor"}, {"project_open", true}, {"name", "T"}, {"path", file}, {"target", "stonebreak"}, {"unsaved_project", false},
                                             {"unsaved_model", models.model()->unsaved()}, {"projects_folder", all}};
                           }});
        return g;
    }

    void put(const std::vector<std::string>& given) const {
        for (const std::string& f : given) fs::copy_file(fs::path(MASON_EDITOR_FIXTURES) / f, home / "projects/T/in" / fs::path(f).filename());
    }
    void replay(const std::string& name) { Replay(box, home).run(fixtures() / (name + ".json")); }
};

void test_calls() {
    for (const char* const name : {"model_parts", "model_geometry", "model_edges", "model_shading"}) Editor(name).replay(name);
    Editor files("model_files");
    files.put({"meshes/start.omo", "meshes/textures-32.omo", "fx/dot.png", "../import/quad.glb"});
    write_file(files.home / "projects/T/in/broken.omo", "no model");
    files.replay("model_files");
    Editor inspect("model_inspect");
    inspect.put({"meshes/textures-32.omo", "meshes/shapes-16.omo", "rigging/bones-30.omo", "rigging/skin-12.omo", "rigging/sockets-12.omo"});
    inspect.replay("model_inspect");
    Editor import("model_import");
    for (const char* const f : {"quad.glb", "animation.gltf", "morph_cube.gltf", "skin_strip.gltf", "skin_strip.bin", "model.obj", "model.mtl", "hierarchy.gltf", "textured_png.gltf", "bad_json.gltf",
                                "bad_index.obj", "truncated.glb"}) {
        import.put({std::string("../import/") + f});
    }
    import.put({"fx/dot.png", "fx/leaf.png", "fx/puff.omt", "fx/broken.png", "fx/broken.omt"});
    import.replay("model_import");
}

// What the Java editor has no part in.
void test_histories() {
    Editor e("model_histories");
    const auto error = [&](const char* tool, Value args) { return call(e.box, tool, args)["error"].as_string(); };
    const auto value = [&](const char* tool, Value args) { return call(e.box, tool, args)["value"]; };
    // Whatever is part of a model steps its one history.
    CHECK(value("create_part", Object{{"shape", "CUBE"}, {"name", "Box"}})["ok"].as_bool(false));
    CHECK(e.models.model()->state()->parts.size() == 2);
    for (const char* const domain : {"bone", "skin", "morph", "attach", "model"}) {
        CHECK(value("undo", Object{{"domain", domain}}) == Value(true) && e.models.model()->state()->parts.size() == 1);
        CHECK(value("redo", Object{{"domain", domain}}) == Value(true) && e.models.model()->state()->parts.size() == 2);
    }
    // One call is one step, however much it says.
    CHECK(value("part_transform", Object{{"id_or_name", "Box"}, {"origin", Array{1, 0, 0}}, {"translate", Array{1, 2, 3}}, {"rotate", Array{0, 90, 0}}})["ok"].as_bool(false));
    CHECK(value("undo", {}) == Value(true));
    CHECK(value("get_part", Object{{"id_or_name", "Box"}})["position"] == Value(Array{0.0, 0.0, 0.0}));
    // What is refused leaves nothing behind.
    const auto before = e.models.model()->bytes();
    CHECK(!error("set_part_geometry", Object{{"id_or_name", "Box"}, {"vertices", Array{0, 0, 0, 1, 0, 0, 1, 1, 0}}, {"indices", Array{0, 1, 2}}, {"triangle_to_face_id", Array{70'000'000}}}).empty());
    CHECK(e.models.model()->bytes() == before);
    // A locked part keeps its geometry.
    e.models.model()->edit("Lock", [](MeshDocument::Edit& d) { d.check(med_part_lock(d.model(), 1, 1)); });
    CHECK(value("set_part_geometry", Object{{"id_or_name", "Box"}, {"vertices", Array{0, 0, 0, 1, 0, 0, 1, 1, 0}}, {"indices", Array{0, 1, 2}}}).is_null());
    CHECK(value("list_parts", {})[""].is_null() && e.models.model()->state()->parts[1].vertices == 24);
    // Nothing else edits while somebody drags.
    e.models.model()->begin("Move");
    CHECK(error("delete_part", Object{{"id_or_name", "Box"}}).starts_with("busy: ") && error("undo", {}).starts_with("busy: "));
    e.models.model()->cancel();
}

// The second part is where Java's tools worked on the first one, or on nothing.
void test_other_parts() {
    Editor e("model_other_parts");
    const auto value = [&](const char* tool, Value args) { return call(e.box, tool, args)["value"]; };
    value("create_part", Object{{"shape", "PYRAMID"}, {"name", "First"}});
    value("create_part", Object{{"shape", "CUBE"}, {"name", "Second"}});
    // Where parts touch they are one mesh, here as in the window: what is done to such an edge is done to both.
    value("part_transform", Object{{"id_or_name", "Second"}, {"translate", Array{5, 0, 0}}});
    const auto mesh = [&](const char* part) { return write_json(value("part_mesh", Object{{"id_or_name", part}})); };
    const Value made = value("part_mesh", Object{{"id_or_name", "Second"}});
    CHECK(value("model_describe", Object{{"detail", "summary"}, {"part", "First"}})["totals"]["faces"] == Value(5));
    CHECK(value("model_describe", Object{{"detail", "summary"}, {"part", "Second"}})["totals"]["faces"] == Value(6));
    const std::string first = mesh("First");
    // Each square has four sides that can be split, and the line between its triangles, which cannot.
    int split = 0;
    for (int edge = 0; edge < 30; ++edge) {
        const Value cut = value("subdivide_edge", Object{{"id_or_name", "Second"}, {"edge_index", edge}, {"t", 0.5}});
        CHECK(mesh("First") == first);
        if (cut.is_null()) {
            CHECK(value("part_mesh", Object{{"id_or_name", "Second"}}) == made);
            continue;
        }
        ++split;
        CHECK(cut["newUniqueVertexId"].as_integer(-1) >= 0 && cut["newLocalVertexIndex"].as_integer(-1) >= 24);
        CHECK(!(value("part_mesh", Object{{"id_or_name", "Second"}}) == made));
        value("undo", {});
    }
    CHECK(split == 24);
}

void test_texture_editor() {
    Editor e("model_texture");
    StepHistory steps;
    int strokes = 1;
    steps.push({"Paint", [&] { --strokes; }, [&] { ++strokes; }, {}});
    e.texture = &steps;
    const auto step = [&](const char* tool) { return call(e.box, tool, Object{{"domain", "texture"}})["value"] == Value(true); };
    CHECK(step("undo") && strokes == 0 && !step("undo") && step("redo") && strokes == 1);
    paint::Pixels p(3, 2);
    p.put(1, 0, 0xFF00FF00u);
    e.painted = std::make_shared<const paint::Pixels>(p);
    const Value got = call(e.box, "sprite_mesh", Object{{"source", "texture_editor"}, {"output", "s"}, {"open", true}})["value"];
    CHECK(got["width"] == Value(3) && got["opaque_pixels"] == Value(1) && got["quads"] == Value(6) && got["open"]["opened"].as_bool(false));
    const Value seen = call(e.box, "model_describe", Object{{"detail", "faces"}, {"limit", 1}, {"texture", true}})["value"];
    CHECK(seen.at_pointer("/faces/0/texture/legend/0/hex").as_string() == "#00ff00" && seen.at_pointer("/faces/0/textureSize").as_string() == "3x2");
}

void test_saves() {
    Editor e("model_saves");
    // On a thread of its own, as for a client: the editor's cannot wait for an answer.
    const auto save = [&](const Value& args) {
        std::atomic<bool> done = false;
        Value out;
        std::thread client([&] { out = call(e.box, "model_save", args)["value"], done = true; });
        while (!done) e.main.pump(), std::this_thread::yield();
        client.join();
        return out;
    };
    // Nobody is there to be asked where a new one goes.
    CHECK(save({})["reason"].as_string() == "prompt_unavailable" && !save({})["ok"].as_bool(true));
    CHECK(save(Object{{"file_path", "a"}})["ok"].as_bool(false) && !e.models.model()->unsaved());
    CHECK(save({})["inPlace"].as_bool(false));
    CHECK(save(Object{{"prompt", true}})["reason"].as_string() == "prompt_unavailable");
    // Other models may be saved beside it, and it is this one's file from then on.
    CHECK(save(Object{{"file_path", "b"}})["ok"].as_bool(false) && e.models.model()->path().filename() == "b.omo");
    // Open already: the same document again, with what is not saved in it.
    call(e.box, "create_part", Object{{"shape", "CUBE"}, {"name", "Box"}});
    CHECK(call(e.box, "model_open", Object{{"file_path", "b"}})["value"]["opened"].as_bool(false));
    CHECK(e.models.model()->state()->parts.size() == 2 && e.models.model()->unsaved());
}

}  // namespace

int main() {
    test_calls();
    test_histories();
    test_other_parts();
    test_texture_editor();
    test_saves();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
