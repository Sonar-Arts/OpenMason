// The C++ editor without a window (apps/editor, OpenMason #7): values, settings, keys, projects, plugins, models.

#include "core/document.hpp"
#include "core/embedded.hpp"
#include "core/keybinds.hpp"
#include "core/log.hpp"
#include "core/project.hpp"
#include "model/character_document.hpp"
#include "model/graph_preview.hpp"
#include "view/canvas_view.hpp"
#include "view/eyes.hpp"
#include "model/model_file.hpp"
#include "model/native_history.hpp"
#include "model/pick_table.hpp"
#include "model/scaffold.hpp"
#include "plugin/assets.hpp"
#include "plugin/host.hpp"
#include "view/gizmo.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace mason::editor;

namespace {

std::atomic<int> failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                              \
        }                                                                            \
    } while (0)

template <typename F>
std::string refusal(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

const fs::path kFixtures = MASON_EDITOR_FIXTURES;
const fs::path kGame = MASON_GAME_FIXTURES;

class TempFolder {
public:
    TempFolder() : path_(fs::temp_directory_path() / ("mason-editor-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(path_);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    fs::path operator/(std::string_view name) const { return path_ / name; }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void put(const fs::path& file, std::string_view text) { CHECK(write_file(file, text)); }

void values() {
    const auto v = parse_json(R"({"a": [1, 2.5, "x\n", null, true], "b/c": {"~d": -7}, "big": 1e300})");
    CHECK(v && v->at_pointer("/a/1").as_number(0) == 2.5 && v->at_pointer("/b~1c/~0d").as_integer(0) == -7);
    CHECK(v->at_pointer("/a/9").is_null() && v->at_pointer("/a/x").is_null() && v->at_pointer("a").is_null());
    CHECK((*v)["a"].array()->at(0).is_integer() && !(*v)["a"].array()->at(1).is_integer());
    CHECK(parse_json(write_json(*v)) == *v);
    std::string error;
    CHECK(!parse_json("{\"a\": }", &error) && error.contains("byte"));

    std::vector<std::uint8_t> bytes;
    encode(*v, bytes);
    std::size_t at = 0;
    CHECK(decode(bytes, at) == *v && at == bytes.size());
    for (std::size_t cut = 0; cut < bytes.size(); ++cut) {
        std::size_t from = 0;
        CHECK(!refusal([&] { decode(std::span(bytes).first(cut), from); }).empty());
    }
    Value deep = 1;
    for (int i = 0; i < 40; ++i) deep = Array{deep};
    bytes.clear();
    encode(deep, bytes);
    at = 0;
    CHECK(refusal([&] { decode(bytes, at); }).contains("deep"));
}

void settings() {
    const Properties p = parse_properties("#c\r\n! c\n a\\ b = x\\\n   y\nempty\nu=\\u00e9\\ud83d\\ude00\nurl:http\\://h\n\n");
    CHECK(p.size() == 4 && p.at("a b") == "xy" && p.at("empty").empty() && p.at("u") == "\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(p.at("url") == "http://h");
    CHECK(parse_properties(write_properties(p, "again")) == p);
    CHECK(parse_properties(write_properties({{" k=", " v\t\\"}}, "")) == (Properties{{" k=", " v\t\\"}}));

    // What the other editor writes meanwhile stays.
    const TempFolder folder;
    const fs::path file = folder / "config.properties";
    put(file, "mine=1\ntheirs=1\n");
    Preferences prefs(file);
    prefs.set("mine", 2);
    put(file, "mine=1\ntheirs=5\nnew=x\n");
    CHECK(prefs.save() && prefs.text("theirs") == "5");
    CHECK(parse_properties(*read_file(file)) == (Properties{{"mine", "2"}, {"theirs", "5"}, {"new", "x"}}));
    prefs.set("bad", "12x");
    CHECK(prefs.integer("bad", 3) == 3 && prefs.integer("mine", 3) == 2 && prefs.flag("mine", true));
}

void keys() {
    for (const char* text : {"Ctrl+Shift+S", "Numpad +", "Ctrl+Numpad 5", "Alt+Del", "Key 290", "Ctrl+="}) {
        const auto k = KeyChord::parse(text);
        CHECK(k && k->text() == text);
    }
    CHECK(!KeyChord::parse("Ctrl+") && !KeyChord::parse("Hyper+A") && !KeyChord::parse(""));
    CHECK(!KeyChord{340}.bindable() && !KeyChord{300}.bindable() && KeyChord{'A'}.bindable());

    const TempFolder folder;
    Preferences prefs(folder / "config.properties");
    Registry<Command> commands{"command"};
    std::string ran;
    const auto add = [&](const char* id, const char* context, const char* key) {
        Command c{id, id, "General", context, *KeyChord::parse(key), [&ran, id] { ran += id; }, {}};
        commands.add("test", std::move(c));
    };
    add("save", "global", "Ctrl+S");
    add("open", "global", "Ctrl+O");
    add("slice", "viewer", "Ctrl+S");
    const Keybinds binds(commands, prefs);
    CHECK(binds.dispatch(*KeyChord::parse("Ctrl+S"), "viewer") && ran == "slice");
    CHECK(binds.dispatch(*KeyChord::parse("Ctrl+S"), "other") && ran == "slicesave");
    Keybinds change(commands, prefs);
    CHECK(change.conflict("open", *KeyChord::parse("Ctrl+S"))->id == "save");
    change.bind("open", *KeyChord::parse("Ctrl+S"));  // "save" loses it
    CHECK(change.label_of("open") == "Ctrl+S" && !change.key_of("save") && change.is_custom("save"));
    CHECK(prefs.text("keybind.open") == "Ctrl+S");  // as the Java editor stores it
    change.reset("save");
    CHECK(change.label_of("save") == "Ctrl+S" && !change.key_of("open"));
    CHECK(!refusal([&] { add("save", "global", "Ctrl+X"); }).empty());
}

void projects() {
    // A file of the Java editor, read and written unchanged, keeps its bytes.
    const std::string old = *read_file(kFixtures / "session.omp");
    const auto file = ProjectFile::parse(old);
    CHECK(file && file->text() == old);
    CHECK(file->target("stonebreak") == "stonebreak" && file->camera().distance == 3.1415927f);
    ProjectFile same = *file;
    same.set_camera(file->camera());
    same.set_viewport(file->viewport());
    CHECK(same.text() == old);
    std::string error;
    CHECK(!ProjectFile::parse("[]", &error) && !ProjectFile::parse("{}", &error) && !ProjectFile::parse("{", &error));

    const TempFolder folder;
    const fs::path base = folder / "Projects", path = base / "Old" / "old.omp";
    put(path, old);
    ProjectSession session;
    CHECK(session.open(path, "stonebreak", &error) && session.target() == "stonebreak");
    CHECK(session.resolve(session.file().model()) == normalized(base / "shared" / "Fence.omo"));
    session.set_target("");
    CHECK(session.dirty() && session.save(false, &error) == SaveResult::saved && !session.dirty());
    const auto saved = ProjectFile::parse(*read_file(path));
    CHECK(saved && saved->version() == "1.5" && saved->target("stonebreak").empty());  // none is not "old"
    CHECK(saved->json()["uiEditor"] == file->json()["uiEditor"] && saved->json()["scene"] == file->json()["scene"]);
    CHECK(session.save_as(folder / "Elsewhere" / "deep" / "copy", "Copy", &error));
    CHECK(session.path().filename() == "copy.omp" && session.resolve(session.file().model()) == normalized(base / "shared" / "Fence.omo"));
    CHECK(session.resolve(session.file().scene()->file) == normalized(base / "Old/Scenes/yard.omsc"));
    CHECK(session.resolve(session.file().session()->active_document) == normalized(base / "Old/UI/b.omui"));

    ProjectList list(folder / "recent.json", base);
    CHECK(list.entries().size() == 1 && !list.entries()[0].external);
    list.opened(session.path(), "Copy");
    list.opened(folder / "gone.omp", "Gone");
    CHECK(list.entries().size() == 3 && list.entries()[0].name == "Gone" && list.entries()[0].missing && list.entries()[1].external);
    CHECK(list.search("cop").size() == 1);
    put(base / "Old" / "taken.omp", old);
    CHECK(!list.rename(path, "taken", &error) && error.contains("exists"));
    const auto renamed = list.rename(path, "New: Name", &error);
    CHECK(renamed && renamed->filename() == "New_ Name.omp" && ProjectFile::parse(*read_file(*renamed))->name() == "New: Name");
    put(base / "Old" / "model.omo", "x");
    CHECK(!list.remove(base / "Old" / "model.omo", &error) && list.remove(*renamed, &error) && fs::exists(base / "Old" / "model.omo"));
    CHECK(timestamp_now().size() == 29);
}

// What another program writes into an open project is not written over.
void shared_project() {
    const TempFolder folder;
    const fs::path path = folder / "p.omp";
    std::string error;
    ProjectSession here, there;
    CHECK(here.save_as(path, "P", &error) && there.open(path, {}, &error));
    there.file().set_name("Q");
    CHECK(there.save(false, &error) == SaveResult::saved);
    here.mark_dirty();
    CHECK(here.save(false, &error) == SaveResult::changed && error.contains("another program") && here.dirty());
    CHECK(ProjectFile::parse(*read_file(path))->name() == "Q");
    CHECK(here.save(true, &error) == SaveResult::saved && ProjectFile::parse(*read_file(path))->name() == "P");
}

// The session a project records, in the fields of the Java editor. Its OMPNativeEditorTest reads and writes the same file.
void sessions() {
    ProjectFile file = ProjectFile::create("Native", "stonebreak", "2026-12-27T12:00:00.5");
    CHECK(!file.session() && !file.scene());
    file.set_camera({"ARCBALL", 7.5f, -12.25f, 200, 60});
    file.set_viewport({false, true, true, false, true, 0.125f});
    file.set_model("Models/Fence.omo", "Fence");
    file.set_scene({"Scenes/yard.omsc", "SCENE_VIEWER"});
    file.set_session({"TEXTURE", {"UI/a.omui", "UI/b.omui"}, "UI/a.omui", {"UI"}, {{"gridStep", "16"}, {"snapGrid", "true"}}});
    const fs::path fixture = kFixtures / "native_session.omp";
    CHECK(file.text() == read_file(fixture).value_or(""));
    const auto again = ProjectFile::parse(file.text());
    CHECK(again && again->session() == file.session() && again->scene() == file.scene() && again->viewport() == file.viewport());

    // Changing a part of it keeps the rest, also what is not known here.
    const auto newer = [](std::string_view text) { return *ProjectFile::parse(text); };
    ProjectFile other = newer(R"({"version": "1.9", "uiEditor": {"workspace": "UI", "documents": ["a"], "zoom": 3}, "scene": {"grid": 1}})");
    SessionState s = *other.session();
    s.detached = {"UI"};
    other.set_session(s);
    other.set_scene({"x.omsc", "MODEL_EDITOR"});
    CHECK(other.json()["uiEditor"]["zoom"] == Value(3) && other.json()["scene"]["grid"] == Value(1));
    CHECK(other.session() == s && other.json()["uiEditor"]["documents"] == Value(Array{"a"}));
}

struct Note final : Document {
    std::string text, trouble;
    explicit Note(const char* name) : Document(name) {}
    static std::shared_ptr<Note> open(const fs::path& file) {
        const auto n = std::make_shared<Note>("");
        n->text = n->read(file);
        return n;
    }
    std::string_view type() const override { return "txt"; }
    std::string bytes() const override {
        if (!trouble.empty()) throw std::runtime_error(trouble);
        return text;
    }
    void write(std::string now, std::string key = {}) {
        const std::string before = std::exchange(text, now);
        static_cast<StepHistory&>(history()).push(
            {"Write " + now, [this, before] { text = before; }, [this, now] { text = now; }, std::move(key)});
    }
};

void documents() {
    const TempFolder folder;
    std::string error;
    Note n("Note");
    CHECK(!n.unsaved() && !n.history().can_undo() && !n.history().undo() && n.title() == "Note");
    n.write("a");
    n.write("ab");
    CHECK(n.unsaved() && n.history().undo_label() == "Write ab" && n.save(false, &error) == SaveResult::nowhere);
    CHECK(n.save_as(folder / "deep/note.txt", &error) == SaveResult::saved && !n.unsaved() && n.title() == "note");
    CHECK(read_file(folder / "deep/note.txt") == "ab");

    // Unsaved is what differs from the file, not what has been done.
    CHECK(n.history().undo() && n.text == "a" && n.unsaved() && n.history().redo_label() == "Write ab");
    CHECK(n.history().redo() && n.text == "ab" && !n.unsaved() && !n.history().can_redo());
    n.history().undo();
    n.write("x");  // the state that was saved cannot come back
    CHECK(!n.history().can_redo() && n.unsaved() && n.history().undo() && n.unsaved());
    n.history().redo();

    // A drag is one step; not across a save.
    for (const char* t : {"x1", "x2", "x3"}) n.write(t, "drag");
    CHECK(n.history().undo() && n.text == "x" && n.history().redo() && n.text == "x3");
    n.write("y1", "type");
    CHECK(n.save(false, &error) == SaveResult::saved);
    n.write("y2", "type");
    CHECK(n.unsaved() && n.history().undo() && n.text == "y1" && !n.unsaved());

    // Somebody else changes the file: nothing is written over until it is said so. Touching it is no change.
    const fs::path file = n.path();
    put(file, "y1");
    CHECK(!n.changed_on_disk());
    n.write("mine");
    put(file, "theirs");
    CHECK(n.changed_on_disk() && n.save(false, &error) == SaveResult::changed && error.contains("another program"));
    CHECK(read_file(file) == "theirs" && n.unsaved() && n.save(true, &error) == SaveResult::saved && read_file(file) == "mine");
    fs::remove(file);
    n.write("more");
    CHECK(n.save(false, &error) == SaveResult::changed && error.contains("no longer") && !fs::exists(file));
    CHECK(n.save(true, &error) == SaveResult::saved && read_file(file) == "more");

    // A save that fails leaves the file and what is open as they were.
    n.write("bad");
    n.trouble = "not like this";
    CHECK(n.save(false, &error) == SaveResult::failed && error == "not like this" && n.unsaved() && read_file(file) == "more");
    n.trouble.clear();
    put(folder / "plain", "");
    CHECK(n.save_as(folder / "plain/below.txt", &error) == SaveResult::failed && !error.empty() && n.path() == file && n.unsaved());
    for (const auto& e : fs::directory_iterator(folder / "deep")) CHECK(e.path().extension() == ".txt");  // nothing half written stays

    // Deleted here: what is open is the last copy.
    CHECK(n.save(false, &error) == SaveResult::saved && !n.unsaved());
    n.lose_file();
    CHECK(n.unsaved() && n.title() == "note" && n.path().empty() && n.save(false, &error) == SaveResult::nowhere);
    CHECK(refusal([&] { Note::open(folder / "none.txt"); }) == "cannot be read");

    StepHistory few(3);
    int at = 0;
    for (int i = 1; i <= 5; ++i) few.push({"", [&at, i] { at = i - 1; }, [&at, i] { at = i; }, {}});
    at = 5;
    while (few.undo()) {}
    CHECK(at == 2 && few.dirty());

    DocumentSet set;
    const auto one = std::make_shared<Note>("1"), two = Note::open(file), three = std::make_shared<Note>("3");
    for (const auto& d : {one, two, three}) set.add(d);
    CHECK(set.active() == three.get() && set.find(folder / "deep/../deep/note.txt") == two.get() && !set.find(folder / "x"));
    one->write("!");
    CHECK(set.unsaved().size() == 1 && set.unsaved()[0] == one);
    set.activate(two.get());
    set.close(one.get());
    CHECK(set.active() == two.get() && set.all().size() == 2);
    set.close(two.get());
    CHECK(set.active() == three.get());
    set.close(three.get());
    CHECK(!set.active());
}

// The engine's own histories are the document's, not copies of it.
void native_histories() {
    const Handle<cg_doc, cg_doc_destroy> graph(cg_doc_create("walk", nullptr));
    struct Graph final : Document {
        cg_doc* doc;
        explicit Graph(cg_doc* d) : Document("walk"), doc(d) { history_ = std::make_unique<GraphHistory>(d); }
        std::string_view type() const override { return "omanimgraph"; }
        std::string bytes() const override { return cg_doc_json(doc); }
    } document(graph.get());
    const std::string before = document.bytes(), ops = R"([{"op": "param", "name": "speed", "type": "float"}])";
    CHECK(!document.unsaved() && !document.history().undo());
    if (cg_doc_apply(graph.get(), ops.data(), static_cast<std::int64_t>(ops.size()), "Add speed", nullptr) < 0) std::fprintf(stderr, "%s\n", cg_last_error());
    CHECK(document.unsaved() && document.history().undo_label() == "Add speed" && document.bytes() != before);
    CHECK(document.history().undo() && document.bytes() == before && !document.unsaved() && document.history().redo_label() == "Add speed");
    CHECK(document.history().redo());
    const TempFolder folder;
    CHECK(document.save_as(folder / "walk.omanimgraph", nullptr) == SaveResult::saved && !document.unsaved() && !cg_doc_dirty(graph.get()));

    const Handle<cc_char, cc_char_destroy> character(cc_char_create());
    const Handle<cc_charedit, cc_charedit_destroy> edit(cc_charedit_create(character.get(), 0));
    CharacterHistory history(edit.get());
    cc_charedit_begin(edit.get(), "Rename", nullptr);
    cc_char_set_string(character.get(), CC_FIELD_NAME, "Mo");
    CHECK(cc_charedit_commit(edit.get()) == 1 && history.dirty() && history.can_undo() && history.undo_label() == "Rename");
    CHECK(history.undo() && !history.dirty() && history.can_redo() && !history.undo());
}

void assets() {
    const TempFolder folder;
    Contributions known;
    known.add_core_file_types();
    known.file_types.add("test", {"sbe", "Entity", ".sbe"});
    for (const char* f : {"b.omo", "A.omo", "c.omt", "p.omp", "notes.txt", "clip.omanim", "Scenes/s.omsc", "UI/x/y/a.omui", "deep/B.OMO",
                          "Backups/b.omo", ".git/z.omo", "cow.sbe"}) {
        put(folder / f, "x");
    }
    const auto names = [&](AssetOrder order, bool down, std::string_view search = {}) {
        const std::vector<Asset> all = assets_in(folder.path(), known);
        std::string out;
        for (const Asset* a : arranged(all, search, order, down)) out += (a->folder.empty() ? "" : a->folder + "/") + a->name + " ";
        return out;
    };
    CHECK(names(AssetOrder::name, false) == "A UI/x/y/a b deep/B c cow Scenes/s ");
    CHECK(names(AssetOrder::type, false) == "A b deep/B c Scenes/s UI/x/y/a cow ");
    CHECK(names(AssetOrder::type, true) == "cow UI/x/y/a Scenes/s c deep/B b A ");
    CHECK(names(AssetOrder::name, false, "C") == "c cow " && names(AssetOrder::name, false, "zz").empty());
}

// The same mouse, the same transforms as the Java editor's gizmo.
void gizmo() {
    std::istringstream in(*read_file(kFixtures / "gizmo_drags.txt"));
    const auto numbers = [&]<std::size_t N>(std::array<float, N> out) {
        for (float& f : out) {
            std::string word;
            in >> word;
            f = std::strtof(word.c_str(), nullptr);
        }
        return out;
    };
    const auto transform = [&] {
        const auto v = numbers(std::array<float, 9>{});
        return Transform{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}};
    };
    Gizmo g;
    Eye eye;
    Transform now;
    int cases = 0, drags = 0, exact = 0;
    float worst = 0;
    for (std::string word; in >> word;) {
        if (word == "case") {
            std::string mode, uniform, snap;
            in >> mode >> uniform >> snap;
            const auto v = numbers(std::array<float, 4>{});
            g = {};
            g.mode = mode == "TRANSLATE" ? Gizmo::Mode::move : mode == "ROTATE" ? Gizmo::Mode::turn : Gizmo::Mode::scale;
            g.uniform = uniform == "true";
            g.snap = {snap == "true", v[0], 0, 0};
            eye.width = v[2];
            eye.height = v[3];
            now = {};
            g.place({}, v[1]);
            ++cases;
        } else if (word == "view") {
            eye.view = numbers(Mat4{});
        } else if (word == "projection") {
            eye.projection = numbers(Mat4{});
        } else if (word == "start") {
            now = transform();
        } else if (word == "at") {
            const auto m = numbers(std::array<float, 2>{});
            std::string handle;
            in >> handle;
            constexpr const char* names[] = {"nothing", "X", "Y", "Z", "XY", "XZ", "YZ", "ALL"};
            g.place(now.position, g.size());
            CHECK(names[static_cast<int>(g.hover(eye, m[0], m[1]))] == handle);
            CHECK(g.press(m[0], m[1], now) == (handle != "nothing"));
        } else if (word == "to") {
            const auto m = numbers(std::array<float, 2>{});
            in >> word;
            const Transform java = transform();
            g.place(now.position, g.size());
            if (const auto t = g.drag(eye, m[0], m[1])) now = *t;
            exact += now == java;
            ++drags;
            for (const auto& [a, b] : {std::pair{&now.position, &java.position}, std::pair{&now.rotation, &java.rotation}, std::pair{&now.scale, &java.scale}}) {
                for (std::size_t i = 0; i < 3; ++i) worst = std::max(worst, std::abs((*a)[i] - (*b)[i]) / std::max(1.f, std::abs((*b)[i])));
            }
            now = java;
        }
    }
    std::printf("gizmo: %d cases, %d drags, %d of them to the last bit, worst %g\n", cases, drags, exact, static_cast<double>(worst));
    CHECK(cases == 60 && drags > 300 && worst < 1e-5f);

    // The middle box scales everything; what a turn and a scale are snapped to; and the matrix.
    g = {};
    g.mode = Gizmo::Mode::scale;
    g.uniform = false;
    g.snap = {true, 0, 15, 0.25f};
    Camera c;
    c.set(5, 30, 30, 60);
    eye = {c.view(), c.projection(1), 100, 100};
    CHECK(g.hover(eye, 50, 50) == Gizmo::Handle::all && g.press(50, 50, {}) && g.drag(eye, 50, 56)->scale == (Vec3{1.25f, 1.25f, 1.25f}));
    g.release();
    CHECK(!g.dragging() && !g.drag(eye, 0, 0));
    g.mode = Gizmo::Mode::turn;
    c.set(5, 0, 0, 60);
    eye.view = c.view();
    CHECK(g.hover(eye, 50 + 100 / (2 * 5 * std::tan(0.5235988f)), 50) == Gizmo::Handle::z && g.press(67.32f, 50, {}));
    CHECK(g.drag(eye, 60, 40)->rotation == (Vec3{0, 0, 45}) && !g.drag(eye, 50, 50));
    const Mat4 m = matrix_of({{1, 2, 3}, {90, 0, 90}, {2, 1, 1}});
    CHECK(std::abs(m[0]) < 1e-6f && std::abs(m[1]) < 1e-6f && std::abs(m[2] - 2) < 1e-6f && m[12] == 1 && m[14] == 3);
}

void schemas() {
    const auto schema = [](std::string_view json) { return Schema::parse(*parse_json(json)); };
    const Schema s = schema(R"({"type": "object", "required": ["id"], "properties": {
        "id": {"type": "integer", "minimum": 0}, "kind": {"type": ["string", "null"], "enum": ["a", "b"]},
        "list": {"type": "array", "items": {"type": "number", "maximum": 1}}, "on": {"type": "boolean", "default": true}}})");
    CHECK(s.check(*parse_json(R"({"id": 3.0, "kind": null, "list": [0.5, 1], "other": 1})")).empty());
    const auto wrong = s.check(*parse_json(R"({"kind": "c", "list": [2], "on": 1})"));
    CHECK(wrong.size() == 4 && wrong[0] == "/: needs id" && wrong[2] == "/list/0: must be at most 1");
    CHECK(s.defaults() == *parse_json(R"({"on": true})"));
    CHECK(refusal([&] { schema(R"({"type": "object", "properties": {"a": {"pattern": "x"}}})"); }).contains("/properties/a/pattern"));
    CHECK(refusal([&] { schema(R"({"type": "integer", "default": "x"})"); }).contains("default"));
    CHECK(refusal([&] { schema(R"({"type": "text"})"); }).contains("unknown type"));
}

struct Editor {
    Contributions known;
    GameTargets targets{known.targets};
    PluginHost host;
    explicit Editor(const fs::path& settings) : host(known, targets, settings) { targets.set_working_folder(settings); }
    PluginHost::State state(std::string_view id) const {
        for (const auto& s : host.statuses()) {
            if (s.id == id && s.state != PluginHost::State::duplicate) return s.state;
        }
        return PluginHost::State::unreadable;
    }
};

void plugins() {
    const TempFolder folder;
    Editor e(folder / "settings");
    std::string said;
    e.host.set_services({[&](std::string_view s) { said = s; }, [] { return Value(); }, {}});
    e.host.load({kFixtures / "plugins", folder / "none"});
    using State = PluginHost::State;
    CHECK(e.state("stonebreak") == State::active && e.state("hello") == State::active);
    // "hello" sorts first and needs the other: it registered after it.
    CHECK(e.host.statuses()[0].id == "stonebreak");

    const GameTarget* t = e.targets.active();
    CHECK(t && t->id == "stonebreak" && t->folder("SBO", "Block") == "sbo/blocks" && t->folder("sbo", "gem") == "sbo");
    CHECK(e.targets.legacy_id() == "stonebreak" && t->folders_of("sbe").size() == 5);
    CHECK(e.targets.place(*t).origin == ResourceRoot::Origin::packaged);  // carries nothing here
    e.targets.project_opened("other");
    CHECK(!e.targets.active() && e.targets.missing());
    e.targets.project_opened("stonebreak");

    // The settings page names the game's folder; the tree itself is what is saved.
    const PreferencePage* page = e.known.preference_pages.find("stonebreak");
    std::string error;
    fs::create_directories(folder / "checkout/stonebreak-game/src/main/resources/sbo/blocks");
    put(folder / "checkout/stonebreak-game/src/main/resources/sbo/blocks/x.sbo", "x");
    CHECK(!e.host.save_settings(*page, Object{{"resources", to_utf8(folder / "settings")}}, &error) && error.contains("no Stonebreak"));
    CHECK(e.host.save_settings(*page, Object{{"resources", to_utf8(folder / "checkout")}}, &error));
    const fs::path tree = normalized(folder / "checkout/stonebreak-game/src/main/resources");
    CHECK(e.targets.place(*t).tree == tree && e.host.setting("stonebreak", "resources") == to_utf8(tree));
    CHECK(e.targets.list(*t, "sbo") == std::vector<std::string>{"sbo/blocks/x.sbo"});
    CHECK(e.targets.read(*t, "sbo/blocks/x.sbo") == "x" && !e.targets.read(*t, "../../../../../settings/stonebreak.properties"));

    // Code: an event, a command, settings.
    e.host.event("projectOpened", Object{{"name", "P"}});
    CHECK(e.known.menu_entries.find("hello.greet"));
    e.known.commands.find("hello.greet")->run();
    CHECK(said == "hello hello world from Stonebreak (1)");
    const PreferencePage* hello = e.known.preference_pages.find("hello");
    CHECK(!e.host.save_settings(*hello, Object{{"times", 9}}, &error));
    CHECK(e.host.save_settings(*hello, Object{{"times", 1}, {"name", "you"}}, &error));
    e.known.commands.find("hello.greet")->run();
    CHECK(said == "hello you from Stonebreak (1)");
    e.host.stopping();
}

void broken_plugins() {
    const TempFolder folder;
    const auto plugin = [&](const std::string& name, const std::string& rest, std::string_view script = {}) {
        put(folder / ("plugins/" + name + "/plugin.json"), R"({"id": ")" + name + R"(", "version": "1", "api": "1.0")" + rest + "}");
        if (!script.empty()) put(folder / ("plugins/" + name + "/logic.lua"), script);
    };
    const std::string two = R"(, "contributes": {"fileTypes": [{"id": "x", "name": "X", "extension": ".x"},)"
                            R"({"id": "x", "name": "again", "extension": ".y"}]})";
    plugin("a-twice", two);
    plugin("b-needs-a", R"(, "requires": ["a-twice"])");
    plugin("c-needs-none", R"(, "requires": ["nobody"])");
    plugin("d-circle", R"(, "requires": ["e-circle"])");
    plugin("e-circle", R"(, "requires": ["d-circle"])");
    put(folder / "plugins/f-new/plugin.json", R"({"id": "f-new", "version": "1", "api": "1.9", "shiny": 1})");
    plugin("g-typo", R"(, "contribute": {})");
    plugin("h-kind", R"(, "contributes": {"gadgets": []})");
    plugin("i-error", R"(, "logic": "logic.lua")", "error('no thanks')");
    plugin("j-endless", R"(, "logic": "logic.lua")", "while true do end");
    plugin("k-silent", R"(, "logic": "logic.lua", "contributes": {"commands": [{"id": "k.run", "title": "Run"}]})", "local x = 1");
    plugin("l-good", R"(, "logic": "logic.lua", "contributes": {"fileTypes": [{"id": "x", "name": "X", "extension": ".x"}]})",
           "assert(io == nil and os == nil and require == nil)\n"
           "local ok, why = pcall(mason.no.such)\nassert(not ok and why:find('no.such'))\n"
           "assert(mason.editor.info().api == '1.0')\n"
           "mason.on('boom', function() error('boom') end)\nmason.on('big', function(p) assert(#p.text == 100000) end)");
    put(folder / "plugins/m-same/plugin.json", R"({"id": "l-good", "version": "2", "api": "1.0"})");
    put(folder / "plugins/n-java.jar", "not a zip");
    fs::create_directories(folder / "plugins/o-empty");

    Editor e(folder / "settings");
    e.host.load({folder / "plugins"});
    using State = PluginHost::State;
    CHECK(e.state("a-twice") == State::failed && e.state("b-needs-a") == State::blocked && e.state("c-needs-none") == State::blocked);
    CHECK(e.state("d-circle") == State::blocked && e.state("e-circle") == State::blocked && e.state("f-new") == State::incompatible);
    CHECK(e.state("i-error") == State::failed && e.state("j-endless") == State::failed && e.state("k-silent") == State::failed);
    CHECK(e.state("h-kind") == State::failed && e.state("l-good") == State::active);
    // What failed left nothing behind: "x" is the good one's.
    CHECK(e.known.file_types.size() == 1 && e.known.file_types.owner_of("x") == "l-good" && e.known.commands.size() == 0);
    const auto count = [&](State s) { return std::ranges::count(e.host.statuses(), s, &PluginHost::Status::state); };
    CHECK(count(State::duplicate) == 1 && count(State::unreadable) == 2);
    CHECK(Log::instance().lines().size() > 5);
    e.host.event("boom");
    CHECK(Log::instance().lines().back().text.contains("boom"));
    const std::size_t lines = Log::instance().lines().size();
    e.host.event("big", Object{{"text", std::string(100000, 'x')}});
    CHECK(Log::instance().lines().size() == lines);
}

void models(const fs::path& game) {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    std::vector<std::pair<std::string, fs::path>> found;
    for (const char* type : {"sbe", "sbo"}) {
        for (fs::recursive_directory_iterator it(game / type), end; it != end; ++it) {
            if (it->is_regular_file() && ModelFile::can_open(it->path(), e.known)) found.emplace_back(type, it->path());
        }
    }
    std::atomic<int> files = 0, sections = 0, clips = 0, smooth = 0, skinned = 0;
    std::atomic<std::size_t> next = 0;
    const auto work = [&] {
        for (std::size_t i = next++; i < found.size(); i = next++) {
            const auto& [type, path] = found[i];
            const auto start = std::chrono::steady_clock::now();
            const std::string why = refusal([&] {
                const ModelFile f = ModelFile::open(path, *read_file(path), e.known);
                CHECK(!f.object_id().empty() && f.type() == type);
                for (const AssetSection* section : std::as_const(e.known.asset_sections).all()) {
                    if (section->file_type != type) continue;
                    for (const std::string& pointer : section->pointers) {
                        const Value& v = f.manifest().at_pointer(pointer);
                        if (v.is_null()) continue;
                        const auto wrong = section->schema.check(v);
                        if (!wrong.empty()) throw std::runtime_error(pointer + wrong.front());
                        ++sections;
                    }
                }
                std::vector<std::string> variants = f.variants();
                variants.insert(variants.begin(), "");
                for (const std::string& v : variants) {
                    const ModelAsset a = f.model(v, {});
                    CHECK(a.vertex_count() > 0 && a.uvs.size() == a.positions.size() / 3 * 2);
                    CHECK(a.skin_ranges.size() == a.positions.size() / 3 * 2 && cr_rig_joint_count(a.rig.get()) == a.joint_count());
                    CHECK(std::ranges::all_of(a.indices, [&](int n) { return n >= 0 && n < a.vertex_count(); }));
                    smooth += !a.normals.empty();
                    skinned += a.influences.size() / 2 > a.positions.size() / 3;
                }
                for (const std::string& s : f.states()) {
                    if (f.has_model(s)) f.model({}, s);
                    if (!f.has_clip(s)) continue;
                    ++clips;
                    CHECK(f.clip(s).duration > 0);
                }
                ++files;
            });
            const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
            if (took.count() > 1) std::printf("%s: %.1f s\n", to_utf8(path.filename()).c_str(), took.count());
            if (!why.empty() && !why.contains("no model")) {
                std::fprintf(stderr, "%s: %s\n", to_utf8(path.filename()).c_str(), why.c_str());
                ++failures;
            }
        }
    };
    {
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency(), 1u, 8u); ++i) workers.emplace_back(work);
        for (std::thread& t : workers) t.join();
    }
    std::printf("models: %d files, %d sections, %d clips, %d smooth, %d skinned\n", files.load(), sections.load(), clips.load(), smooth.load(), skinned.load());
    CHECK(files > 50 && clips > 20);
    CHECK(!refusal([] { load_model("nonsense", Bare::yes); }).empty() && !refusal([] { load_clip("nonsense"); }).empty());
    CHECK(refusal([&] { ModelFile::open("a.xyz", "", e.known); }).contains("no plugin"));

    // A new project's models, from shapes and from the game.
    put(folder / "settings/stonebreak.properties", write_properties({{"resources", to_utf8(fs::absolute(game))}}, ""));
    const ProjectTemplate* biome = e.known.templates.find("new-biome");
    const fs::path first = scaffold(*biome, folder / "biome", e.targets, e.known);
    CHECK(first == folder / "biome/Log.omo");
    for (const TemplateModel& m : biome->models) {
        const fs::path file = folder / ("biome/" + m.name + ".omo");
        const auto bytes = read_file(file);
        CHECK(bytes);
        if (!bytes) continue;
        const ModelAsset a = ModelFile::open(file, *bytes, e.known).model({}, {});
        CHECK(a.name == m.name && a.parts.size() == 1 && a.parts[0].triangles == static_cast<int>(a.indices.size() / 3));
        CHECK(a.materials.contains(kOwnTexture) && a.faces[0].lit);  // it shows, though it has no texture
    }

    // A cube to pick from: its corners are 8 vertices, and it has 12 edges, no diagonals.
    const PickTable cube = pick_table(ModelFile::open(first, *read_file(first), e.known).model({}, {}));
    std::set<int> faces, edges, vertices(cube.vertices.begin(), cube.vertices.end());
    int cuts = 0;
    for (const PickTable::Triangle& t : cube.triangles) {
        faces.insert(t.face);
        for (const int edge : t.edges) edge < 0 ? void(++cuts) : void(edges.insert(edge));
    }
    CHECK(faces.size() == 6 && edges.size() == 12 && vertices.size() == 8 && cuts == 12);
}

