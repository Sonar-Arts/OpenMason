// The C++ editor without a window (apps/editor, OpenMason #7): values, settings, keys, projects, plugins, models.

#include "core/desktop.hpp"
#include "core/document.hpp"
#include "core/embedded.hpp"
#include "core/keybinds.hpp"
#include "core/log.hpp"
#include "core/project.hpp"
#include "model/animation_keys.hpp"
#include "model/asset_picture.hpp"
#include "model/animation_player.hpp"
#include "model/character_document.hpp"
#include "model/graph_preview.hpp"
#include "model/held_items.hpp"
#include "view/animation_shapes.hpp"
#include "view/point_drag.hpp"
#include "view/canvas_view.hpp"
#include "view/eyes.hpp"
#include "model/model_file.hpp"
#include "model/native_history.hpp"
#include "model/pick_table.hpp"
#include "model/scaffold.hpp"
#include "plugin/assets.hpp"
#include "plugin/host.hpp"
#include "view/gizmo.hpp"

#include "omformat/zip_archive.hpp"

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

void ages() {
    const auto both = [](std::string_view then, std::string_view now, const char* brief, const char* words) {
        CHECK(age_text(then, now, AgeStyle::brief) == brief);
        CHECK(age_text(then, now, AgeStyle::words) == words);
    };
    const std::string_view now = "2026-06-15T12:00:00";
    both("2026-06-15T11:59:01", now, "now", "Just now");
    both("2026-06-15T11:59:00", now, "1m", "1 min ago");
    both("2026-06-15T11:01:00", now, "59m", "59 min ago");
    both("2026-06-15T11:00:00", now, "1h", "1h ago");
    both("2026-06-14T13:00:00", now, "23h", "23h ago");
    both("2026-06-14T12:00:00", now, "1d", "1d ago");
    both("2026-06-09T12:00:00", now, "6d", "6d ago");
    both("2026-06-08T12:00:00", now, "1w", "1w ago");
    both("2026-05-19T12:00:00", now, "3w", "3w ago");
    both("2026-05-18T12:00:00", now, "May 18", "May 18, 2026");
    both("2026-06-15T11:00", "2026-06-15T12:00", "1h", "1h ago");
    both("2026-06-15T11:00:00.500", "2026-06-15T12:00:00.000", "59m", "59 min ago");
    both("2026-06-15T12:00:01", now, "now", "Just now");
    both("2026-05-18T12:00:00", "yesterday", "May 18", "May 18, 2026");
    both("2026-02-01T00:00:00", "2026-03-01T00:00:00", "Feb 1", "Feb 1, 2026");
    both("2025-12-31T00:00:00", "2026-01-28T00:00:00", "Dec 31", "Dec 31, 2025");
    both("2028-02-29T00:00:00", "2028-03-28T00:00:00", "Feb 29", "Feb 29, 2028");
    for (const char* bad : {"", "yesterday", "2026-13-01T00:00:00", "2026-02-30T00:00:00"}) {
        CHECK(age_text(bad, now, AgeStyle::brief).empty());
        CHECK(age_text(bad, now, AgeStyle::words).empty());
    }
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
    CHECK(!show_folder(folder / "missing"));
    put(folder / "plain.txt", "x");
    CHECK(!show_folder(folder / "plain.txt"));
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
    CHECK(names(AssetOrder::name, false) == "A UI/x/y/a b deep/B c clip cow Scenes/s ");
    CHECK(names(AssetOrder::type, false) == "A b deep/B c Scenes/s UI/x/y/a clip cow ");
    CHECK(names(AssetOrder::type, true) == "cow clip UI/x/y/a Scenes/s c deep/B b A ");
    CHECK(names(AssetOrder::name, false, "C") == "c clip cow " && names(AssetOrder::name, false, "zz").empty());
}

// The small pictures of the project browser, by the Java editor's rules (ThumbnailGL).
void pictures() {
    using cenda::omformat::RgbaImage;
    const RgbaImage two{2, 1, {10, 20, 30, 255, 200, 100, 0, 0}};  // half of it is empty
    const RgbaImage p = framed_picture(two, 32);
    const auto at = [&](int x, int y) {
        const unsigned char* c = &p.pixels[static_cast<std::size_t>(y * 32 + x) * 4];
        return std::array<int, 4>{c[0], c[1], c[2], c[3]};
    };
    CHECK(p.width == 32 && p.height == 32 && at(0, 5) == (std::array{0x66, 0x66, 0x66, 255}) && at(31, 31) == at(0, 0));
    CHECK(at(1, 1) == (std::array{10, 20, 30, 255}) && at(15, 30) == at(1, 1));
    CHECK(at(16, 1) == (std::array{0xCC, 0xCC, 0xCC, 255}) && at(24, 1) == (std::array{0x99, 0x99, 0x99, 255}) && at(24, 8) == at(16, 1));
    CHECK(framed_picture({}, 16).width == 0);
}

// Where the Java editor keeps its panels: below the folder it was started in, the latest first.
void java_layouts() {
    const TempFolder folder;
    CHECK(java_layouts_from({}).empty());
    const fs::path first = folder / "game/openmason-tool/imgui.ini", second = folder / "game/openmason-tool/openmason-tool/imgui.ini";
    put(first, "x");
    put(second, "x");
    const auto now = fs::last_write_time(second);
    fs::last_write_time(first, now - std::chrono::hours(1));
    const auto found = [&](const fs::path& from) {
        auto all = java_layouts_from(from);
        std::erase_if(all, [&](const fs::path& p) { return !is_inside(p, folder.path()); });  // what lies above it is not ours
        return all;
    };
    CHECK(found(folder / "game") == std::vector({normalized(second), normalized(first)}));
    CHECK(found(folder / "game/openmason-tool") == found(folder / "game"));
    fs::last_write_time(first, now + std::chrono::hours(1));
    CHECK(found(folder / "game/deep/er").front() == normalized(first));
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
    e.host.set_services({[&](std::string_view s) { said = s; }, [] { return Value(); }, {}, {}});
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
           "assert(mason.editor.info().api == '1.8' and mason.texture.current() == nil)\n"
           "mason.on('boom', function() error('boom') end)\nmason.on('big', function(p) assert(#p.text == 100000) end)");
    plugin("p-texture", R"(, "contributes": {"textureActions": [{"command": "nobody.has"}]})");
    plugin("q-texture", R"(, "logic": "logic.lua", "contributes": {"commands": [{"id": "q.pack", "title": "Pack"}],
                           "textureActions": [{"command": "q.pack", "order": 3, "separator": true, "needsTexture": false}]})", "mason.command('q.pack', function() end)");
    const std::string game = R"(, "contributes": {"gameTargets": [{"id": "r"}], "uiHosts": [{"id": "r.ui", "target": "r", "host": ")", rest = R"(", "fixture": "f.json"}]})";
    plugin("r-host", game + "nowhere.json" + rest);
    plugin("s-host", game + "logic.lua" + R"(", "fixture": "f.json"}, {"id": "s.ui", "target": "r", "host": "logic.lua)" + rest, "-- a file");
    plugin("t-host", R"(, "contributes": {"uiHosts": [{"id": "t.ui", "target": "nobody", "host": "logic.lua)" + rest, "-- a file");
    plugin("u-host", game + "logic.lua" + rest, "-- a file");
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
    CHECK(e.known.file_types.size() == 1 && e.known.file_types.owner_of("x") == "l-good" && e.known.commands.size() == 1);
    const TextureAction* const action = e.known.texture_actions.find("q.pack");
    CHECK(e.state("p-texture") == State::failed && e.known.texture_actions.size() == 1 && action && action->order == 3 && action->separator && !action->needs_texture);
    // A file that is missing, two for a game, a game nobody has.
    CHECK(e.state("r-host") == State::failed && e.state("s-host") == State::failed && e.state("t-host") == State::failed && e.state("u-host") == State::active);
    CHECK(e.known.ui_hosts.size() == 1 && e.known.ui_hosts.owner_of("r.ui") == "u-host");
    const auto count = [&](State s) { return std::ranges::count(e.host.statuses(), s, &PluginHost::Status::state); };
    CHECK(count(State::duplicate) == 1 && count(State::unreadable) == 2);
    CHECK(Log::instance().lines().size() > 5);
    e.host.event("boom");
    CHECK(Log::instance().lines().back().text.contains("boom"));
    const std::size_t lines = Log::instance().lines().size();
    e.host.event("big", Object{{"text", std::string(100000, 'x')}});
    CHECK(Log::instance().lines().size() == lines);
}

// What the manifest of a plugin with these contributions is refused for; "" = it is not.
std::string refused_manifest(const std::string& contributes, const std::map<std::string, std::string>& files = {}) {
    const TempFolder folder;
    fs::create_directories(folder / "plugins/p");
    put(folder / "plugins/p/plugin.json", R"({"id": "p", "version": "1", "api": "1.7", "logic": "logic.lua", "contributes": )" + contributes + "}");
    put(folder / "plugins/p/forms.lua", "mason.form('f', {})");
    put(folder / "plugins/p/logic.lua", "mason.tool('p_hello', function(a) return 'hello ' .. a.name end)");
    for (const auto& [name, content] : files) put(folder / "plugins/p" / name, content);
    Editor e(folder / "settings");
    e.host.load({folder / "plugins"});
    return e.host.statuses().front().detail;
}

