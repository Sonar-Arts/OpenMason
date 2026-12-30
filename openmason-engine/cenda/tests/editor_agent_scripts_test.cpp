// Scripts (apps/editor/src/script, OpenMason #9): what the Java editor answered to op batches and to scripts in Python, which are in Lua here; the steps they
// leave in the histories; the library; and the runner without an editor.
#include "editor_agent_test.hpp"

#include "agent/script_desk.hpp"
#include "model/face_texture.hpp"
#include "script/headless.hpp"
#include "script/library.hpp"
#include "script/run.hpp"
#include "uidoc/op_batch.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>

using namespace agent_test;
using namespace mason::editor::script;

namespace {

class Desk final : public ScriptDesk {
public:
    explicit Desk(fs::path library) : library_(std::move(library)) {}
    std::shared_ptr<paint::TextureDocument> texture() override { return open; }
    std::vector<std::shared_ptr<uidoc::UiDocument>> ui_documents() override { return {}; }
    fs::path library() override { return library_; }
    bool show_window(const std::string&) override { return false; }
    std::shared_ptr<paint::TextureDocument> open;

private:
    fs::path library_;
};

struct Editor : Headless {
    explicit Editor(const std::string& name) : Headless(name), desk(home / ".openmason/scripts") {
        services.scripts = &desk;
        box.add(script_tools(services));
        box.add(script_library_tools(services));
        models.create();
    }
    Value lua(const std::string& source) { return call(box, "run_lua_script", Object{{"source", source}, {"include_trace", true}})["value"]; }
    Value ops(const std::string& json) { return call(box, "run_model_ops", Object{{"ops", json}})["value"]; }
    MeshDocument& model() { return *models.model(); }