// The same content, numbers to about four digits: elsewhere than where it was recorded, sines round otherwise.
bool alike(const Value& a, const Value& b) {
    if (a.is_number() && b.is_number()) {
        const double x = a.as_number(0), y = b.as_number(0);
        return std::abs(x - y) <= 2e-4 * std::max(1.0, std::abs(x));
    }
    if (const Array *x = a.array(), *y = b.array(); x && y) return std::ranges::equal(*x, *y, alike);
    if (const Object *x = a.object(), *y = b.object(); x && y) {
        return std::ranges::equal(*x, *y, [](const auto& l, const auto& r) { return l.first == r.first && alike(l.second, r.second); });
    }
    return a == b;
}

fs::path base_model(const char* container, const fs::path& into) {
    std::string error;
    const auto archive = open_archive(kGame / "sbe/Mobs" / container, &error);
    if (!archive) throw std::runtime_error(error);
    put(into, *archive->read("model.omo"));
    return into;
}

// The steps of CharacterStepsFixtureTest (openmason-tool), which recorded the files from the Java editor.
void character_steps(const Contributions& known) {
    const TempFolder folder;
    CharacterDocument c(base_model("SB_Player.sbe", folder / "Models/SB_Player.omo"), {}, known);
    std::string error;
    const auto same = [&](const char* step) {
        const std::string name = std::string(step) + ".omchar";
        CHECK(c.save_as(folder / ("Characters/" + name), &error) == SaveResult::saved && !c.unsaved());
        const std::string is = *read_file(folder / ("Characters/" + name)), was = *read_file(kFixtures / "characters" / name);
        const auto manifest = [&](const std::string& bytes) { return *parse_json(*open_archive(bytes, name, &error)->read("manifest.json")); };
        if (!alike(manifest(is), manifest(was))) std::fprintf(stderr, "%s is another character\n", step), ++failures;
#if defined(__linux__) && defined(__x86_64__)
        if (is != was) std::fprintf(stderr, "%s has other bytes\n", step), ++failures;
#endif
    };
    const auto joint = [&](const char* role) { return *c.state()->joint_of(role); };
    const auto turn = [&](const std::string& id, std::array<float, 3> to) {
        c.edit("Turn", "pose:" + id, [&](cc_char* d) { return cc_char_pose_set(d, id.c_str(), to.data()); });
    };
    CHECK(!c.unsaved() && c.title() == "SB_Player" && c.has_bones() && c.state()->roles.empty());
    same("new");
    CHECK(c.auto_map() == 33 && c.state()->count(CC_SEVERITY_ERROR) == 0);
    CHECK(c.label(joint("upper_arm_r")) == "arm_left");  // sides come from places: it looks to -Z
    same("mapped");
    CHECK(c.mirror(CC_SIDE_LEFT, CC_MIRROR_ROLES).written == 0);
    CHECK(c.fit_pose("A") > 10);
    same("a-pose");
    CHECK(c.fit_pose("T") > 10);
    const std::string arm = joint("upper_arm_r"), head = joint("head"), hips = joint("hips"), leg = joint("lower_leg_l");
    turn(arm, {10.5f, -20.25f, 80.125f});
    turn(head, {0.1f, 12.3f, -4.7f});
    c.edit("Reset", {}, [&](cc_char* d) { return cc_char_pose_set(d, leg.c_str(), nullptr); });
    same("posed");
    for (int i = 0; i < cc_char_standard_socket_count(); ++i) {
        c.edit("Place", {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), cc_char_standard_socket_name(i)); });
    }
    c.edit("Remove", {}, [](cc_char* d) { return cc_char_socket_set(d, "grip_r", nullptr, nullptr, nullptr, nullptr); });
    CHECK(c.mirror(CC_SIDE_LEFT, CC_MIRROR_SOCKETS).written == 1);
    c.add_socket("belt", c.joint_index(hips));
    CharacterState::Socket belt = c.state()->sockets.back();
    CHECK(belt.name == "belt" && belt.position == c.rest_point(c.joint_index(hips)) && belt.scale[0] == 1);
    c.edit("Turn", "socket:belt", [&](cc_char* d) {
        constexpr float rotation[] = {0, 33.3f, 0}, scale[] = {1.1f, 1, 0.9f};
        return cc_char_socket_set(d, "belt", hips.c_str(), belt.position.data(), rotation, scale);
    });
    same("sockets");
    c.compute_metrics();
    c.edit("Height", "metric:height", [m = c.state()->metrics](cc_char* d) mutable {
        m.height = 1.85f;
        m.overridden = CC_METRIC_HEIGHT;
        return cc_char_metrics_set(d, &m);
    });
    c.compute_metrics();
    CHECK(c.state()->metrics.height == 1.85f);
    c.edit("Goal", {}, [&](cc_char* d) { return cc_char_goal_set(d, "look", head.c_str()); });
    c.edit("Chain", {}, [&](cc_char* d) { return cc_char_chain_set(d, "torso", hips.c_str(), hips.c_str(), ""); });
    c.edit("Chain", {}, [&](cc_char* d) { return cc_char_chain_set(d, "torso", hips.c_str(), head.c_str(), "look"); });
    c.edit("Remove", {}, [](cc_char* d) { return cc_char_chain_set(d, "jaw", nullptr, nullptr, nullptr); });
    c.edit("Rename", "name", [](cc_char* d) { return cc_char_set_string(d, CC_FIELD_NAME, "Hero"); });
    c.lock(true);
    same("finished");

    // Opened again it is the same, and saved again too.
    CharacterDocument again(folder / "Characters/finished.omchar", {}, known);
    CHECK(again.state()->locked && again.state()->roles.size() == 33 && again.state()->sockets.size() == 6 && again.title() == "finished");
    CHECK(again.model_file() == c.model_file() && again.bytes() == *read_file(again.path()));
    CHECK(refusal([&] { again.auto_map(); }).contains("locked") && !again.unsaved() && !again.history().can_undo());
}