void asset_contributions() {
    const auto container = [](const std::string& more, const std::string& type = "box") {
        return refused_manifest(R"({"fileTypes": [{"id": "box", "name": "Box", "extension": ".box"}], "assetContainers": [{"fileType": ")" + type + R"(", "name": "BOX", )" + more + "}]}");
    };
    const std::string fields = R"("fields": {"id": "$id", "layer": {"keep": 1}, "mesh": "$mesh?"})";
    CHECK(container(R"("model": "m.omo", )" + fields).empty());
    CHECK(container(fields).contains("texture is missing") && container(R"("model": "m.omo", )" + fields, "crate").contains("no file type crate"));
    CHECK(container(R"("model": "m.omo")").contains("fields must be an object") && container(R"("model": "m.omo", "colour": 1, )" + fields).contains("unknown field colour"));
    CHECK(container(R"("model": "m.omo", "fields": {"id": "$ident"})").contains("nothing is called $ident"));
    CHECK(container(R"("model": "m.omo", "fields": {"extensions": 1})").contains("extensions") && container(R"("model": "m.omo", "fields": {"a": {"b": 1}})").contains("keep"));
    CHECK(container(R"("model": "m.omo", "tabs": {"states": 1}, )" + fields).contains("does not have"));
    CHECK(container(R"("model": "m.omo", "states": {"folder": "s", "fields": {"name": "$name"}}, )" + fields).contains("slash"));
    CHECK(container(R"("model": "m.omo", "states": {"folder": "s/", "fields": {"name": "$id"}}, )" + fields).contains("nothing is called $id"));
    CHECK(container(R"("model": "m.omo", "gather": {"into": "game", "fields": ["a"]}, )" + fields).contains("JSON pointer"));

    const auto held = [](const std::string& more) { return refused_manifest(R"({"heldItems": [{"id": "h", "title": "H", "folder": "x", )" + more + "}]}"); };
    CHECK(held(R"("grip": "/held")").empty() && held(R"("frame": {"fit": true}, "defaults": {"file": "g.json", "grips": [{"is": {"/a": "b"}, "grip": "/c"}]})").empty());
    CHECK(held(R"("grip": "/held", "frame": {"fit": 1})").contains("fit") && held(R"("defaults": {"file": "g", "grips": [{"is": "b", "grip": "/c"}]})").contains("is"));
    const auto beside = [](const std::string& more) { return refused_manifest(R"({"fileTypes": [{"id": "box", "name": "Box", "extension": ".box"}], )" + more + "}"); };
    const std::string number = R"("numericIds": [{"id": "n", "title": "Boxes", "fileType": "box", "type": "box", "folder": "box", "number": )";
    CHECK(beside(number + R"("/n"}])").empty() && beside(number + R"("n"}])").contains("JSON pointer") && beside(number + R"("/n", "reserved": [{"object": "a"}]}])").contains("number"));
    CHECK(beside(R"("objectGroups": [{"id": "g", "title": "Sets", "pointer": "/sets"}])").contains("prefix"));
    const auto section = [&](const std::string& more, const std::string& forms = R"("assetForms": [{"id": "f", "files": "forms.lua"}], )") {
        return beside(forms + R"("assetSections": [{"id": "s", "title": "S", "fileType": "box", "pointer": "/s", "schema": {}, )" + more + "}]");
    };
    CHECK(section(R"("form": "f", "place": "metadata", "in": ["editor", "export"])").empty());
    CHECK(section(R"("form": "f")", "").contains("no assetForms") && section(R"("place": "top")").contains("tab or metadata") && section(R"("in": "viewer")").contains("editor and export"));
    CHECK(beside(R"("assetForms": [{"id": "f", "files": "gone.lua"}])").contains("no gone.lua"));
}

// Tools, guides and knowledge for agents, and what those may save.
void agent_contributions() {
    const auto with = [](const std::string& tool, const std::string& more = "") {
        const std::string container = R"("fileTypes": [{"id": "box", "name": "Box", "extension": ".box")" + more + R"(}, {"id": "bag", "name": "Bag", "extension": ".bag"}],
            "assetContainers": [{"fileType": "box", "name": "BOX", "model": "m.omo", "fields": {"id": "$id"}}], )";
        return refused_manifest("{" + container + R"("agentTools": [{"id": "p.tools", "summary": "Tools", "file": "tools.json"}]})", {{"tools.json", R"({"tools": [)" + tool + "]}"}});
    };
    const auto tool = [](const std::string& does, const std::string& name = "p_hello") {
        return R"({"name": ")" + name + R"(", "description": "d", "inputSchema": {"type": "object"}, "does": )" + does + "}";
    };
    CHECK(with(tool("\"script\"")).empty() && with(tool(R"({"asset": "list", "fileType": ["box"]})")).empty() && with(tool(R"({"asset": "draft_open", "fileType": "box"})")).empty());
    CHECK(with(tool("\"script\"", "p_nobody")) == "nothing handles the tool p_nobody");
    CHECK(with(tool("\"magic\"")).contains("does must be \"script\"") && with(tool(R"({"asset": "burn", "fileType": "box"})")).contains("nothing is called burn"));
    CHECK(with(tool(R"({"asset": "list"})")).contains("fileType is missing") && with(tool(R"({"asset": "list", "fileType": "bag"})")).contains("no asset container bag"));
    CHECK(with(tool(R"({"asset": "draft_get", "fileType": ["box", "box"]})")).contains("one file type") && with(tool(R"({"asset": "item_mesh", "fileType": "box"})")).contains("a BOX has no mesh"));
    CHECK(with(tool(R"({"asset": "export", "fileType": "box"})")).contains("does not say where to save"));
    CHECK(with(tool(R"({"asset": "export", "fileType": "box"})"), R"(, "save": {"root": "target", "folder": "box", "name": "box"})").empty());
    CHECK(with(tool("\"script\""), R"(, "save": {"root": "desktop", "name": "box"})").contains("project, target or exports") && with(tool("\"script\""), R"(, "save": {"root": "project"})").contains("needs name"));
    CHECK(with(tool("\"script\"") + ", " + tool("\"script\"")).contains("two tools p_hello") && with("").contains("a list of tools") && with(R"({"name": "a"})").contains("needs description"));
    CHECK(with(R"({"name": "a", "description": "d", "does": "script"})").contains("inputSchema must describe an object"));
    const std::string group = R"({"agentTools": [{"id": "p.tools", "summary": "Tools", "file": "tools.json"}]})";
    CHECK(refused_manifest(group).contains("the plugin has no tools.json") && refused_manifest(group, {{"tools.json", "{"}}).starts_with("tools.json: ") && refused_manifest(group, {{"tools.json", R"({"tool": []})"}}).contains("tools"));
    CHECK(refused_manifest(R"({"agentTools": [{"id": "a", "summary": "s", "file": "t.json"}, {"id": "b", "summary": "s", "file": "t.json"}]})", {{"t.json", R"({"tools": [)" + tool("\"script\"") + "]}"}}).contains("already in a"));
    CHECK(refused_manifest(R"({"guides": [{"id": "g", "file": "g.md"}], "knowledge": [{"id": "g", "file": "g.md"}]})", {{"g.md", "# G"}}).empty());
    CHECK(refused_manifest(R"({"guides": [{"id": "g", "file": "g.md"}]})").contains("no g.md") && refused_manifest(R"({"knowledge": [{"id": "G", "file": "g.md"}]})", {{"g.md", "# G"}}).contains("lowercase"));

    // The game's plugin; and a function, called.
    const TempFolder folder;
    put(folder / "plugins/p/plugin.json", R"({"id": "p", "version": "1", "api": "1.7", "logic": "l.lua", "contributes": {"agentTools": [{"id": "p", "summary": "s", "file": "t.json"}]}})");
    put(folder / "plugins/p/t.json", R"({"tools": [)" + tool("\"script\"") + ", " + tool("\"script\"", "p_table") + "]}");
    put(folder / "plugins/p/l.lua", "mason.tool('p_hello', function(a) return 'hello ' .. a.name end)\nmason.tool('p_table', function(a) return { list = { 1, 2 }, name = a.name } end)");
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins", folder / "plugins"});
    CHECK(e.known.agent_tools.size() == 3 && e.known.guides.find("assets")->text.starts_with("# Asset lens") && e.known.knowledge.find("stonebreak_conventions"));
    CHECK(e.known.file_types.find("sbo")->save.folder == "sbo.block" && e.known.file_types.find("sbt")->save.root.empty());
    const AgentTools* const mine = e.known.agent_tools.find("p");
    CHECK(mine->tools[0].run(Object{{"name", "you"}}).as_string() == "hello you" && mine->tools[1].run(Object{{"name", "x"}})["list"].array()->size() == 2);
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
    CHECK(!refusal([] { load_model("nonsense", Bare::yes); }).empty() && !refusal([] { load_clip("nonsense", nullptr); }).empty());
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
    CHECK(c.auto_map().matches.size() == 33 && c.state()->count(CC_SEVERITY_ERROR) == 0);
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
    CHECK(c.state()->goals.size() == before->goals.size() && c.history().undo_label() == "fit T-pose");
    for (const float x : {1.f, 2.f, 3.f}) {
        const float to[] = {x, 0, 0};
        c.edit("Turn", "pose", [&](cc_char* d) { return cc_char_pose_set(d, c.joints().back().id.c_str(), to); });
    }
    CHECK(c.history().undo() && c.history().undo_label() == "fit T-pose" && c.state()->pose.size() == before->pose.size());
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
    GraphDocument g(fs::path(), project);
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
    GraphPreview p(g, known);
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
    const GraphDocument g(file, project);
    GraphPreview p(g, known);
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