    Desk desk;
    ToolBox box;
};

void replays() {
    for (const char* const name : {"scripts_ops", "scripts_lua", "scripts_paint", "scripts_canvas", "scripts_library"}) {
        Editor e(name);
        e.desk.open = std::make_shared<paint::TextureDocument>("Untitled-1", 12, 10);
        if (name == std::string_view("scripts_lua")) e.desk.open.reset();
        Replay(e.box, e.home).run(fixtures() / (std::string(name) + ".json"));
    }
}

std::string words(const Value& result) { return result["error"]["error"].as_string(); }

void one_step() {
    Editor e("scripts-steps");
    History& h = e.model().history();
    CHECK(e.lua("local b = om.box('b') b:faces('+y'):extrude(1) om.tex.create(b:faces('+z'), {size={4,4}, color={1,2,3}})")["ok"].as_bool(false));
    CHECK(h.undo_label() == "Run Script" && e.model().state()->parts.size() == 2 && e.model().file().pictures.size() == 1);
    CHECK(h.undo() && !h.can_undo() && e.model().state()->parts.size() == 1 && e.model().file().pictures.empty());
    CHECK(h.redo() && e.model().state()->parts.size() == 2 && e.model().file().pictures.size() == 1);

    // Pixels, too: painted, undone, and taken back when the script fails.
    const auto pixel = [&] { return paint::pixels_of(e.model().file().pictures.begin()->second->image).at(0, 0); };
    CHECK(e.lua("om.tex.of('b', 1):fill({200, 0, 0})")["ok"].as_bool(false) && pixel() == paint::pack(200, 0, 0, 255));
    CHECK(h.undo() && pixel() == paint::pack(1, 2, 3, 255) && h.redo());
    const std::string before = e.model().bytes();
    const Value failed = e.lua("om.tex.of('b', 1):fill({0, 0, 0})\nom.part('b'):delete()\nom.box('c')\nom.part('b')");
    CHECK(words(failed).starts_with("No part 'b'") && failed["error"]["line"] == Value(4) && !failed["error"]["hint"].is_null());
    CHECK(e.model().bytes() == before && !h.can_redo() && h.undo_label() == "Run Script");
    CHECK(words(e.ops(R"({"ops":[{"op":"create_part","shape":"cube","name":"x"},{"op":"remove_part","part":"nope"}]})")).starts_with("No part 'nope'") && e.model().bytes() == before);

    // A script that only looks leaves no step, and one that only edits UI documents needs no model.
    const auto revision = e.model().state()->parts.size();
    CHECK(e.lua("print(#om.parts())")["stdout"].as_string() == "2\n" && e.model().state()->parts.size() == revision);
    CHECK(only_edits_ui("local p = om.ui.create('Box')") && only_edits_ui("local om = require('om')\nom.ui.tree()") && !only_edits_ui("om.ui.tree() om.box('a')") &&
          !only_edits_ui("local o = om\no.ui.tree()") && !only_edits_ui("print(1)"));
}

void canvas_steps() {
    Editor e("scripts-canvas");
    auto t = e.desk.open = std::make_shared<paint::TextureDocument>("t", 4, 4);
    const auto stroke = std::make_shared<paint::Stroke>(t->layers().active().pixels);
    stroke->record(0, 0, 0, paint::kBlack);
    t->commit("Pencil", stroke);
    const auto looks = [&] { return t->layers().composite()->all(); };
    const auto before = looks();
    CHECK(e.lua("om.canvas.add_layer('x'):fill({9, 9, 9}) om.canvas.merge_down(1) om.canvas.add_layer('y')")["ok"].as_bool(false));
    const auto after = looks();
    CHECK(after != before && t->layers().size() == 2 && t->history().undo_label() == "Run Script (canvas)" && !e.model().history().can_undo());
    CHECK(t->history().undo() && looks() == before && t->layers().size() == 1);
    CHECK(t->history().undo() && looks() != before && t->history().redo() && looks() == before);  // the step before still paints on the same layer
    CHECK(t->history().redo() && looks() == after);
    const fs::path png = e.home / "a.png";
    const std::string save = "om.canvas.fill({1, 1, 1}):export('" + with_slashes(png) + "') ";
    CHECK(words(e.lua(save + "om.box('')")) == "part name is required" && looks() == after && !fs::exists(png) && t->history().undo_label() == "Run Script (canvas)");
    CHECK(e.lua(save)["files"].array()->size() == 1 && fs::exists(png));
    CHECK(paint::read_picture(*read_file(png)).at(3, 3) == paint::pack(1, 1, 1, 255));
}

// om.ui on a document that is just there.
class OneDocument final : public UiTarget {
public:
    OneDocument() : document(empty(), uidoc::UiDocument::Origin::fresh) {}
    Value apply(const Text&, const Value& batch) override {
        before_ = document.checkpoint();
        last = batch;
        if (!document.execute(uidoc::OpBatch::parse(batch).command({}))) throw std::runtime_error(document.message);
        return Object{{"ok", true}};
    }
    Value read(const Text&, std::string_view what, const Text&, bool) override { return what; }
    void roll_back() override { document.roll_back(before_); }
    uidoc::UiDocument document;
    Value last;

private:
    static mason::ui::author::Archive empty() {
        mason::ui::author::Archive a;
        a.manifest = uidoc::new_manifest("t:ui/a", false, "A");
        a.document.root = uidoc::OpBatch::parse(Array{Object{{"op", "create"}, {"type", "Box"}}}).size() == 1 ? std::make_shared<const mason::ui::Node>(root()) : nullptr;
        return a;
    }
    static mason::ui::Node root() {
        mason::ui::Node n;
        n.id = "root";
        n.type = "Box";
        return n;
    }
    uidoc::UiHistory::Checkpoint before_;
};

void ui_documents() {
    const auto model = empty_model("m");
    OneDocument ui;
    const auto go = [&](const std::string& source) { return run(*model, {Language::lua, source}, {.live = true, .ui = &ui}, {}); };
    const Result good = go("om.ui.label('Made it') local p = om.ui.create('Box', {name='panel', style={width=400, ['row-gap']=12}})\n"
                           "local t = om.ui.create('Label', {parent=p, props={text='Hi'}, classes={'title'}}) om.ui.set_style(t, {width=5}) print(om.ui.tree())");
    CHECK(good.ok() && good.ui && good.output == "tree\n" && ui.document.history().undo_label() == "Made it" && ui.document.root().children.size() == 1);
    CHECK(ui.last["ops"].array()->size() == 3 && (*ui.last["ops"].array())[1]["parent"] == Value("$_e1") && (*ui.last["ops"].array())[1]["classes"] == Value(Array{"title"}));
    const std::uint64_t now = ui.document.revision();
    const Result bad = go("om.ui.create('Label')\nom.ui.create('Labell')");
    CHECK(!bad.ok() && bad.error->line == 2 && bad.error->message.starts_with("om.ui.create: ") && ui.document.revision() == now);
    // The document had its step when a file could not be written: it is taken back.
    const Result late = go("om.ui.create('Label') local b = om.box('b') om.anim.clip('c'):key(b, 0):save('/proc/no/where')");
    CHECK(!late.ok() && ui.document.root().children.size() == 1 && !ui.document.history().can_redo() && model->state()->parts.empty());
}

void sandbox() {
    const auto model = empty_model("m");
    const auto go = [&](const std::string& source, int milliseconds = 5000) { return run(*model, {Language::lua, source}, {}, {false, std::chrono::milliseconds(milliseconds)}); };
    const auto says = [&](const std::string& source, std::string_view what, Whole line) {
        const Result r = go(source);
        const bool right = !r.ok() && r.error->message.find(what) != std::string::npos && r.error->line == line;
        if (!right) std::fprintf(stderr, "%s\n  -> %s\n", source.c_str(), agent::compact_json(r.value()).c_str());
        return right;
    };
    CHECK(says("\nio.open('x')", "global 'io'", 2) && says("os.exit()", "global 'os'", 1) && says("require('os')", "there is no module 'os'", 1));
    CHECK(says("setmetatable({}, {__gc = function() end})", "__gc", 1) && says("local x = (", "unexpected symbol", 1) && says("error('boom')", "boom", 1));
    CHECK(says("om.box('b', {siz = {1, 1, 1}})", "no option 'siz'", 1) && says("local b = om.box('b')\nb.move(1, 2, 3)", "with a colon", 2) && says("om.bax('b')", "om has no 'bax'", 1));
    CHECK(says("om.box('b', {size = {1, 1}})", "size needs 3 components", 1) && says("local function f() return f() + 1 end\nf()", "stack overflow", 1));
    CHECK(go("import om\nom.box('b')").error->hint.find("Python") != std::string::npos);
    CHECK(go("local t = {} while true do t[#t + 1] = ('x'):rep(1000000) .. #t end").error->message.find("memory") != std::string::npos);
    CHECK(go("pcall(function() while true do end end) print('on')", 100).error->message.starts_with("Script timed out"));
    CHECK(go("for i = 1, 2000 do print('0123456789') end").output.ends_with("…(output truncated)"));
    CHECK(go("local ok, e = pcall(om.part, 'zz') assert(not ok and e.message:find('zz') and e.hint and tostring(e) == e.message)").ok());
    CHECK(model->state()->parts.empty());
}

void library() {
    Editor e("scripts-library");
    const Library all(e.desk.library());
    CHECK(all.list().size() == 4 && all.list().front().example);
    all.save("mine", "print(1)", false);
    fs::create_directories(all.folder());
    write_file(all.folder() / "old.py", "import om\n");
    CHECK(all.read("mine") == "print(1)" && all.read("old.py") == "import om\n" && all.list().size() == 6 && Library::language_of("old.py") == "python");
    CHECK(e.lua(all.read("staircase_parts.lua"))["ok"].as_bool(false) && e.lua(all.read("checker_texture.lua"))["ok"].as_bool(false) && e.ops(all.read("ops_sample.json"))["ok"].as_bool(false));
}

// ---- Without an editor

// Every face from its least corner on, with its texture coordinates; how it is cut into triangles is no matter.
std::map<int, std::vector<std::array<float, 5>>> faces_of(const MeshDocument& d) {
    const auto positions = d.derived<float>(CO_MESH_A_CORNER_POSITIONS), uvs = d.derived<float>(CO_MESH_A_CORNER_UVS);
    const auto faces = d.derived<std::int32_t>(CO_MESH_A_CORNER_FACES);
    std::map<int, std::vector<std::array<float, 5>>> out;
    for (std::size_t c = 0; c < faces.size(); ++c) out[faces[c]].push_back({positions[c * 3], positions[c * 3 + 1], positions[c * 3 + 2], uvs[c * 2], uvs[c * 2 + 1]});
    for (auto& [face, corners] : out) std::ranges::rotate(corners, std::ranges::min_element(corners));
    return out;
}

bool same_model(const fs::path& a, const fs::path& b) {
    const MeshDocument x(a), y(b);
    const auto s = x.state(), t = y.state();
    if (s->parts.size() != t->parts.size() || faces_of(x) != faces_of(y) || s->materials.size() != t->materials.size()) return false;
    for (std::size_t i = 0; i < s->parts.size(); ++i) {
        const auto &p = s->parts[i], &q = t->parts[i];
        const auto parent = [](const MeshState& m, const MeshState::Part& of) { return m.part(of.parent) < 0 ? "" : m.parts[static_cast<std::size_t>(m.part(of.parent))].name; };
        if (p.name != q.name || p.placed != q.placed || p.visible != q.visible || p.face_start != q.face_start || parent(*s, p) != parent(*t, q)) return false;
    }
    for (std::size_t i = 0; i < s->materials.size(); ++i) {
        const auto m = material_at(x.model(), s->materials[i].id), n = material_at(y.model(), t->materials[i].id);
        if (!m || !n || m->name != n->name || m->tint != n->tint || m->layer != n->layer || m->emissive != n->emissive) return false;
    }
    return true;
}

bool same_clip(const fs::path& a, const fs::path& b) {
    const auto read = [](const fs::path& file) {
        const std::string bytes = read_file(file).value_or("");
        return Handle<cm_clip, cm_clip_destroy>(cm_clip_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()), nullptr));
    };
    const auto x = read(a), y = read(b);
    if (!x || !y || cm_clip_track_count(x.get()) != cm_clip_track_count(y.get())) return false;
    cm_header h{}, i{};
    cm_clip_header_get(x.get(), &h), cm_clip_header_get(y.get(), &i);
    if (std::memcmp(&h, &i, sizeof h) != 0) return false;
    for (std::int32_t t = 0; t < cm_clip_track_count(x.get()); ++t) {
        std::vector<cr_key> k(static_cast<std::size_t>(cm_clip_track_keys(x.get(), t, nullptr, 0))), l(static_cast<std::size_t>(cm_clip_track_keys(y.get(), t, nullptr, 0)));
        cm_clip_track_keys(x.get(), t, k.data(), static_cast<std::int32_t>(k.size())), cm_clip_track_keys(y.get(), t, l.data(), static_cast<std::int32_t>(l.size()));
        if (k.size() != l.size() || std::memcmp(k.data(), l.data(), k.size() * sizeof(cr_key)) != 0) return false;
    }
    return true;
}