void characters() {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    character_steps(e.known);

    // Each action is one step, and one that fails is none.
    const fs::path project = folder / "Game", model = base_model("SB_Goblin.sbe", project / "Models/Goblin.omo");
    CharacterDocument c(model, project, e.known);
    const std::string untouched = c.bytes();
    c.auto_map();
    c.fit_pose("T");
    const auto before = c.state();
    CHECK(before->count(CC_SEVERITY_ERROR) == 0 && !before->pose.empty() && c.state() == before);
    CHECK(refusal([&] {
        c.edit("Both", {}, [&](cc_char* d) {
            cc_char_goal_set(d, "look", c.joints()[0].id.c_str());
            return cc_char_place_standard_socket(d, c.rig(), "no such socket");
        });
    }).contains("no such socket"));
    CHECK(c.state()->goals.size() == before->goals.size() && c.history().undo_label() == "Fit T-Pose");
    for (const float x : {1.f, 2.f, 3.f}) {
        const float to[] = {x, 0, 0};
        c.edit("Turn", "pose", [&](cc_char* d) { return cc_char_pose_set(d, c.joints().back().id.c_str(), to); });
    }
    CHECK(c.history().undo() && c.history().undo_label() == "Fit T-Pose" && c.state()->pose.size() == before->pose.size());
    CHECK(c.history().undo() && c.state()->pose.empty() && c.history().undo() && c.bytes() == untouched && !c.unsaved() && !c.history().can_undo());
    CHECK(c.history().redo() && c.state()->roles.size() == before->roles.size() && before->pose.size() > 1);

    // A role without a joint is an error of its own; the joint given back, there is none.
    const std::string hand = *c.state()->joint_of("hand_l");
    c.edit("Clear", {}, [](cc_char* d) { return cc_char_role_set(d, "hand_l", nullptr); });
    const auto open = c.state();
    CHECK(open->count(CC_SEVERITY_ERROR) > 0 && std::ranges::contains(open->issues, "hand_l", &CharacterState::Issue::subject));
    CHECK(!refusal([&] { c.lock(true); }).empty() && !c.state()->locked);
    c.edit("Map", {}, [&](cc_char* d) { return cc_char_role_set(d, "hand_l", hand.c_str()); });
    CHECK(c.state()->count(CC_SEVERITY_ERROR) == 0);

    // A profile beside the file, once it has one. Without it the default stands in, and the character still names its own.
    c.edit("Profile", {}, [](cc_char* d) { return cc_char_set_string(d, CC_FIELD_PROFILE, "imp"); });
    CHECK(c.state()->profile->id == "humanoid" && c.state()->profile->problem.contains("imp"));
    CHECK(std::ranges::contains(c.profiles(), "quadruped") && !std::ranges::contains(c.profiles(), "imp"));
    const Handle<cc_profile, cc_profile_destroy> made(cc_profile_from_rig(c.rig(), c.definition(), "imp"));
    const Handle<cc_bytes, cc_bytes_destroy> json(cc_profile_write(made.get()));
    put(project / "imp.omprofile", {reinterpret_cast<const char*>(cc_bytes_data(json.get())), static_cast<std::size_t>(cc_bytes_size(json.get()))});
    std::string error;
    CHECK(c.save_as(project / "Goblin.omchar", &error) == SaveResult::saved);
    CHECK(c.state()->profile->id == "imp" && c.state()->profile->problem.empty() && std::ranges::contains(c.profiles(), "imp"));
    CHECK(c.state()->role_states.size() == c.state()->profile->roles.size());

    // Its model: by a path from the file while that is short, else by the whole; inside the file; or from the project.
    const auto reference = [&](const fs::path& file) {
        const std::string bytes = *read_file(file);
        const Handle<cc_char, cc_char_destroy> d(cc_char_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()), nullptr));
        return std::string(cc_char_get_string(d.get(), CC_FIELD_MODEL_REF));
    };
    CHECK(reference(project / "Goblin.omchar") == "Models/Goblin.omo");
    CHECK(c.save_as(project / "a/b/Goblin.omchar", &error) == SaveResult::saved && reference(c.path()) == "../../Models/Goblin.omo");
    CHECK(c.save_as(project / "a/b/c/Goblin.omchar", &error) == SaveResult::saved && reference(c.path()) == to_utf8(normalized(model)));
    CHECK(!c.unsaved() && !c.history().redo_label().contains("model"));
    const std::string omo = *read_file(model);
    c.edit("Embed", {}, [&](cc_char* d) { return cc_char_model_set(d, reinterpret_cast<const std::uint8_t*>(omo.data()), static_cast<std::int64_t>(omo.size()), nullptr); });
    CHECK(c.save(false, &error) == SaveResult::saved);
    const CharacterDocument inside(c.path(), {}, e.known);
    CHECK(inside.model_file().empty() && inside.joints().size() == c.joints().size());
    CharacterDocument named(model, {}, e.known);
    CHECK(named.save_as(project / "x.omchar", &error) == SaveResult::saved);
    fs::create_directories(project / "deep");
    fs::rename(project / "x.omchar", project / "deep/x.omchar");
    CHECK(refusal([&] { CharacterDocument(project / "deep/x.omchar", {}, e.known); }).contains("Models/Goblin.omo"));
    CHECK(CharacterDocument(project / "deep/x.omchar", project, e.known).model_file() == model);

    // Any model a plugin reads; nothing else.
    const CharacterDocument cow(kGame / "sbe/Mobs/SB_Cow.sbe", {}, e.known);
    CHECK(!cow.has_bones() && cow.joints().size() > 3 && !cow.unsaved() && cow.path().empty());
    CHECK(refusal([&] { CharacterDocument(folder / "none.omo", {}, e.known); }).contains("none.omo"));
    put(folder / "broken.omchar", "x");
    CHECK(!refusal([&] { CharacterDocument(folder / "broken.omchar", {}, e.known); }).empty());
}