// Files chosen in a dialog are written so that they are found again elsewhere.
void graph_references(const fs::path& folder, const Contributions& known) {
    const fs::path project = folder / "Game", graphs = project / "AnimGraphs";
    const auto whole = [](const fs::path& p) { return to_utf8(normalized(p)); };
    std::string error;
    // In the project from its folder, however deep the graph lies; outside from the graph, at most two folders up.
    put(folder / "Shared/far.omanim", "");
    GraphDocument placed(fs::path(), project);
    CHECK(placed.save_as(graphs / "Deep/Er/placed.omanimgraph", &error) == SaveResult::saved);
    CHECK(placed.reference_to(project / "Clips/Idle.omanim") == "Clips/Idle.omanim" && placed.reference_to(graphs / "Deep/a.omanim") == "AnimGraphs/Deep/a.omanim");
    CHECK(placed.reference_to(folder / "Shared/far.omanim") == whole(folder / "Shared/far.omanim"));
    GraphDocument near(fs::path(), project);
    CHECK(near.save_as(graphs / "near.omanimgraph", &error) == SaveResult::saved && near.reference_to(folder / "Shared/far.omanim") == "../../Shared/far.omanim");
    CHECK(normalized(near.file_of("../../Shared/far.omanim")) == normalized(folder / "Shared/far.omanim"));
    near.set_project({});
    CHECK(near.reference_to(project / "Clips/Idle.omanim") == "../Clips/Idle.omanim");
    near.set_project(project);
    // Another file beside the graph has the path the chosen one has in the project.
    put(graphs / "Deep/Er/Clips/Idle.omanim", "");
    CHECK(placed.reference_to(project / "Clips/Idle.omanim") == "../../../Clips/Idle.omanim");
    CHECK(normalized(placed.file_of("../../../Clips/Idle.omanim")) == normalized(project / "Clips/Idle.omanim"));
    fs::remove_all(graphs / "Deep");

    // Without a file the paths are whole; the first save settles them, also those of the steps to undo, and is no step itself.
    GraphDocument g(fs::path(), project);
    g.edit("Make", {}, {operation("slot", {{"name", "idle"}}), operation("node", {{"id", "body"}, {"type", "clip"}, {"slot", "idle"}}), operation("graph", {{"root", "body"}})});
    g.set_character(g.reference_to(project / "Characters/goblin.omchar"));
    g.set_clip("idle", "file:" + g.reference_to(project / "Clips/Walking.omanim"));
    g.set_clip("idle", "file:" + g.reference_to(project / "Clips/Idle.omanim"));
    CHECK(g.state()->character == whole(project / "Characters/goblin.omchar"));
    GraphPreview p(g, known);
    p.follow();
    CHECK(p.running() && p.trouble("idle").empty());
    put(folder / "file", "");
    CHECK(g.save_as(folder / "file/none.omanimgraph", &error) != SaveResult::saved && g.state()->character == whole(project / "Characters/goblin.omchar"));
    CHECK(g.save_as(graphs / "chosen.omanimgraph", &error) == SaveResult::saved && !g.unsaved() && g.history().undo_label() == "preview setup");
    const std::string saved = *read_file(g.path());
    CHECK(g.state()->character == "Characters/goblin.omchar" && g.state()->clips.at("idle") == "file:Clips/Idle.omanim" && saved == g.bytes());
    CHECK(!saved.contains(to_utf8(folder.filename())) && GraphDocument(g.path()).state()->file == g.state()->file);
    p.follow();
    CHECK(p.running() && p.trouble("idle").empty());
    CHECK(g.history().undo() && g.state()->clips.at("idle") == "file:Clips/Walking.omanim" && g.save(false, &error) == SaveResult::saved);
    CHECK(!read_file(g.path())->contains(to_utf8(folder.filename())));
    CHECK(g.history().redo() && g.save(false, &error) == SaveResult::saved && read_file(g.path()) == saved);
    g.set_character(g.state()->character);
    CHECK(!g.unsaved());  // the same again is no step

    // The project elsewhere: it still plays, and there is nothing left where it was.
    const fs::path moved = folder / "Elsewhere/Copy";
    fs::create_directories(moved.parent_path());
    fs::rename(project, moved);
    const GraphDocument there(moved / "AnimGraphs/chosen.omanimgraph", moved);
    GraphPreview plays(there, known);
    plays.follow();
    CHECK(plays.running() && plays.trouble("idle").empty() && plays.step(0.1f));
    fs::rename(moved, project);

    // Whole paths that were in a file stay, saved elsewhere too, until somebody chooses again.
    GraphDocument old(g.path(), project);
    old.set_character(whole(project / "Characters/goblin.omchar"));
    CHECK(old.save(false, &error) == SaveResult::saved);
    GraphDocument again(old.path(), project);
    CHECK(again.save_as(graphs / "again.omanimgraph", &error) == SaveResult::saved && again.state()->character == whole(project / "Characters/goblin.omchar"));
    again.set_character(again.reference_to(project / "Characters/goblin.omchar"));
    CHECK(again.state()->character == "Characters/goblin.omchar");
    // Saved in another folder it finds the same files, also after undoing and redoing; that is no step itself.
    const fs::path shared = folder / "Shared/far.omanim", deep = graphs / "Deep/Er", gone = "../../Shared/gone.omanim";
    const auto clip_of = [](const GraphDocument& d, const char* slot) { return d.state()->clips.at(slot).substr(5); };
    const auto finds_it = [&](const GraphDocument& d, const char* slot, const fs::path& file) { return normalized(d.file_of(clip_of(d, slot))) == normalized(file); };
    put(folder / "Shared/near.omanim", "");
    put(graphs / "outside.omanimgraph", R"({"format": "omanimgraph", "version": "1.0", "name": "outside",
        "editor": {"preview": {"character": "Characters/goblin.omchar", "later": 7, "slots": {"a": "file:../../Shared/far.omanim", "b": "file:../../Shared/gone.omanim",
        "c": "file:Clips/Idle.omanim", "d": "model:Idle"}}}})");
    GraphDocument o(graphs / "outside.omanimgraph", project);
    const std::string outside = *read_file(o.path());
    o.set_clip("a", "file:../../Shared/near.omanim");
    CHECK(o.history().undo() && !o.unsaved());
    CHECK(o.save_as(folder / "file/none.omanimgraph", &error) != SaveResult::saved && o.bytes() == outside && clip_of(o, "a") == "../../Shared/far.omanim");
    CHECK(o.save_as(graphs / "same.omanimgraph", &error) == SaveResult::saved && read_file(o.path()) == outside);
    CHECK(o.save_as(deep / "outside.omanimgraph", &error) == SaveResult::saved && !o.unsaved() && o.history().can_redo() && !o.history().can_undo());
    CHECK(clip_of(o, "a") == whole(shared) && clip_of(o, "b") == to_utf8(gone) && clip_of(o, "c") == "Clips/Idle.omanim");
    CHECK(o.state()->clips.at("d") == "model:Idle" && o.state()->character == "Characters/goblin.omchar");
    CHECK(o.state()->file["editor"]["preview"]["later"].as_integer(0) == 7 && GraphDocument(o.path(), project).state()->file == o.state()->file);
    CHECK(o.history().redo() && finds_it(o, "a", folder / "Shared/near.omanim") && o.history().undo() && finds_it(o, "a", shared));
    // A path that stood for a file from the old folder may be another file from the new one.
    CHECK(o.save_as(project / "Up/outside.omanimgraph", &error) == SaveResult::saved && finds_it(o, "a", shared));
    GraphDocument t(graphs / "outside.omanimgraph", project);
    CHECK(t.save_as(folder / "Lone/x/t.omanimgraph", &error) == SaveResult::saved && clip_of(t, "a") == "../../Shared/far.omanim");
    CHECK(t.save_as(folder / "Lone/t.omanimgraph", &error) == SaveResult::saved && clip_of(t, "a") == "../Shared/far.omanim");
    // From here it is found through the project's folder: it stays.
    CHECK(t.save_as(folder / "Lone/x/y/t.omanimgraph", &error) == SaveResult::saved && clip_of(t, "a") == "../Shared/far.omanim" && finds_it(t, "a", shared));
    put(folder / "Lone/Shared/far.omanim", "");
    t.set_clip("c", "file:" + t.reference_to(folder / "Lone/Shared/far.omanim"));
    CHECK(clip_of(t, "c") == "../../Shared/far.omanim" && finds_it(t, "c", folder / "Lone/Shared/far.omanim") && finds_it(t, "a", shared));
    CHECK(t.save(false, &error) == SaveResult::saved && GraphDocument(t.path()).state()->clips == t.state()->clips);
    CHECK(t.history().undo() && clip_of(t, "c") == "Clips/Idle.omanim" && finds_it(t, "a", shared) && t.history().redo());
    CHECK(t.save_as(folder / "Lone/t.omanimgraph", &error) == SaveResult::saved && finds_it(t, "c", folder / "Lone/Shared/far.omanim") && finds_it(t, "a", shared));
    // Without a project too, and whole paths stay whole.
    GraphDocument lone(graphs / "outside.omanimgraph");
    lone.set_character(whole(project / "Characters/goblin.omchar"));
    CHECK(lone.save_as(folder / "Lone/lone.omanimgraph", &error) == SaveResult::saved && clip_of(lone, "a") == "../Shared/far.omanim");
    CHECK(lone.state()->character == whole(project / "Characters/goblin.omchar"));
    fs::remove_all(graphs / "Deep");

    // A graph from before there was a project finds its files when there is one.
    GraphDocument early{fs::path()};
    early.set_character("Characters/goblin.omchar");
    GraphPreview finds(early, known);
    finds.follow();
    CHECK(!finds.character());
    early.set_project(project);
    finds.follow();
    CHECK(finds.character());
}

