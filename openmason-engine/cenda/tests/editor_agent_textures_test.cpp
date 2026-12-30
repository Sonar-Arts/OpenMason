// The tools for textures (tex_*, canvas_capture) and for those of faces (model_face_*), as the Java editor answered them, and what is only here.
#include "editor_agent_textures.hpp"

#include "agent/pixel_text.hpp"
#include "agent/texture_picture.hpp"

#include <future>

using namespace agent_test;

namespace {

struct Run {
    Headless h;
    HeadlessTextures textures;
    ToolBox box;

    explicit Run(const std::string& name) : h(name, "projects/T/T") {
        h.services.textures = &textures;
        add_neighbours(box, h, textures);
        box.add(texture_tools(h.services));
        box.add(face_texture_tools(h.services));
    }
    Value operator()(const std::string& tool, Object args = {}) { return call(box, tool, Value(std::move(args))); }
    std::string refusal(const std::string& tool, Object args = {}) { return (*this)(tool, std::move(args))["error"].as_string(); }
};

// On a thread of its own, as the server calls them: only there somebody can be asked.
Value from_afar(Run& run, const std::string& tool, Object args = {}) {
    auto answer = std::async(std::launch::async, [&] { return run(tool, args); });
    while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) run.h.main.pump();
    return answer.get();
}

Array ints(std::initializer_list<int> all) { return Array(all.begin(), all.end()); }

void as_recorded() {
    for (const char* const name : {"docs", "paint", "noise", "text", "palettes", "tool", "files", "undo", "faces", "open_face"}) {
        Run run(std::string("textures-") + name);
        if (name == std::string_view("faces")) run.h.models.create();  // as the editor begins
        Replay(run.box, run.h.home).run(fixtures() / (std::string("textures_") + name + ".json"));
        if (name != std::string_view("files")) continue;
        // What was written is what Java wrote; only the pictures in it are packed by another encoder.
        const fs::path java = fixtures() / "textures_files";
        const paint::TextureDocument theirs(java / "one.omt"), ours(run.h.project() / "Textures/one.omt");
        CHECK(theirs.layers().active_index() == ours.layers().active_index());
        CHECK(std::ranges::equal(theirs.layers().all(), ours.layers().all(), [](const paint::Layer& a, const paint::Layer& b) {
            return a.name == b.name && a.visible == b.visible && a.opacity == b.opacity && a.pixels->all() == b.pixels->all();
        }));
        CHECK(paint::read_picture(*read_file(java / "one.png")).all() == paint::read_picture(*read_file(run.h.project() / "one.png")).all());
    }
}