// --- Animation graphs ---

// The goblin with its roles, and its clips as files, as GraphStepsFixtureTest makes them.
void put_goblin(const fs::path& project, const Contributions& known) {
    std::string error;
    const auto archive = open_archive(kGame / "sbe/Mobs/SB_Goblin.sbe", &error);
    for (const std::string& entry : archive->list("")) {
        if (entry.ends_with("clip.omanim")) put(project / "Clips" / (to_utf8(from_utf8(entry).parent_path().filename()) + ".omanim"), *archive->read(entry));
    }
    CharacterDocument c(base_model("SB_Goblin.sbe", project / "Models/goblin.omo"), project, known);
    c.auto_map();
    CHECK(c.save_as(project / "Characters/goblin.omchar", &error) == SaveResult::saved);
}

// The steps of GraphStepsFixtureTest (openmason-tool), which recorded the files from the Java editor.
void graph_steps(const fs::path& project, const Contributions& known) {
    GraphDocument g{fs::path()};
    std::string error;
    const auto same = [&](const char* step) {
        const std::string name = std::string(step) + ".omanimgraph";
        CHECK(g.save_as(project / "AnimGraphs" / name, &error) == SaveResult::saved && !g.unsaved());
        if (read_file(g.path()) != read_file(kFixtures / "graphs" / name)) std::fprintf(stderr, "%s is another graph\n", step), ++failures;
    };
    const auto edit = [&](const char* what, Object members, const char* key = "") { g.edit("Edit", key, {operation(what, std::move(members))}); };
    const auto node = [&](const char* id, const char* member, Value v) { edit("node", {{"id", id}, {member, std::move(v)}}, id); };
    const auto link = [&](const char* parent, const char* child, const char* at) { edit("link", {{"parent", parent}, {"child", child}, {"at", at}}); };
    const auto in_machine = [&](const char* what, Object members, const char* key = "") {
        g.edit("Edit", key, {operation(what, {{"machine", "stateMachine1"}}, std::move(members))});
    };
    CHECK(g.title() == "New graph" && !g.unsaved());
    same("new");

    using Named = std::pair<const char*, const char*>;
    for (const auto& [name, type] : {Named{"speed", "float"}, {"turn", "vec2"}, {"grounded", "bool"}, {"mood", "int"}, {"jump", "trigger"}, {"aim", "float"}}) {
        edit("param", {{"name", name}, {"type", type}});
    }
    for (const char* s : {"idle", "walk", "run", "leap", "wave"}) edit("slot", {{"name", s}});
    CHECK(g.add_node("clip", -400.04, 12.36) == "clip1" && g.add_node("clip", -400, 140) == "clip2" && g.add_node("clip", -400, 268.75) == "clip3");
    CHECK(g.add_node("clip", -400, 400) == "clip4" && g.add_node("blend1d", -100, 60) == "blend1d1" && g.add_node("stateMachine", 180, 60) == "stateMachine1");
    for (const auto& [from, to] : {Named{"clip1", "idle"}, {"clip2", "walk"}, {"clip3", "run"}, {"clip4", "leap"}}) node(from, "rename", to);
    for (const char* s : {"idle", "walk", "run", "leap"}) node(s, "slot", s);
    node("run", "rate", 1.13f);
    node("run", "rateParam", "aim");
    node("walk", "sync", "feet");
    node("run", "sync", "feet");
    node("run", "rateParam", {});
    node("blend1d1", "param", "speed");
    same("nodes");

    for (const char* s : {"idle", "walk", "run"}) link("blend1d1", s, "append");
    edit("sample", {{"node", "blend1d1"}, {"index", 1}, {"value", 1.517}});
    edit("sample", {{"node", "blend1d1"}, {"index", 2}, {"value", 4.982}});
    edit("position", {{"node", "run"}, {"x", -420.3}, {"y", 301.1}});
    link("stateMachine1", "blend1d1", "append");
    link("stateMachine1", "leap", "append");
    edit("unlink", {{"parent", "blend1d1"}, {"at", "sample:0"}});
    link("blend1d1", "idle", "append");
    edit("sample", {{"node", "blend1d1"}, {"index", 2}, {"value", 0.0}});
    same("linked");

    in_machine("state", {{"name", "blend1d1"}, {"rename", "ground"}});
    CHECK(g.add_state("stateMachine1", true, 40, -90) == "conduit1" && g.add_state("stateMachine1", false, 200, 50) == "state1");
    in_machine("state", {{"name", "state1"}, {"node", "idle"}});
    in_machine("position", {{"state", "leap"}, {"x", 150.2}, {"y", -20.7}});
    in_machine("transition", {{"from", "ground"}, {"to", "leap"}});
    in_machine("transition", {{"from", "leap"}, {"to", "ground"}});
    in_machine("transition", {{"from", "*"}, {"to", "state1"}});
    in_machine("transition", {{"index", 0}, {"conditions", Array{Object{{"param", "speed"}, {"op", ">"}, {"value", 0.35f}}, Object{{"param", "jump"}}}}});
    in_machine("transition", {{"index", 0}, {"priority", 2}});
    in_machine("transition", {{"index", 0}, {"blend", 0.125f}});
    in_machine("transition", {{"index", 1}, {"mode", "crossfade"}});
    in_machine("transition", {{"index", 1}, {"exitTime", 1.0}});
    in_machine("transition", {{"index", 1}, {"exitTime", 0.85f}});
    in_machine("transition", {{"index", 2}, {"canInterrupt", false}});
    in_machine("transition", {{"index", 2}, {"conditions", Array{Object{{"param", "mood"}, {"op", "=="}, {"value", 3}}}}});
    in_machine("state", {{"name", "conduit1"}, {"remove", true}});
    same("machine");

    CHECK(g.add_node("clip", 180, 300) == "clip1");
    node("clip1", "slot", "wave");
    g.add_node("layer", 460, 60);
    link("layer1", "stateMachine1", "base");
    link("layer1", "clip1", "append");
    edit("mask", {{"name", "arm"}, {"entries", Array{Object{{"role", "upper_arm_r"}, {"weight", 0.8f}, {"depth", 2}}, Object{{"joint", "head"}, {"branch", false}}}}});
    node("layer1", "layers", Array{Object{{"node", "clip1"}, {"mask", "arm"}, {"weight", 0.65f}, {"weightParam", "aim"}, {"passthrough", false}}});
    g.add_node("slot", 740, 60);
    node("slot1", "name", "body");
    link("slot1", "layer1", "source");
    edit("graph", {{"root", "slot1"}});
    edit("param", {{"name", "turn"}, {"remove", true}});
    edit("param", {{"name", "aim"}, {"rename", "wave"}});
    CHECK(g.state()->valid && g.state()->root() == "slot1" && g.state()->member("nodes", "layer1")["layers"].at_pointer("/0/weightParam").as_string() == "wave");
    same("finished");
    edit("layout", {{"onlyMissing", false}});
    same("laid-out");

    g.set_character("Characters/goblin.omchar");
    for (const auto& [slot, clip] : {Named{"idle", "Idle"}, {"walk", "Walking"}, {"run", "Walking"}, {"leap", "Stab"}, {"wave", "Smash"}}) {
        g.set_clip(slot, "file:Clips/" + std::string(clip) + ".omanim");
    }
    same("preview");

    // Played, the debugger says what the Java editor's said.
    const Value recorded = *parse_json(*read_file(kFixtures / "graphs/debug.json"));
    GraphPreview p(g, project, known);
    p.follow();
    CHECK(p.running() && p.problem().empty() && p.trouble("idle").empty());
    const auto steps = [&](int n, float seconds) {
        while (n-- > 0) p.step(seconds);
    };
    std::size_t at = 0;
    const auto says = [&] {
        const Value& was = (*recorded.array())[at++];
        const GraphDebug is = p.debug();
        const auto near = [](const Value& a, float b) { return std::abs(a.as_number(-1) - static_cast<double>(b)) < 2e-4; };
        CHECK(near(was["time"], is.time) && was["nodes"].array()->size() == is.nodes.size());
        for (const Value& w : *was["nodes"].array()) {
            const GraphDebug::Node& n = *is.node(w["id"].as_string());
            CHECK(w["active"].as_bool(false) == n.active && near(w["influence"], n.influence) && near(w["progress"], n.progress));
            CHECK(!w.find("time") || (near(w["time"], n.time) && n.clip && w["bound"].as_bool(false) == n.bound));
            CHECK(w["state"].as_string() == n.state && (!w.find("blend") || near(w["blend"], n.blend)));
            if (const Array* weights = w["weights"].array()) CHECK(std::ranges::equal(*weights, n.weights, near));
        }
    };
    p.set("speed", {3.25f, 0});
    p.set("wave", {0.5f, 0});
    p.restart();
    steps(45, 1.f / 60);
    says();
    p.fire("jump");
    steps(4, 1.f / 60);
    says();
    steps(90, 1.f / 60);
    says();
    p.set("mood", {3, 0});
    steps(6, 1.f / 30);
    says();
}