void graphs() {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    const fs::path project = folder / "Game";
    put_goblin(project, e.known);
    graph_references(folder.path(), e.known);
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
    GraphDocument g(project / "AnimGraphs/preview.omanimgraph", project);
    GraphPreview p(g, e.known);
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
    GraphDocument g(fs::path(), folder.path());
    g.edit("Make", {}, {operation("param", {{"name", "own"}, {"type", "float"}}), operation("slot", {{"name", "idle"}}), operation("slot", {{"name", "stab"}}),
                        operation("node", {{"id", "body"}, {"type", "clip"}, {"slot", "idle"}}), operation("node", {{"id", "arms"}, {"type", "clip"}, {"slot", "stab"}}),
                        operation("node", {{"id", "all"}, {"type", "layer"}, {"base", "body"},
                                           {"layers", Array{Object{{"node", "arms"}, {"weightParam", "own"}, {"view", "firstPerson"}}}}}),
                        operation("graph", {{"root", "all"}})});
    g.set_character("Characters/goblin.omchar");
    g.set_clip("idle", "file:Clips/Idle.omanim");
    g.set_clip("stab", "file:Clips/Stab.omanim");
    GraphPreview p(g, e.known);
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

    Camera walk;
    walk.set(10, 0, 0, 60);
    const float orbit_distance = walk.distance(), orbit_pitch = walk.pitch(), orbit_yaw = walk.yaw(), orbit_fov = walk.fov();
    const Vec3 orbit_target = walk.target(), orbit_position = walk.position();
    const Mat4 orbit_view = walk.view();
    walk.walk(1, 1, 1);  // the movement methods belong to walk mode
    CHECK(walk.position() == orbit_position && walk.target() == orbit_target);
    walk.set_mode(Camera::Mode::walk);
    CHECK(walk.mode() == Camera::Mode::walk && walk.position() == (Vec3{0, 5, 15}));
    CHECK(std::abs(walk.view()[10] - 1) < 1e-5f && std::abs(walk.view()[14] + 15) < 1e-5f);
    const auto direction = [&walk] {
        const Vec3 p = walk.position(), t = walk.target();
        return Vec3{t[0] - p[0], t[1] - p[1], t[2] - p[2]};
    };
    Vec3 d = direction();
    CHECK(std::abs(d[0]) < 1e-5f && std::abs(d[1]) < 1e-5f && std::abs(d[2] + 1) < 1e-5f);
    walk.mouse_sensitivity = 3;
    walk.rotate(10, 0);
    d = direction();
    float yaw = std::atan2(d[2], d[0]) * 57.29577951308232f;
    if (yaw < 0) yaw += 360.f;
    CHECK(std::abs(yaw - 300) < 0.01f);
    walk.rotate(0, 100);
    d = direction();
    CHECK(std::abs(std::asin(d[1]) * 57.29577951308232f - 89) < 0.01f);
    walk.rotate(0, -200);
    d = direction();
    CHECK(std::abs(std::asin(d[1]) * 57.29577951308232f + 89) < 0.01f);
    const Vec3 before_pan = walk.position(), before_target = walk.target();
    walk.pan(10, 20);
    CHECK(walk.position() == before_pan && walk.target() == before_target);
    walk.zoom(-1);

    const auto moved = [](float forward, float right, float up) {
        Camera camera;
        camera.set_mode(Camera::Mode::walk);
        camera.walk(forward, right, up);
        for (int i = 0; i < 100; ++i) camera.update(0.05f);
        return camera.position();
    };
    const Vec3 forward = moved(0.1f, 0.f, 0.f);
    CHECK(std::abs(forward[2] - 14) < 0.011f);
    const Vec3 right = moved(0.f, 0.1f, 0.f);
    CHECK(std::abs(right[0] - 1) < 0.011f);
    const Vec3 up = moved(0.f, 0.f, 0.1f);
    CHECK(std::abs(up[1] - 6) < 0.011f);

    const auto zoomed_z = [](float wheel) {
        Camera camera;
        camera.set_mode(Camera::Mode::walk);
        camera.zoom(wheel);
        camera.walk(0.1f, 0.f, 0.f);
        for (int i = 0; i < 100; ++i) camera.update(0.05f);
        return camera.position()[2];
    };
    CHECK(std::abs(zoomed_z(-1.f) - 13.975f) < 0.011f);
    CHECK(std::abs(zoomed_z(1.f) - 14.025f) < 0.011f);
    CHECK(std::abs(zoomed_z(-1000.f) - 10) < 0.011f);
    CHECK(std::abs(zoomed_z(1000.f) - 14.9f) < 0.011f);

    Camera reset;
    reset.set_mode(Camera::Mode::walk);
    reset.rotate(10, 20);
    reset.walk(0.1f, 0.1f, 0.1f);
    reset.reset();
    for (int i = 0; i < 100; ++i) reset.update(0.05f);
    const Vec3 rp = reset.position(), rt = reset.target();
    CHECK(std::abs(rp[0]) < 0.011f && std::abs(rp[1] - 5) < 0.011f && std::abs(rp[2] - 15) < 0.011f);
    CHECK(std::abs(rt[1] - rp[1]) < 0.011f && std::abs(rt[2] - rp[2] + 1) < 0.011f);

    walk.set_mode(Camera::Mode::orbit);
    CHECK(walk.distance() == orbit_distance && walk.pitch() == orbit_pitch && walk.yaw() == orbit_yaw && walk.fov() == orbit_fov);
    CHECK(walk.target() == orbit_target && walk.position() == orbit_position && walk.view() == orbit_view);
}

// --- Animations ---

Array numbers(std::initializer_list<float> v) { return Array(v.begin(), v.end()); }

KeyChoice chosen(KeyRow::Kind row, const std::string& target, std::initializer_list<float> times) { return {row, target, times}; }