void one_step_each() {
    Run run("textures-steps");
    run("tex_open_editor", {{"width", 4}, {"height", 4}});
    const auto t = run.textures.front();
    const auto label = [&] { return t->history().undo_label(); };
    run("tex_fill", {{"color", ints({1, 2, 3, 255})}});
    CHECK(label() == "Fill Canvas");
    // Strokes from before a change of the layers are still undone where they were painted.
    run("tex_layer_add"), run("tex_layer_move", {{"from", 1}, {"to", 0}}), run("tex_fill", {{"color", ints({9, 9, 9, 100})}}), run("tex_layer_merge_down", {{"index", 1}});
    CHECK(label() == "Merge Layer Down" && t->layers().size() == 1);
    for (int i = 0; i < 4; ++i) CHECK(step_texture(&run.textures, false));
    CHECK(t->layers().size() == 1 && t->canvas().at(0, 0) == paint::pack(1, 2, 3, 255));
    CHECK(step_texture(&run.textures, false) && t->canvas().at(0, 0) == 0 && !step_texture(&run.textures, false) && !t->unsaved());
    for (int i = 0; i < 5; ++i) CHECK(step_texture(&run.textures, true));
    CHECK(!step_texture(&run.textures, true) && t->layers().size() == 1 && t->canvas().at(0, 0) != 0);
    // A refusal leaves nothing behind.
    const auto before = t->canvas().all();
    const std::size_t steps = static_cast<const StepHistory&>(t->history()).done();
    CHECK(run.refusal("tex_layer_set", {{"index", 0}, {"name", "x"}, {"opacity", 2}}) == "opacity must be in [0, 1]");
    CHECK(run.refusal("tex_line", {{"x0", 0}, {"y0", 0}, {"x1", 2'000'000'000}, {"y1", 0}, {"color", ints({1, 1, 1, 1})}}).starts_with("Coordinate 2000000000"));
    CHECK(static_cast<const StepHistory&>(t->history()).done() == steps && t->canvas().all() == before && t->layers().active().name == "Layer 2");
    // A shape may be as large as it wants: only what lies on the canvas takes time.
    CHECK(run("tex_rect", {{"rect", ints({-2'000'000'000, -5, 2'147'483'647, 2'147'483'647})}, {"color", ints({5, 5, 5, 255})}})["value"]["pixelsChanged"].as_integer(0) == 16);
    CHECK(run("tex_ellipse", {{"rect", ints({-1'000'000, -1'000'000, 2'000'000, 2'000'000})}, {"color", ints({6, 5, 5, 255})}})["value"]["pixelsChanged"].as_integer(0) == 16);
}

void somebody_is_there() {
    Run run("textures-busy");
    run("tex_open_editor", {{"width", 4}, {"height", 4}});
    run.textures.painting = true;
    CHECK(run.refusal("tex_fill", {{"color", ints({1, 2, 3, 255})}}).starts_with("busy: "));
    CHECK(run.refusal("tex_close_document").starts_with("busy: ") && run("tex_describe")["error"].is_null());
    run.textures.painting = false;
    // What somebody moves is put down before an agent paints.
    paint::Painter& hand = run.textures.hand;
    run("tex_fill", {{"color", ints({1, 2, 3, 255})}, {"rect", ints({0, 0, 1, 1})}}), run("tex_set_selection", {{"rect", ints({0, 0, 1, 1})}}), run("tex_set_tool", {{"tool", "move"}});
    hand.mouse({.at = {0, 0}, .left = true}), hand.mouse({.at = {2, 0}, .left = true}), hand.mouse({.at = {2, 0}});
    CHECK(hand.moving().floats());
    run("tex_set_selection"), run("tex_fill", {{"color", ints({9, 9, 9, 255})}, {"rect", ints({3, 3, 1, 1})}});
    CHECK(!hand.moving().floats() && run.textures.front()->canvas().at(2, 0) == paint::pack(1, 2, 3, 255) && run.textures.front()->canvas().at(0, 0) == 0);
}

void files() {
    Run run("textures-files");
    run("tex_open_editor", {{"width", 4}, {"height", 4}}), run("tex_fill", {{"color", ints({1, 2, 3, 255})}});
    CHECK(run("tex_save_project", {{"file_path", "project:a.omt"}})["value"]["ok"].as_bool(false));
    const fs::path file = run.h.project() / "a.omt";
    // Another program wrote to it: its work stays, unless the agent knows of it.
    CHECK(write_file(file, "mine"));
    run("tex_fill", {{"color", ints({4, 4, 4, 255})}});
    const Value kept = run("tex_save_project")["value"];
    CHECK(!kept["ok"].as_bool(true) && kept["reason"].as_string() == "write_failed" && read_file(file) == "mine");
    CHECK(run("tex_close_document", {{"save", true}})["value"]["closed"].as_bool(true) == false && run.textures.front());
    CHECK(run("tex_save_project", {{"file_path", "project:a.omt"}, {"overwrite", true}})["value"]["ok"].as_bool(false) && read_file(file) != "mine");
    // Somebody has to choose, and nobody is there.
    run("tex_open_editor", {{"width", 4}, {"height", 4}});
    CHECK(from_afar(run, "tex_save_project")["value"]["reason"].as_string() == "prompt_unavailable");
    CHECK(from_afar(run, "tex_export_png", {{"prompt", true}, {"file_path", "a"}})["value"]["status"].as_string() == "declined");
}

void open_faces() {
    Run run("textures-faces");
    run("project_create", {{"name", "T"}});
    run("tex_open_editor", {{"face_id", 1}});
    const auto model = run.h.models.model();
    run("tex_fill", {{"color", ints({1, 2, 3, 255})}}), run("model_face_get_region", {{"face_id", 1}, {"x", 0}, {"y", 0}, {"w", 1}, {"h", 1}});
    CHECK(model->history().undo_label() == "Paint Face 1");  // the model has it as a step of its own
    // A tool for the model paints under it: the texture follows.
    run("model_face_fill", {{"face_id", 1}, {"color", ints({7, 7, 7, 255})}});
    CHECK(model->history().undo_label() == "Face 1 Fill" && run.textures.front()->canvas().at(3, 3) == paint::pack(7, 7, 7, 255));
    model->history().undo(), run.textures.flush();
    CHECK(run.textures.front()->canvas().at(3, 3) == paint::pack(1, 2, 3, 255));
    CHECK(run("tex_close_document")["error"].is_null() && run.textures.models_saved == 1 && run.textures.faces.empty());
}

// Against pictures the Java editor made.
void pictures() {
    const auto java = [](const char* name) { return paint::read_picture(*read_file(fixtures() / "textures_pictures" / name)); };
    paint::Pixels art(6, 4);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 6; ++x) {
            if ((x * 7 + y * 5) % 4) art.put(x, y, paint::pack((x * 40 + y * 9) % 256, (y * 50 + x) % 256, (x * y * 13 + 60) % 256, (x + y) % 3 ? 255 : (x * 31 + y * 17) % 256));
        }
    }
    const auto drawn = [&](Object args) { return CanvasPicture::of(Value(std::move(args))).draw(art).all(); };
    CHECK(drawn({}) == java("checker.png").all());
    CHECK(drawn({{"grid", true}}) == java("grid.png").all());
    CHECK(drawn({{"background", "transparent"}}) == java("transparent.png").all());
    CHECK(drawn({{"background", "#ff8800"}, {"max_size", 64}}) == java("orange.png").all());
}

}  // namespace

int main() {
    as_recorded();
    one_step_each();
    somebody_is_there();
    files();
    open_faces();
    pictures();
    if (failures) std::fprintf(stderr, "%d failed\n", failures.load());
    return failures ? 1 : 0;
}