// The debugger's numbers and the pose, against the engine alone: no document, no preview.
void graph_without_editor(const fs::path& project, const Contributions& known) {
    const fs::path file = project / "AnimGraphs/preview.omanimgraph";
    const GraphDocument g(file);
    GraphPreview p(g, project, known);
    p.follow();
    p.set("speed", {2.5f, 0});
    p.restart();

    const CharacterDocument c(project / "Characters/goblin.omchar", project, known);
    const std::string text = *read_file(file);
    const Handle<cg_graph, cg_graph_destroy> graph(cg_graph_read(text.data(), static_cast<std::int64_t>(text.size()), nullptr));
    const Handle<cg_instance, cg_instance_destroy> alone(cg_instance_create(graph.get(), c.rig(), c.definition(), nullptr));
    for (const auto& [slot, source] : g.state()->clips) {
        const std::string bytes = *read_file(project / source.substr(5));
        const Handle<cm_clip, cm_clip_destroy> clip(cm_clip_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()), nullptr));
        CHECK(cg_instance_bind_slot(alone.get(), cg_graph_slot_find(graph.get(), slot.c_str()), clip.get(), nullptr) == CG_OK);
    }
    cg_instance_set_float(alone.get(), cg_graph_param_find(graph.get(), "speed"), 2.5f);
    std::vector<float> skin(c.joints().size() * 16), world(skin.size());
    std::vector<cg_node_debug> nodes(static_cast<std::size_t>(cg_graph_node_count(graph.get())));
    bool same = true, leapt = false;
    for (int i = 0; i < 200; ++i) {
        if (i == 60) {
            p.fire("jump");
            cg_instance_fire_trigger(alone.get(), cg_graph_param_find(graph.get(), "jump"));
        }
        const float seconds = i % 3 == 0 ? 0.02f : 0.0131f;
        CHECK(p.step(seconds) && cg_instance_evaluate(alone.get(), seconds, nullptr, 0, nullptr, skin.data(), world.data(), nullptr) == CG_OK);
        cg_instance_debug(alone.get(), nodes.data());
        const GraphDebug d = p.debug();
        for (std::size_t n = 0; n < nodes.size(); ++n) {
            const GraphDebug::Node& is = d.nodes[n];
            same &= is.influence == nodes[n].influence && is.time == nodes[n].time && is.progress == nodes[n].progress && is.active == ((nodes[n].flags & CG_DEBUG_ACTIVE) != 0);
            std::vector<float> weights(is.weights.size());
            if (!weights.empty()) cg_instance_debug_weights(alone.get(), static_cast<int>(n), weights.data(), static_cast<int>(weights.size()));
            same &= weights == is.weights;
            leapt |= is.state == "leap";
        }
        same &= std::equal(skin.begin(), skin.end(), p.skin()) && std::equal(world.begin(), world.end(), p.world());
    }
    CHECK(same && leapt);
}