// The steps of AnimationStepsFixtureTest (openmason-tool), which recorded the files from the Java editor.
void animation_steps(const fs::path& project, const Contributions& known) {
    std::string error;
    AnimationDocument* on = nullptr;
    const auto same = [&](const char* step) {
        const std::string name = std::string(step) + ".omanim";
        CHECK(on->save_as(project / "Animations" / name, &error) == SaveResult::saved && !on->unsaved());
        const std::string is = *read_file(on->path()), was = *read_file(kFixtures / "animations" / name);
#if defined(__linux__) && defined(__x86_64__)
        if (is != was) std::fprintf(stderr, "%s has other bytes\n", step), ++failures;
#endif
        const auto archive = [&](const std::string& bytes) { return open_archive(bytes, name, &error); };
        const auto now = archive(is), before = archive(was);
        CHECK(now->list("") == before->list(""));
        for (const std::string& entry : before->list("")) {
            const auto a = parse_json(now->read(entry).value_or("")), b = parse_json(*before->read(entry));
            if (a && b && !alike(*a, *b)) std::fprintf(stderr, "%s is another animation in %s\n", step, entry.c_str()), ++failures;
        }
    };
    const auto edit = [&](const char* what, Object members, const char* key = "") { on->edit("Edit", key, {operation(what, std::move(members))}); };
    const auto joint = [&](const char* name) { return on->model().joint_index(name); };
    const auto id = [&](const char* name) { return on->model().joints()[static_cast<std::size_t>(joint(name))].id; };
    using Row = KeyRow::Kind;

    AnimationDocument a({}, project / "Models/goblin.omo", project, known);
    on = &a;
    CHECK(a.title() == "New Clip" && !a.unsaved() && !a.history().can_undo() && a.state()->layers.size() == 1);
    same("new");

    a.key(0, joint("elbow_l"), 0);
    for (const float z : {70.5f, 64.25f}) edit("key", {{"layer", "Base"}, {"joint", id("elbow_l")}, {"time", 0.25f}, {"rot", numbers({0, 0, z})}}, "key");
    edit("key", {{"layer", "Base"}, {"joint", id("elbow_l")}, {"time", 0.5f}, {"easing", kEasings[3]}, {"pos", numbers({0.01f, -0.02f, 0.03f})}, {"rot", numbers({10.5f, 0, 20})}, {"scale", numbers({1, 1.1f, 1})}});
    a.key(0, joint("wrist_l"), 0.25f);
    edit("key", {{"layer", "Base"}, {"joint", id("wrist_l")}, {"time", 0.75f}, {"rot", numbers({0, 33.3f, 0})}});
    edit("header", {{"name", "Wave"}});
    edit("header", {{"duration", 1.5f}}, "duration");
    a.edit("Move", {}, move_keys(*a.state(), 0, chosen(Row::joint, id("elbow_l"), {0.25f}), 0.1f));
    a.edit("Ease", {}, ease_keys(*a.state(), 0, chosen(Row::joint, id("wrist_l"), {0.25f}), "STEP"));
    a.edit("Delete", {}, remove_keys(*a.state(), 0, chosen(Row::joint, id("wrist_l"), {0.75f})));
    same("keys");

    CHECK(a.add_layer("Arms", false) == "Arms");
    edit("layer", {{"name", "Arms"}, {"mask", Array{Object{{"joint", id("shoulder_l")}, {"weight", 1.0}, {"branch", true}}}}});
    edit("key", {{"layer", "Arms"}, {"joint", id("shoulder_l")}, {"time", 0.2f}, {"rot", numbers({0, 0, 45})}});
    edit("layer", {{"name", "Arms"}, {"weight", 0.5f}}, "weight");
    CHECK(a.add_layer("", true) == "Additive 2");
    edit("key", {{"layer", "Additive 2"}, {"joint", id("neck")}, {"time", 0.f}, {"rot", numbers({15, 0, 0})}});
    edit("layer", {{"name", "Additive 2"}, {"meshSpace", true}});
    for (const auto& [time, value] : {std::pair{0.f, 0.f}, {0.5f, 1.f}, {1.f, 0.25f}}) edit("layer_weight", {{"layer", "Additive 2"}, {"time", time}, {"value", value}});
    a.edit("Move", {}, move_keys(*a.state(), 2, chosen(Row::weight, "", {0.5f}), 0.1f));
    a.edit("Delete", {}, remove_keys(*a.state(), 2, chosen(Row::weight, "", {1.f})));
    CHECK(a.add_layer("", false) == "Layer 3");
    edit("layer", {{"name", "Layer 3"}, {"passthrough", false}});
    edit("layer", {{"name", "Layer 3"}, {"mute", true}});
    edit("layer", {{"name", "Layer 3"}, {"index", 2}});
    same("layers");

    // The Java editor took the joints right above it, also parts between the bones (add_limb does not).
    const auto& all = a.model().joints();
    const auto& end = all[static_cast<std::size_t>(joint("wrist_l"))];
    const auto& middle = all[static_cast<std::size_t>(end.parent)];
    edit("effector", {{"name", "IK wrist_l"}, {"kind", "twoBone"}, {"upper", all[static_cast<std::size_t>(middle.parent)].id}, {"mid", middle.id}, {"end", end.id}});
    const auto on_limb = [&](Object members) { edit("effector_key", [&] {
        members.insert(members.begin(), Field{"effector", "IK wrist_l"});
        return std::move(members);
    }()); };
    edit("match", {{"effector", "IK wrist_l"}, {"time", 0.5f}, {"to", "ik"}});
    on_limb({{"time", 0.9f}, {"weight", 1}, {"pos", numbers({0.35f, 0.6f, -0.3f})}});
    on_limb({{"time", 0.9f}, {"pole", numbers({0.6f, 0.5f, 0.4f})}});
    on_limb({{"time", 1.2f}, {"weight", 0}, {"pos", numbers({0.3f, 0.55f, -0.2f})}});
    CHECK(a.add_look_at(joint("neck")) == "Aim neck");
    edit("effector_key", {{"effector", "Aim neck"}, {"time", 0.3f}, {"weight", 1}, {"pos", numbers({0.5f, 1.25f, -2})}});
    a.edit("Move", {}, move_keys(*a.state(), 0, chosen(Row::effector, "Aim neck", {0.3f}), 0.2f));
    same("rig");

    const std::string root = a.model().joints().front().id;
    edit("clip_layer", {{"type", "OVERLAY"}});
    edit("clip_layer", {{"fadeIn", 0.2f}}, "fade");
    edit("clip_layer", {{"priority", 2}}, "priority");
    edit("clip_layer", {{"mask", Array{id("shoulder_l")}}});
    edit("root_motion", {{"joint", root}, {"axes", Array{"x", "z", "yaw"}}});
    edit("key", {{"layer", "Base"}, {"joint", root}, {"time", 0.f}, {"pos", numbers({0, 0, 0})}});
    edit("key", {{"layer", "Base"}, {"joint", root}, {"time", 1.2f}, {"pos", numbers({0.4f, 0, -1.1f})}, {"rot", numbers({0, 40, 0})}});
    edit("notify", {{"name", "footstep"}, {"time", 0.25f}, {"payload", Object{{"foot", "left"}, {"loud", 0.5}}}});
    edit("notify", {{"name", "range"}, {"time", 0.5f}, {"duration", 1.f}});
    edit("notify", {{"name", "event"}, {"time", 0.1f}});
    edit("notify", {{"index", 0}, {"remove", true}});
    edit("marker", {{"name", "foot"}, {"time", 0.25f}});
    edit("marker", {{"name", "other"}, {"time", 0.75f}});
    edit("curve", {{"name", "trail"}, {"keys", Array{Object{{"time", 0.f}, {"value", 0.f}}}}});
    edit("curve", {{"name", "trail"}, {"keys", Array{Object{{"time", 0.f}, {"value", 0.f}}, Object{{"time", 0.4f}, {"value", 0.85f}}}}});
    edit("additive", {{"reference", "frame"}, {"time", 0.2f}});
    edit("additive", {{"reference", "character"}});
    same("finished");

    // It poses the goblin as the Java editor did.
    AnimationPlayer p(a);
    const auto near = [](const Value& was, float is) { return std::abs(was.as_number(1e9) - static_cast<double>(is)) < 1e-4; };
    const auto at = [&](const Value& was, const auto& is) { return was.array() && std::ranges::equal(*was.array(), is, near); };
    const Value recorded = *parse_json(*read_file(kFixtures / "animations/poses.json"));
    for (const Value& was : *recorded.array()) {
        p.seek(static_cast<float>(was["time"].as_number(-1)));
        for (const bool joints_only : {true, false}) {
            p.joints_only = joints_only;
            p.pose();
            const std::span joints(cc_overlay_joints(p.overlay()), static_cast<std::size_t>(cc_overlay_joint_count(p.overlay())));
            std::vector<float> points;
            for (const cc_overlay_joint& j : joints) points.insert(points.end(), std::begin(j.point), std::end(j.point));
            CHECK(at(was[joints_only ? "joints" : "final"], points));
        }
        CHECK(was["handles"].array()->size() == p.handles().size());
        for (const Value& h : *was["handles"].array()) {
            const AnimationHandle* const is = p.handle(h["effector"].as_string());
            CHECK(is && at(h["target"], is->target) && at(h["end"], is->end) && near(h["weight"], is->weight) && is->kind == h["kind"].as_string());
            CHECK(is && is->pole.has_value() == (h.find("pole") != nullptr) && (!is->pole || at(h["pole"], *is->pole)));
        }
        // In place, the root stands where it began.
        p.in_place = true;
        p.pose();
        const auto way = [&](std::size_t i) { return static_cast<float>(was["way"].at_pointer("/" + std::to_string(i)).as_number(0)); };
        const auto back = shown_at(p, {way(0), way(1), way(2)});
        CHECK(std::hypot(back[0], back[1], back[2]) < 1e-4f);
        const auto there = model_point(p, shown_at(p, {1, 2, 3}));
        CHECK(std::hypot(there[0] - 1, there[1] - 2, there[2] - 3) < 1e-4f);
        p.in_place = false;
    }

    AnimationDocument walking({project / "Clips/Walking.omanim", {}, {}}, project / "Characters/goblin.omchar", project, known);
    on = &walking;
    edit("key", {{"layer", "Base"}, {"joint", "role:head"}, {"time", 0.25f}, {"rot", numbers({0, 0, 12.5f})}});
    const auto& tracks = walking.state()->layers[0].tracks;
    const auto role = std::ranges::find(tracks, "role:head", &AnimationState::Track::target);
    CHECK(role != tracks.end() && role->joint == walking.model().joint_index(*walking.model().state()->joint_of("head")));
    same("walking");

    AnimationDocument carried({}, project / "Characters/player.omchar", project, known);
    on = &carried;
    RetargetSource source(project / "Characters/goblin.omchar", project / "Clips/Walking.omanim", project, known);
    source.bake_onto(carried, "Retarget");
    CHECK(carried.state()->layers.size() == 2 && carried.state()->layers[1].tracks.size() > 5 && source.pose(100));
    CHECK(carried.history().undo() && carried.state()->layers.size() == 1 && !carried.history().can_undo() && carried.history().redo());
    same("retargeted");

    put(project / "Models/cube.omo", *read_file(kFixtures / "animations/cube.omo"));
    AnimationDocument shapes({}, project / "Models/cube.omo", project, known);
    on = &shapes;
    AnimationPlayer face(shapes);
    face.pose();
    CHECK(face.shapes().size() == 2 && face.shapes()[0].name == "Smile" && !face.shapes()[0].keyed);
    const auto shape = [&](const char* name, float time, float value) { edit("morph_key", {{"layer", "Base"}, {"morph", name}, {"time", time}, {"value", value}}); };
    shape("Smile", 0, 0);
    shape("Smile", 0.5f, 0.75f);
    shape("Frown", 0.2f, 0.4f);
    face.seek(0.25f);
    face.pose();
    CHECK(face.shapes()[0].keyed && std::abs(face.weights()[0] - 0.375f) < 1e-5f && std::abs(face.weights()[1] - 0.4f) < 1e-5f);
    shapes.edit("Move", {}, move_keys(*shapes.state(), 0, chosen(Row::shape, "Smile", {0.5f}), 0.2f));
    same("shapes");
}