// tests/fixtures/editor/agent/scripts: scripts, and in "meshes" the models the Java editor's runner made of their Python originals.
void without_an_editor() {
    const Headless h("scripts-headless");
    const fs::path from = fixtures() / "scripts";
    const auto go = [](std::vector<std::string> arguments, std::string* said = nullptr) {
        std::ostringstream out, err;
        const int code = run_headless(arguments, out, err);
        if (said) *said = out.str() + err.str();
        return code;
    };
    for (const char* const name : {"stairs.lua", "bounce.lua", "crab.lua", "everything.lua", "sample.json"}) {
        const fs::path out = h.home / fs::path(name).stem() / "m.omo";
        fs::create_directories(out.parent_path());
        std::string said;
        CHECK(go({"--script", to_utf8(from / name), "--out", to_utf8(out)}, &said) == 0);
        const bool same = same_model(from / "meshes" / fs::path(name).stem().concat(".omo"), out);
        if (!same) std::fprintf(stderr, "%s: another model than Java's\n%s", name, said.c_str());
        CHECK(same);
    }
    CHECK(same_clip(from / "bounce.omanim", h.home / "bounce/bounce.omanim"));  // it lies beside the model
    std::string said;
    const std::string stairs = to_utf8(from / "stairs.lua"), sample = to_utf8(from / "sample.json"), out = to_utf8(h.home / "x.omo");
    CHECK(go({"--script", sample, "--validate"}, &said) == 0 && said == "valid\n");
    CHECK(go({"--script", stairs, "--validate"}, &said) == 1 && said.starts_with("error: validate-only is not supported"));
    CHECK(go({"--script", sample, "--out", out, "--json", "--trace"}, &said) == 0);
    const Value told = parse_json(said).value_or(Value());
    CHECK(told["ok"] == Value(true) && told["out"] == Value(out) && told["opsTrace"].array()->size() == 3);
    CHECK(go({"--script", sample}, &said) == 1 && said.starts_with("error: --out is required") && go({"--scrip", sample}) == 1 && go({"--script"}) == 1 && go({"--help", "--script"}) == 0);
    fs::remove(out);
    write_file(h.home / "bad.lua", "om.box('b')\nom.box('b')\n");
    CHECK(go({"--script", to_utf8(h.home / "bad.lua"), "--out", out}, &said) == 1 && said.starts_with("error: A part named 'b' already exists (line 2)\nhint: ") && !fs::exists(out));
    write_file(h.home / "empty.lua", "print(1)\n");
    CHECK(go({"--script", to_utf8(h.home / "empty.lua"), "--out", out}, &said) == 1 && said.starts_with("error: Nothing to save"));
    write_file(h.home / "old.py", "import om\n");
    CHECK(go({"--script", to_utf8(h.home / "old.py"), "--out", out}, &said) == 1 && said.find("no longer runs") != std::string::npos);
    CHECK(wants_headless(std::vector<std::string>{"--script", "x"}) && !wants_headless(std::vector<std::string>{"model.omo", "--mcp-port", "0"}));
}

// Every op there is for a model, as the Java editor saved what came of them.
void every_model_op() {
    Editor e("scripts-ops");
    const fs::path from = fixtures() / "scripts", file = e.home / "ops.omo";
    CHECK(e.lua("om.parts()[1]:rename('zero')")["ok"].as_bool(false) && e.ops(read_file(from / "ops.json").value_or(""))["ok"].as_bool(false));
    CHECK(write_file(file, e.model().bytes()) && same_model(from / "meshes/ops.omo", file));
}

}  // namespace

int main() {
    one_step();
    canvas_steps();
    ui_documents();
    sandbox();
    library();
    without_an_editor();
    every_model_op();
    replays();
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures.load());
    return failures ? 1 : 0;
}