void graphs() {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    const fs::path project = folder / "Game";
    put_goblin(project, e.known);
    graph_steps(project, e.known);
    graph_without_editor(project, e.known);

    // Opened and saved nothing changes, however the file was written; an edit taken back neither.
    std::string error, spaced = write_json(*parse_json(*read_file(project / "AnimGraphs/finished.omanimgraph")));
    spaced.insert(1, "\n\n\t");
    put(project / "own.omanimgraph", spaced);
    GraphDocument own(project / "own.omanimgraph");
    CHECK(own.title() == "own" && !own.unsaved() && own.save(false, &error) == SaveResult::saved && read_file(own.path()) == spaced);
    own.edit("Rename", {}, {operation("graph", {{"name", "Mine"}})});
    CHECK(own.unsaved() && own.bytes() != spaced && own.history().undo_label() == "Rename" && own.history().undo() && own.bytes() == spaced && !own.unsaved());

    // All operations of an edit or none; a drag is one step.
    const auto before = own.state();
    CHECK(refusal([&] { own.edit("Two", {}, {operation("slot", {{"name", "extra"}}), operation("link", {{"parent", "idle"}, {"child", "walk"}})}); }).contains("ops[1]"));
    CHECK(own.state() == before && !own.history().can_undo());
    for (const double x : {1.0, 2.0, 3.0}) own.edit("Move", "move", {operation("position", {{"node", "idle"}, {"x", x}, {"y", 0}})});
    CHECK(own.state()->node("idle")->x == 3 && own.history().undo() && !own.history().can_undo() && before->nodes.size() == own.state()->nodes.size());

    // The preview follows the graph: it goes on in its state with its values, waits while there are errors, and does not mind the
    // canvas.
    GraphDocument g(project / "AnimGraphs/preview.omanimgraph");
    GraphPreview p(g, project, e.known);
    p.follow();
    p.set("speed", {2, 0});
    for (int i = 0; i < 30; ++i) p.step(1.f / 60);
    p.fire("jump");
    for (int i = 0; i < 6; ++i) p.step(1.f / 60);
    CHECK(p.debug().node("stateMachine1")->state == "leap");
    const float walked = p.debug().node("leap")->time;
    g.edit("Move", {}, {operation("position", {{"node", "leap"}, {"x", 5}, {"y", 5}})});
    p.follow();
    p.step(0);
    CHECK(p.debug().node("leap")->time == walked);
    g.edit("Rate", {}, {operation("node", {{"id", "walk"}, {"rate", 0.5}})});
    p.follow();
    CHECK(p.debug().node("stateMachine1")->state == "leap" && p.value("speed")[0] == 2 && p.skin());
    // Also over many in a row, as while a value is dragged.
    for (const double rate : {0.6, 0.7, 0.8}) {
        g.edit("Rate", "rate", {operation("node", {{"id", "walk"}, {"rate", rate}})});
        p.follow();
    }
    p.step(1.f / 60);
    CHECK(p.debug().node("stateMachine1")->state == "leap");
    g.edit("Break", {}, {operation("node", {{"id", "blend1d1"}, {"param", "grounded"}})});
    p.follow();
    CHECK(!g.state()->valid && !p.running() && p.problem().contains("errors") && !p.step(0.1f) && !g.compile());
    CHECK(std::ranges::contains(g.state()->problems, "blend1d1", &GraphState::Problem::node) && g.save(false, &error) == SaveResult::saved);
    g.history().undo();
    p.follow();
    for (int i = 0; i < 3; ++i) p.step(1.f / 60);
    CHECK(p.running() && p.debug().node("stateMachine1")->state == "leap");
    p.restart();
    CHECK(p.step(0) && p.debug().node("stateMachine1")->state == "ground" && p.debug().time == 0);
    p.travel("stateMachine1", "leap");
    p.step(0.01f);
    CHECK(p.debug().node("stateMachine1")->state == "leap");

    // Clips that are not there, and a character that is not. A model alone will do, with the clips it has.
    g.set_clip("idle", "file:Clips/none.omanim");
    p.follow();
    CHECK(p.running() && p.trouble("idle").contains("none.omanim") && p.trouble("walk").empty());
    g.set_character("nobody.omchar");
    p.follow();
    CHECK(!p.running() && !p.character() && p.problem().contains("nobody.omchar"));
    g.set_character(to_utf8(kGame / "sbe/Mobs/SB_Goblin.sbe"));
    g.set_clip("idle", "model:Idle");
    p.follow();
    CHECK(p.running() && std::ranges::contains(p.model_clips(), "Idle") && std::ranges::contains(p.model_clips(), "Walking") && p.trouble("idle").empty());

    // A default counts until somebody sets the value.
    g.edit("Default", {}, {operation("param", {{"name", "grounded"}, {"default", true}})});
    CHECK(p.value("grounded")[0] == 1);
    p.set("grounded", {0, 0});
    CHECK(p.value("grounded")[0] == 0);
    CHECK(!refusal([&] { GraphDocument(folder / "none.omanimgraph"); }).empty());
    put(folder / "broken.omanimgraph", "{\"nodes\": 3}");
    CHECK(!refusal([&] { GraphDocument(folder / "broken.omanimgraph"); }).empty());
}