// Its file, its model, and what the panels and the timeline ask for.
void animation_document(const fs::path& project, const Contributions& known) {
    std::string error;
    const auto open = [&](const fs::path& file, const fs::path& model = {}) { return std::make_unique<AnimationDocument>(AnimationDocument::Source{file, {}, {}}, model, project, known); };
    // Every clip of the game, opened and saved, is as it was; so is one that was edited and taken back.
    const std::string walking = *read_file(project / "Clips/Walking.omanim");
    const auto named = [&](const char* model) {
        const Handle<cm_clip, cm_clip_destroy> c(cm_clip_read(reinterpret_cast<const std::uint8_t*>(walking.data()), static_cast<std::int64_t>(walking.size()), nullptr));
        cm_clip_set_string(c.get(), CM_FIELD_MODEL_REF, model);
        const Handle<cc_bytes, cc_bytes_destroy> b(cm_clip_write(c.get()));
        return std::string(reinterpret_cast<const char*>(cc_bytes_data(b.get())), static_cast<std::size_t>(cc_bytes_size(b.get())));
    };
    const auto reference = [&](const std::string& bytes) { return AnimationDocument({{}, bytes, "x"}, project / "Models/goblin.omo", project, known).state()->model; };
    for (const char* model : {"../Models/goblin.omo", "Models/goblin.omo", "goblin"}) {
        const std::string was = named(model);
        put(project / "Clips/Named.omanim", was);
        const auto d = open(project / "Clips/Named.omanim");
        CHECK(d->model().joints().size() > 5 && !d->unsaved() && d->save(false, &error) == SaveResult::saved && read_file(d->path()) == was);
        d->edit("Rename", {}, {operation("header", {{"name", "Other"}})});
        CHECK(d->unsaved() && d->history().undo() && !d->unsaved() && d->bytes() == was);
        // Elsewhere its model is named anew, and stays so.
        CHECK(d->save_as(project / "Deep/er/Named.omanim", &error) == SaveResult::saved && reference(*read_file(d->path())) == "../../" + with_slashes(d->model_path().lexically_relative(project)));
        CHECK(d->save(true, &error) == SaveResult::saved && reference(*read_file(d->path())).starts_with("../../") && !d->history().can_undo());
        CHECK(!open(d->path())->unsaved());
    }
    // One that names none, or one that is gone, asks; with a model from somebody it names that.
    for (const char* model : {"", "gone.omo"}) {
        put(project / "Clips/Lost.omanim", named(model));
        bool asked = false;
        try {
            open(project / "Clips/Lost.omanim");
        } catch (const ModelWanted&) {
            asked = true;
        }
        CHECK(asked);
        const auto d = open(project / "Clips/Lost.omanim", project / "Models/goblin.omo");
        CHECK(!d->unsaved() && d->save(false, &error) == SaveResult::saved && open(d->path())->model_path() == project / "Models/goblin.omo");
    }
    put(project / "Clips/Broken.omanim", "x");
    CHECK(!refusal([&] { open(project / "Clips/Broken.omanim", project / "Models/goblin.omo"); }).empty());
    CHECK(refusal([&] { open(project / "Clips/Walking.omanim", project / "none.omo"); }).contains("none.omo"));

    // A clip somebody else keeps comes back as it went, and once edited still names the model it named.
    AnimationDocument handed({{}, named("goblin"), "State Walking"}, {}, project, known);
    CHECK(handed.path().empty() && !handed.unsaved() && handed.clip() == named("goblin") && handed.save(false, &error) == SaveResult::nowhere);
    handed.edit("Rename", {}, {operation("header", {{"name", "Stroll"}})});
    CHECK(reference(handed.clip()) == "goblin" && handed.title() == "Stroll");

    // The end to end test of the Java editor's tools: layers move the pose; FK to IK and back does not.
    const auto d = open(project / "Clips/Walking.omanim", project / "Models/goblin.omo");
    AnimationPlayer p(*d);
    const auto points = [&](float time) {
        p.seek(time);
        p.pose();
        std::vector<float> out;
        for (int i = 0; i < cc_overlay_joint_count(p.overlay()); ++i) out.insert(out.end(), cc_overlay_joints(p.overlay())[i].point, cc_overlay_joints(p.overlay())[i].point + 3);
        return out;
    };
    const auto apart = [](const std::vector<float>& a, const std::vector<float>& b) {
        float most = 0;
        for (std::size_t i = 0; i < a.size(); ++i) most = std::max(most, std::abs(a[i] - b[i]));
        return most;
    };
    const float t = 0.37f;
    const auto first = points(t);
    const auto edit = [&](const char* what, Object members) { d->edit("Edit", {}, {operation(what, std::move(members))}); };
    d->edit("Layers", {}, {operation("layer", {{"name", "Arms"}, {"weight", 0.5}, {"mask", Array{Object{{"joint", "shoulder_l"}, {"branch", true}}}}}),
                           operation("key", {{"layer", "Arms"}, {"joint", "elbow_l"}, {"time", 0}, {"rot", numbers({0, 0, 70})}}),
                           operation("layer", {{"name", "Nod"}, {"mode", "additive"}}),
                           operation("key", {{"layer", "Nod"}, {"joint", "neck"}, {"time", 0}, {"rot", numbers({15, 0, 0})}}),
                           operation("layer_weight", {{"layer", "Nod"}, {"time", 0}, {"value", 0}}), operation("layer_weight", {{"layer", "Nod"}, {"time", 0.5}, {"value", 1}})});
    CHECK(apart(first, points(t)) > 0.01f && std::abs(d->layer_value(1, d->model().joint_index("elbow_l"), 0)[5] - 70) < 1e-3f);
    const std::string limb = d->add_limb(d->model().joint_index("wrist_l"));
    CHECK(limb == "IK wrist_l" && std::string(cm_author_view(d->session())).contains(d->model().joints()[static_cast<std::size_t>(d->model().joint_index("shoulder_l"))].id));
    edit("match", {{"effector", limb}, {"time", t}, {"to", "ik"}});
    CHECK(refusal([&] { edit("match", {{"effector", limb}, {"time", t}, {"to", "fk"}, {"layer", "Arms"}}); }).contains("no layer holds the pose"));
    d->history().undo();
    edit("layer", {{"name", "Arms"}, {"weight", 1}});
    const auto fk = points(t);
    edit("match", {{"effector", limb}, {"time", t}, {"to", "ik"}});
    CHECK(apart(fk, points(t)) < 1e-4f && std::abs(p.handle(limb)->weight - 1) < 1e-6f);
    edit("match", {{"effector", limb}, {"time", t}, {"to", "fk"}});
    CHECK(apart(fk, points(t)) < 1e-4f);
    const auto before = d->state();
    CHECK(refusal([&] { d->edit("Two", {}, {operation("header", {{"name", "X"}}), operation("key", {{"joint", "no_such"}, {"time", 0}})}); }).contains("ops[1] (key)"));
    CHECK(d->state() == before);
    CHECK(d->save_as(project / "Animations/Authored.omanim", &error) == SaveResult::saved);
    const auto again = open(d->path());
    CHECK(again->state()->layers.size() == 3 && again->state()->effector(limb)->keys.size() == before->effector(limb)->keys.size() && again->bytes() == *read_file(d->path()));
    const auto& joints = d->model().joints();
    const int top = static_cast<int>(std::ranges::find(joints, -1, &CharacterDocument::Joint::parent) - joints.begin());
    CHECK(!d->has_limb(top) && refusal([&] { d->add_limb(top); }).contains("two joints"));
    CHECK(refusal([&] { d->add_layer("Arms", false); }).contains("Arms"));

    // Time.
    p.playing = true;
    p.seek(0);
    const float length = d->state()->duration, frame = 1 / d->state()->fps;
    p.advance(length + 0.01f);
    CHECK(std::abs(p.time() - 0.01f) < 1e-5f);
    p.step(1);
    CHECK(!p.playing && std::abs(p.time() - frame) < 1e-5f);
    p.step(-5);
    CHECK(p.time() == 0);
    p.seek(length * 3);
    CHECK(p.time() == length);

    // Rows, and the operations for what is chosen in them.
    using Row = KeyRow::Kind;
    AnimationDocument f({project / "Animations/finished.omanim", {}, {}}, {}, project, known);
    const auto s = f.state();
    const auto rows = key_rows(*s, 1);
    CHECK(rows.size() == 6 && rows[0].kind == Row::notifies && rows[0].times.size() == 2 && rows[1].times.size() == 2 && rows[2].target == "IK wrist_l");
    CHECK(rows[4].kind == Row::weight && rows[5].kind == Row::joint && rows[5].joint == f.model().joint_index("shoulder_l") && !rows[0].can_move() && rows[5].can_move());
    CHECK(key_rows(*s, 0)[4].kind == Row::joint && key_rows(*s, 99).size() == 4);
    CHECK(remove_keys(*s, 0, {}).empty() && remove_keys(*s, 0, chosen(Row::notifies, "", {0.1f})).empty() && move_keys(*s, 0, chosen(Row::joint, "x", {1}), 0).empty());
    CHECK(remove_keys(*s, 0, chosen(Row::effector, "IK wrist_l", {0.5f, 0.9f})).size() == 2 && ease_keys(*s, 0, chosen(Row::effector, "IK wrist_l", {0.5f}), "STEP").empty());
    // A moved key of a limb keeps its pole and its weight.
    const float times[] = {0.9f, 1.2f};
    f.edit("Move", {}, move_keys(*s, 0, chosen(Row::effector, "IK wrist_l", {times[0], times[1]}), 0.1f));
    const auto& moved = f.state()->effector("IK wrist_l")->keys;
    CHECK(moved.size() == 3 && std::abs(moved[1].time - 1) < 1e-6f && moved[1].pole && (*moved[1].pole)[0] == 0.6f && moved[2].weight == 0);
    f.edit("Remove", {}, remove_track(*f.state(), 0, chosen(Row::joint, key_rows(*f.state(), 0)[4].target, {})));
    CHECK(key_rows(*f.state(), 0).size() == key_rows(*s, 0).size() - 1 && remove_track(*s, 1, chosen(Row::weight, "", {})).empty());
    CHECK(value_at({}, 1) == 0 && value_at({{1, 2}, {3, 6}}, 0) == 2 && value_at({{1, 2}, {3, 6}}, 2) == 4 && value_at({{1, 2}, {3, 6}}, 9) == 6);
}

