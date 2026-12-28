// The C++ editor without a window (apps/editor, OpenMason #7): values, settings, keys, projects, plugins, models.

#include "core/document.hpp"
#include "core/embedded.hpp"
#include "core/keybinds.hpp"
#include "core/log.hpp"
#include "core/project.hpp"
#include "model/character_document.hpp"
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

// One part a process, so that they run side by side: core, plugins, characters, models [another game's resources].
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
        schemas();
        resources();
    } else if (part == "plugins") {
        plugins();
        broken_plugins();
    } else if (part == "models") {
        models(argc > 2 ? fs::path(argv[2]) : kGame);
    } else if (part == "characters") {
        characters();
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
        std::fprintf(stderr, "core, plugins, models or characters?\n");
        return 2;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures.load());
    return failures ? 1 : 0;
}