// As a character sees itself: layers for first person are on, and all but its arms is gone.
void first_person() {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    put_goblin(folder.path(), e.known);
    GraphDocument g{fs::path()};
    g.edit("Make", {}, {operation("param", {{"name", "own"}, {"type", "float"}}), operation("slot", {{"name", "idle"}}), operation("slot", {{"name", "stab"}}),
                        operation("node", {{"id", "body"}, {"type", "clip"}, {"slot", "idle"}}), operation("node", {{"id", "arms"}, {"type", "clip"}, {"slot", "stab"}}),
                        operation("node", {{"id", "all"}, {"type", "layer"}, {"base", "body"},
                                           {"layers", Array{Object{{"node", "arms"}, {"weightParam", "own"}, {"view", "firstPerson"}}}}}),
                        operation("graph", {{"root", "all"}})});
    g.set_character("Characters/goblin.omchar");
    g.set_clip("idle", "file:Clips/Idle.omanim");
    g.set_clip("stab", "file:Clips/Stab.omanim");
    GraphPreview p(g, folder.path(), e.known);
    p.follow();
    CHECK(p.running());
    const Mat4 still = identity();
    std::vector<float> skin, world;
    CHECK(!p.pose_first_person(still.data(), skin, world));
    const std::size_t joints = p.character()->joints().size() * 16;
    const auto differs = [&] {
        for (int i = 0; i < 20; ++i) p.step(0.02f);
        CHECK(p.pose_first_person(still.data(), skin, world));
        return !std::equal(skin.begin(), skin.end(), p.skin(), p.skin() + joints);
    };
    CHECK(!differs());
    p.set_first_person(true);
    CHECK(differs() && p.value("own")[0] == 0);

    EyesView eyes;
    const auto pose = [&](const float* base, auto& s, auto& w) { return p.pose_first_person(base, s, w); };
    CHECK(eyes.look(*p.character(), p.skin(), p.world(), pose, 1.5f) && eyes.problem().empty());
    const auto size_of = [&](const char* role) {
        const auto j = static_cast<std::size_t>(p.character()->joint_index(*p.character()->state()->joint_of(role)));
        const float* m = eyes.skin() + j * 16;
        return std::abs(m[0]) + std::abs(m[1]) + std::abs(m[2]);
    };
    CHECK(size_of("hand_r") > 0.01f && size_of("head") < 1e-6f && size_of("hips") < 1e-6f);
    const float ahead = eyes.lens().view[10];  // it looks to -Z
    CHECK(ahead > 0.999f);
    eyes.turn(-360, 0);  // a quarter to the left
    CHECK(std::abs(eyes.yaw - 90) < 1e-3f && eyes.look(*p.character(), p.skin(), p.world(), pose, 1.5f) && std::abs(eyes.lens().view[2] - 1) < 1e-3f);
    eyes.turn(0, -10000);
    eyes.zoom(1000);
    CHECK(eyes.pitch == Camera::kMaxPitch && eyes.fov == EyesView::kMinFov);
    CHECK(!eyes.look(*p.character(), nullptr, nullptr, pose, 1) && !eyes.problem().empty());
    p.set_first_person(false);
    CHECK(!differs());
}