// A matrix of the Java side, for the model as it is in its file: there a block is drawn as a mesh in the middle of its cube, as large as that.
HeldItem::Matrix fitted(const std::string& item, const Value& recorded) {
    HeldItem::Matrix m{};
    for (std::size_t i = 0; i < 16; ++i) m[i] = static_cast<float>(recorded.at_pointer("/" + std::to_string(i)).as_number(1e9));
    const bool door = item.ends_with("SB_Oak_Door"), slab = item.ends_with("SB_Oak_Slab");  // 1 x 2 x 0.1 from a corner; the lower half
    const float scale = door ? 0.5f : 1;
    const std::array<float, 3> by = door ? std::array{-0.25f, -0.5f, -0.025f} : slab ? std::array{0.f, 0.25f, 0.f} : std::array<float, 3>{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) m[12 + r] += m[c * 4 + r] * by[c];
        for (std::size_t c = 0; c < 3; ++c) m[c * 4 + r] *= scale;
    }
    return m;
}

bool same_place(const HeldItem::Matrix& a, const HeldItem::Matrix& b) {
    return std::ranges::equal(a, b, [](float x, float y) { return std::abs(x - y) < 1e-4f; });
}

// The items in SB_Player's hands, in a clip and from its eyes: HeldItemStepsFixtureTest (openmason-tool) recorded where the Java editor has them.
void held_by_player(Editor& e, const fs::path& project) {
    std::string error;
    put(project / "Clips/strike.omanim", *open_archive(kGame / "sbe/Mobs/SB_Player.sbe", &error)->read("states/strike/clip.omanim"));
    CharacterDocument c(project / "Models/player.omo", project, e.known);
    c.auto_map();
    for (const char* socket : {"grip_r", "grip_l", "eyes"}) {
        c.edit("Place", {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), socket); });
    }
    CHECK(c.save_as(project / "Characters/holds.omchar", &error) == SaveResult::saved);
    const AnimationDocument strike({project / "Clips/strike.omanim", {}, {}}, project / "Characters/holds.omchar", project, e.known);
    AnimationPlayer player(strike);
    HeldItems items(e.known, e.targets);
    const Value recorded = *parse_json(*read_file(kFixtures / "held_items/places.json"));
    std::size_t compared = 0;
    for (const Value& at : *recorded.array()) {
        const Array& view = *at["view"].array();
        const auto number = [&](std::size_t i) { return static_cast<float>(view[i].as_number(0)); };
        player.seek(number(0));
        player.pose();
        const float* skin = player.skin();
        EyesView eyes;
        if (view.size() > 1) {
            eyes.yaw = number(1), eyes.pitch = number(2), eyes.fov = number(3);
            CHECK(eyes.look(strike.model(), skin, player.world(), [&](const float* base, auto& s, auto& w) { return player.pose_again(base, s, w); }, 1.5f));
            skin = eyes.skin();
        }
        for (const auto& [id, matrix] : *at["items"].object()) {
            const auto item = items.find(id, &error);
            const auto held = item ? held_at(*item, strike.model(), skin, &error) : std::nullopt;
            if (held && same_place(*held, fitted(id, matrix))) ++compared;
            else std::fprintf(stderr, "%s is elsewhere, view %zu: %s\n", id.c_str(), view.size(), error.c_str()), ++failures;
        }
    }
    CHECK(compared == 4 * items.list().size());
}

// What a game's plugin says can be held, on the hand of a character.
void held_items(Editor& e, const fs::path& project) {
    const fs::path game = kFixtures / "held_items";  // some of the game's own files
    put(project.parent_path() / "settings/stonebreak.properties", write_properties({{"resources", to_utf8(fs::absolute(game))}}, ""));
    HeldItems items(e.known, e.targets);
    // What the Java side says of each: its name, its socket, and where it is on that.
    const Value java = *parse_json(*read_file(game / "java.json"));
    CHECK(items.any() && items.list().size() == java.object()->size());
    CHECK(std::ranges::is_sorted(items.list(), {}, [](const auto& l) { return std::pair(l.group == "Stonebreak blocks", lower(l.label)); }));
    CHECK(items.list().front().group == "Stonebreak items" && items.list().back().group == "Stonebreak blocks");
    for (const HeldItems::Listed& l : items.list()) {
        const auto item = items.find(l.id, nullptr);
        CHECK(item && java[l.id]["label"].as_string() == l.label && java[l.id]["socket"].as_string() == item->socket);
        CHECK(item && same_place(item->offset, fitted(l.id, java[l.id]["offset"])));
    }
    std::string problem;
    const auto staff = items.find("stonebreak.held:SB_Staff", &problem), sword = items.find("stonebreak.held:SB_Sword", &problem);
    CHECK(staff && sword && problem.empty() && staff->socket == "grip_r" && sword->socket == "grip_r" && !sword->model.positions.empty());
    CHECK(items.find("stonebreak.held:SB_Staff", nullptr) == staff && !items.find("stonebreak.held:SB_Nothing", &problem) && problem.contains("SB_Nothing"));
    if (!sword) return;
    // The game: grip . (45 degrees about Z, 1 / 0.32 as large, 0.3 lower). In the grip's own scale the middle of a sprite is on its origin.
    const Value grips = *parse_json(*read_file(game / "held/held_grips.json"));
    const auto kind = [&](const char* name, int i) { return static_cast<float>(grips.at_pointer("/kinds/" + std::string(name) + "/position/" + std::to_string(i)).as_number(9)); };
    const auto middle = [](const HeldItem& i) {
        std::array<float, 3> out{};
        for (std::size_t r = 0; r < 3; ++r) out[r] = i.offset[4 + r] * 0.3f + i.offset[12 + r];
        return out;
    };
    const auto is_at = [&](const HeldItem& i, const char* name) {
        const auto m = middle(i);
        return std::abs(m[0] - kind(name, 0)) < 1e-4f && std::abs(m[1] - kind(name, 1)) < 1e-4f && std::abs(m[2] - kind(name, 2)) < 1e-4f;
    };
    CHECK(is_at(*sword, "tool") && is_at(*items.find("stonebreak.held:SB_Stone_Pickaxe", nullptr), "two_handed") && is_at(*items.find("stonebreak.held:SB_Banana", nullptr), "item"));
    CHECK(!is_at(*staff, "tool"));

    CharacterDocument c(project / "Characters/goblin.omchar", project, e.known);
    const auto rest = c.state();
    CHECK(!held_at(*sword, c, cc_overlay_skin(rest->overlay.get()), &problem) && problem.contains("grip_r"));
    c.edit("Place", {}, [&](cc_char* d) { return cc_char_place_standard_socket(d, c.rig(), "grip_r"); });
    const auto now = c.state();
    const auto held = held_at(*sword, c, cc_overlay_skin(now->overlay.get()), &problem);
    const cc_overlay_socket& hand = cc_overlay_sockets(now->overlay.get())[0];
    CHECK(held && problem.empty());
    if (held) {
        for (std::size_t r = 0; r < 3; ++r) {
            float is = hand.matrix[12 + r];
            for (std::size_t k = 0; k < 3; ++k) is += hand.matrix[k * 4 + r] * sword->offset[12 + k];
            CHECK(std::abs((*held)[12 + r] - is) < 1e-4f);
        }
    }
    CHECK(!held_at(*sword, c, nullptr, &problem) && !problem.empty());
}

// A target that is dragged stays under the mouse, and as far from the camera.
void point_drag() {
    Camera c;
    c.set(4, 20, 30, 45);
    const Eye eye{c.view(), c.projection(2), 800, 400};
    const std::vector<DragPoint> all{{"a", {0.2f, 0.1f, 0}}, {"b", {-0.5f, 0.4f, 0.3f}}};
    const auto at = *on_picture(eye, all[1].at);
    PointDrag d;
    CHECK(!d.press(eye, at[0] + 30, at[1], all) && !d.held() && !d.drag(eye, 1, 1));
    CHECK(d.press(eye, at[0] + 3, at[1] - 3, all) && d.held()->id == "b");
    const auto to = d.drag(eye, 300, 120);
    CHECK(to.has_value());
    const auto depth = [&](const Vec3& p) { return eye.view[2] * p[0] + eye.view[6] * p[1] + eye.view[10] * p[2]; };
    const auto now = *on_picture(eye, *to);
    CHECK(std::abs(now[0] - 300) < 0.05f && std::abs(now[1] - 120) < 0.05f && std::abs(depth(*to) - depth(all[1].at)) < 1e-4f);
    d.release();
    CHECK(!d.held() && !on_picture(eye, {eye.view[2] * 50, eye.view[6] * 50, eye.view[10] * 50}));
}

// A clip that addresses roles, in a container with a character and in one without (#198).
void role_clips(const fs::path& project, const Contributions& known) {
    std::string error;
    const CharacterDocument goblin(project / "Characters/goblin.omchar", project, known);
    const Handle<cm_clip, cm_clip_destroy> joints(cm_clip_create());
    const cm_header header{30, 1, 1, 0, 0, 0, 0};
    CHECK(cm_clip_header_set(joints.get(), &header) == CM_OK);
    cr_key keys[2]{};
    keys[1].time = 1;
    for (cr_key& k : keys) std::ranges::fill(k.scale, 1.f);
    for (const char* role : {"head", "upper_arm_l", "upper_leg_r"}) {
        const std::string* const joint = goblin.state()->joint_of(role);
        CHECK(joint);
        keys[1].rot_deg[0] += 30;
        if (joint) cm_clip_track_set(joints.get(), joint->c_str(), goblin.label(*joint).c_str(), nullptr, 1, keys, 2);
    }
    const Handle<cm_clip, cm_clip_destroy> roles(cm_clip_to_roles(joints.get(), goblin.definition()));
    CHECK(cm_clip_track_set(roles.get(), nullptr, nullptr, "tail", 0, keys, 2) == 3);
    const auto bytes_of = [](const cm_clip* c) {
        const Handle<cc_bytes, cc_bytes_destroy> b(cm_clip_write(c));
        return std::string(reinterpret_cast<const char*>(cc_bytes_data(b.get())), static_cast<std::size_t>(cc_bytes_size(b.get())));
    };
    const std::string clip = bytes_of(roles.get());

    const auto game = open_archive(kGame / "sbe/Mobs/SB_Goblin.sbe", &error);
    const auto with = [&](const std::optional<std::string>& character) {
        Value manifest = *parse_json(*game->read("manifest.json"));
        std::vector<cenda::omformat::ZipEntry> entries;
        const auto add = [&](const std::string& name, const std::string& data) {
            const auto bytes = std::as_bytes(std::span(data));
            entries.push_back({name, {bytes.begin(), bytes.end()}, false});
        };
        if (character) manifest.set("character", Object{{"file", "character.omchar"}});
        add("manifest.json", write_json(manifest));
        if (character) add("character.omchar", *character);
        for (const std::string& entry : game->list("")) {
            if (entry != "manifest.json") add(entry, entry.ends_with("Walking/clip.omanim") ? clip : *game->read(entry));
        }
        const auto zip = cenda::omformat::write_zip(entries);
        return ModelFile::open("Goblin.sbe", {reinterpret_cast<const char*>(zip.data()), zip.size()}, known);
    };
    const auto pose = [](const ModelAsset& model, const cr_clip* c) {
        std::vector<float> world(static_cast<std::size_t>(model.joint_count()) * 16);
        CHECK(cr_rig_pose(model.rig.get(), c, 0.3f, nullptr, 0, nullptr, 0, nullptr, nullptr, world.data(), nullptr) == CR_OK);
        return world;
    };
    // The same as the clip it was made from, but for the role nobody has.
    const ModelFile whole = with(read_file(project / "Characters/goblin.omchar"));
    const ModelAsset model = whole.model({}, "Walking");
    const ModelClip played = whole.clip("Walking"), was = load_clip(bytes_of(joints.get()), nullptr);
    CHECK(pose(model, played.clip.get()) == pose(model, was.clip.get()) && pose(model, played.clip.get()) != pose(model, nullptr));
    CHECK(played.left_out == std::vector<std::string>{"tail"} && was.left_out.empty() && whole.left_out(was).empty());
    CHECK(whole.left_out(played) == "tracks left out for the roles tail: the character does not map them");
    // Without a character, or with one that is broken, all of them are named, and the model shows.
    const ModelFile none = with(std::nullopt), broken = with("nonsense");
    const ModelClip still = none.clip("Walking");
    CHECK(still.left_out == (std::vector<std::string>{"head", "upper_arm_l", "upper_leg_r", "tail"}) && none.left_out(still).ends_with(": the file has no character"));
    CHECK(broken.model({}, {}).vertex_count() > 0 && broken.left_out(broken.clip("Walking")).contains("character.omchar cannot be read"));
}

void animations() {
    const TempFolder folder;
    Editor e(folder / "settings");
    e.host.load({kFixtures / "plugins"});
    const fs::path project = folder / "Game";
    put_goblin(project, e.known);
    std::string error;
    CharacterDocument player(base_model("SB_Player.sbe", project / "Models/player.omo"), project, e.known);
    player.auto_map();
    CHECK(player.save_as(project / "Characters/player.omchar", &error) == SaveResult::saved);
    animation_steps(project, e.known);
    animation_document(project, e.known);
    role_clips(project, e.known);
    held_items(e, project);
    held_by_player(e, project);
    point_drag();
}

}  // namespace

// One part a process, so that they run side by side: core, plugins, characters, graphs, animations, models [another game's resources].
int main(int argc, char** argv) {
    const std::string_view part = argc > 1 ? argv[1] : "";
    if (part == "core") {
        values();
        settings();
        keys();
        ages();
        projects();
        shared_project();
        sessions();
        documents();
        native_histories();
        assets();
        pictures();
        java_layouts();
        gizmo();
        canvas();
        schemas();
        resources();
    } else if (part == "plugins") {
        plugins();
        broken_plugins();
        asset_contributions();
        agent_contributions();
    } else if (part == "models") {
        models(argc > 2 ? fs::path(argv[2]) : kGame);
    } else if (part == "characters") {
        characters();
    } else if (part == "graphs") {
        graphs();
        first_person();
    } else if (part == "animations") {
        animations();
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
        std::fprintf(stderr, "core, plugins, models, characters, graphs or animations?\n");
        return 2;
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures.load());
    return failures ? 1 : 0;
}