// GraphCanvasViewTest's cases (openmason-tool), for the canvas both graph editors get.
void canvas() {
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    const std::vector<CanvasBox> boxes{CanvasBox::of(0, 0, 160, 1, 2), CanvasBox::of(300, 40, 160, 3, 1)};
    CanvasView v;
    v.pan(37, -12);
    v.set_zoom(1.7);
    const CanvasPoint there = v.to_canvas(v.to_screen({123.5, -48}));
    CHECK(near(there.x, 123.5) && near(there.y, -48));
    const CanvasPoint under = v.to_canvas({250, 180});
    v.zoom_about({250, 180}, 1.2);
    CHECK(near(v.zoom(), 2.04) && near(v.to_screen(under).x, 250) && near(v.to_screen(under).y, 180));
    v.zoom_about({}, 1000);
    CHECK(v.zoom() == CanvasView::kMaxZoom);
    v.zoom_about({}, 1e-6);
    CHECK(v.zoom() == CanvasView::kMinZoom);

    const CanvasBox high = CanvasBox::of(10, 20, 10, 4, 2);
    CHECK(near(high.height, CanvasBox::kHeader + 4 * CanvasBox::kRow + CanvasBox::kFooter) && high.width == CanvasBox::kMinWidth);
    CHECK(near(CanvasBox::of(0, 0, 200, 0, 0).height, CanvasBox::kHeader + CanvasBox::kRow + CanvasBox::kFooter));
    CHECK(high.pin(false, 1).x == 10 && near(high.pin(false, 1).y, 20 + CanvasBox::kHeader + 1.5 * CanvasBox::kRow) && high.pin(true, 0).x == 10 + high.width);

    v = {};
    const std::vector<CanvasBox> stacked{CanvasBox::of(0, 0, 200, 1, 1), CanvasBox::of(50, 10, 200, 1, 1)};
    CHECK(v.box_at(stacked, {60, 30}) == 1 && v.box_at(stacked, {10, 30}) == 0 && v.box_at(stacked, {900, 900}) == -1);
    const CanvasPoint in = boxes[1].pin(false, 2), out = boxes[1].pin(true, 0);
    CHECK((v.pin_at(boxes, in, 8) == CanvasView::Pin{1, false, 2}) && (v.pin_at(boxes, out, 8) == CanvasView::Pin{1, true, 0}));
    CHECK((v.boxes_in(boxes, {-10, -10}, {50, 50}) == std::vector{0}) && (v.boxes_in(boxes, {470, 100}, {-5, -5}) == std::vector{0, 1}) && v.boxes_in(boxes, {600, 600}, {700, 700}).empty());
    const std::vector curves{CanvasCurve::between({0, 0}, {300, 100}), CanvasCurve::between({0, 200}, {300, 300})};
    const CanvasPoint middle = curves[0].at(0.5);
    CHECK(near(curves[0].at(0).x, 0) && near(curves[0].at(1).y, 100) && curves[0].distance({0, 0}) < 1e-6);
    CHECK(v.curve_at(curves, {middle.x + 2, middle.y + 2}, 7) == 0 && v.curve_at(curves, {middle.x + 40, middle.y - 40}, 7) == -1 && v.curve_at(curves, curves[1].at(0.3), 7) == 1);
    v.pan(100, 50);
    v.set_zoom(2);
    const CanvasPoint pin = v.to_screen(boxes[0].pin(true, 1));
    CHECK((v.pin_at(boxes, {pin.x + 3, pin.y - 2}, 10) == CanvasView::Pin{0, true, 1}) && v.pin_at(boxes, {pin.x + 40, pin.y}, 10).box == -1);

    v.frame(boxes, 800, 600);
    for (const CanvasBox& b : boxes) {
        const CanvasPoint low = v.to_screen({b.x, b.y}), top = v.to_screen({b.x + b.width, b.y + b.height});
        CHECK(low.x >= 0 && low.y >= 0 && top.x <= 800 && top.y <= 600);
    }
    v.frame({}, 800, 600);
    CHECK(v.zoom() == 1);
}

void resources() {
    for (const char* id : {"mason-spectrum-dark", "mason-spectrum-light"}) {
        const Theme t = Theme::from_json(*parse_json(*embedded_file(std::string("/themes/") + id + ".json")));
        CHECK(t.id == id && t.colors.size() == 53 && t.status.size() == 4);
    }
    CHECK(refusal([] { Theme::from_json(*parse_json(R"({"id": "x", "name": "X", "colors": {"Text": [2, 0, 0]}})")); }).contains("Text"));
    for (const char* s : {"/shaders/model/lit.vert", "/shaders/model/lit.frag", "/shaders/debug/lines.frag", "/shaders/viewer/grid.frag"}) {
        const std::string source = shader_source(s);
        CHECK(source.starts_with("#version 330 core") && !source.contains("\n#include \""));
    }
    CHECK(!refusal([] { shader_source("/shaders/none"); }).empty());

    Camera c;
    c.set(10, 0, 0, 60);
    CHECK(std::abs(c.position()[2] - 10) < 1e-5f && std::abs(c.view()[14] + 10) < 1e-5f);
    c.set(5, 200, -90, 500);
    CHECK(c.pitch() == Camera::kMaxPitch && c.yaw() == 270 && c.fov() == Camera::kMaxFov);
    c.frame({-1, 0, -1}, {1, 2, 1});
    for (int i = 0; i < 100; ++i) c.update(0.05f);
    CHECK(c.target()[1] == 1 && c.distance() > 1.7f && c.distance() < 5);
}

}  // namespace

// One part a process, so that they run side by side: core, plugins, characters, graphs, models [another game's resources].
int main(int argc, char** argv) {
    const std::string_view part = argc > 1 ? argv[1] : "";
    if (part == "core") {
        values();
        settings();
        keys();
        projects();
        shared_project();
        sessions();
        documents();
        native_histories();
        assets();
        gizmo();
        canvas();
        schemas();
        resources();
    } else if (part == "plugins") {
        plugins();
        broken_plugins();
    } else if (part == "models") {
        models(argc > 2 ? fs::path(argv[2]) : kGame);
    } else if (part == "characters") {
        characters();
    } else if (part == "graphs") {
        graphs();
        first_person();
    } else if (part == "projects") {  // by hand: any folder of projects, only read
        int files = 0;
        for (fs::recursive_directory_iterator it(argc > 2 ? argv[2] : "."), end; it != end; ++it) {
            if (it->path().extension() != kProjectExtension) continue;
            const auto text = read_file(it->path());
            const auto file = text ? ProjectFile::parse(*text) : std::nullopt;
            if (!file || file->text() != *text) std::fprintf(stderr, "%s changes\n", to_utf8(it->path()).c_str()), ++failures;
            ++files;
        }
        std::printf("%d projects\n", files);
    } else {
        std::fprintf(stderr, "core, plugins, models, characters or graphs?\n");
        return 2;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures.load());
    return failures ? 1 : 0;
}
