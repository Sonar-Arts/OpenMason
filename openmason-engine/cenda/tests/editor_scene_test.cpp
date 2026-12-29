// Scenes without their window (apps/editor model/scene_document, view/scene_space; OpenMason #207): the edits, files, picks, drops and
// drags recorded from the Java editor (fixtures/editor/scenes), and what is only here.

#include "model/scene_document.hpp"
#include "view/scene_space.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <format>
#include <fstream>
#include <regex>
#include <sstream>

using namespace mason::editor;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

const fs::path kFixtures = fs::path(MASON_EDITOR_FIXTURES);

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("mason-scenes-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

// As Java prints it: the shortest that is it again, with a point.
std::string number(float v) {
    std::string s = std::format("{}", v);
    if (!s.contains('.') && !s.contains('e')) s += ".0";
    return s;
}

std::string manifest_of(const fs::path& file) {
    const auto archive = read_file(file);
    if (!archive) return "no file";
    for (const auto& e : cenda::omformat::read_zip(std::as_bytes(std::span(*archive)))) {
        if (e.name == "manifest.json") return {reinterpret_cast<const char*>(e.data.data()), e.data.size()};
    }
    return "no manifest";
}

// Ids and times are other ones each run: "#1", "#2" ... and none.
std::string comparable(std::string text) {
    std::map<std::string, std::string> names;
    std::string out;
    const std::regex id(R"re("id" : "([^"]+)")re");
    auto at = text.cbegin();
    for (std::sregex_iterator m(text.begin(), text.end(), id), end; m != end; ++m) {
        const auto name = names.try_emplace((*m)[1].str(), "#" + std::to_string(names.size() + 1)).first->second;
        out.append(at, (*m)[0].first).append("\"id\" : \"" + name + "\"");
        at = (*m)[0].second;
    }
    out.append(at, text.cend());
    return std::regex_replace(out, std::regex(R"re("(createdAt|lastSavedAt)" : "[^"]+")re"), "\"$1\" : \"\"");
}

// The view the Java viewer would have written, set by "camera" and "view".
struct ViewedScene final : SceneDocument {
    using SceneDocument::SceneDocument;
    Camera camera;
    omsc::View view;
    bool first_chosen = false;

    void take_view() {
        if (const auto& c = read_from().camera) set_camera(camera, *c);
        if (const auto& v = read_from().view) view = *v;
    }
    void put_view(omsc::Document& into) const override {
        into.camera = camera_state(camera);
        into.view = view;
        into.view->gizmo = first_chosen;
    }
};

class Replay {
public:
    void run() {
        std::ifstream in(kFixtures / "scenes" / "scenes.steps");
        CHECK(in.good());
        std::string line, step;
        std::vector<std::string> wanted;
        const auto finish = [&] {
            if (step.empty()) return;
            work(step);
            const auto told = state();
            if (told != wanted) {
                std::fprintf(stderr, "after \"%s\" (step %d)\n", step.c_str(), steps_);
                for (std::size_t i = 0; i < std::max(told.size(), wanted.size()); ++i) {
                    const std::string a = i < wanted.size() ? wanted[i] : "", b = i < told.size() ? told[i] : "";
                    if (a != b) std::fprintf(stderr, "  Java: %s\n  here: %s\n", a.c_str(), b.c_str());
                }
                ++failures;
            }
            ++steps_;
        };
        while (std::getline(in, line)) {
            if (line.starts_with("  ")) {
                wanted.push_back(line);
                continue;
            }
            finish();
            wanted.clear();
            step = line.starts_with("#") ? "" : line;
        }
        finish();
        CHECK(steps_ > 80 && saves_.size() >= 5);
    }

private:
    void open(const fs::path& file, const ProjectSession& project) {
        try {
            auto opened = std::make_unique<ViewedScene>(project, shelf_, file);
            // What a file does not say stays, as there.
            opened->camera = scene_->camera;
            opened->view = scene_->view;
            opened->take_view();
            scene_ = std::move(opened);
            chosen_.clear();
        } catch (const std::exception&) {  // the open one stays
        }
    }

    const std::string& at(const std::string& place) const { return scene_->placed()[static_cast<std::size_t>(std::stoi(place))]->id; }
    std::vector<std::string> chosen() const { return chosen_.in_order(scene_->placed()); }
    void forget_gone() {
        for (const std::string& id : std::vector(chosen_.ids())) {
            if (!scene_->instance(id)) chosen_.remove(id);
        }
    }

    void work(const std::string& step) {
        std::vector<std::string> s;
        std::istringstream words(step);
        for (std::string w; std::getline(words, w, ' ');) s.push_back(w);
        const auto f = [&](std::size_t i) { return std::strtof(s[i].c_str(), nullptr); };
        const auto v = [&](std::size_t i) { return Vec3{f(i), f(i + 1), f(i + 2)}; };
        const fs::path root = folder_.path;
        std::string error;
        if (s[0] == "file") {
            CHECK(write_file(root / s[1], *read_file(kFixtures / "meshes" / s[2]), &error));
        } else if (s[0] == "junk") {
            CHECK(write_file(root / s[1], "junk", &error));
        } else if (s[0] == "forget") {
            CHECK(fs::remove(root / s[1]));
        } else if (s[0] == "new") {
            auto fresh = std::make_unique<ViewedScene>(project_, shelf_);
            fresh->camera = scene_->camera;
            fresh->view = scene_->view;
            scene_ = std::move(fresh);
            chosen_.clear();
        } else if (s[0] == "place") {
            chosen_.select(scene_->place(scene_->add_model(root / s[1]), "", v(2)));
        } else if (s[0] == "select") {
            chosen_.select(at(s[1]));
        } else if (s[0] == "toggle") {
            chosen_.toggle(at(s[1]));
        } else if (s[0] == "range") {
            chosen_.select_to(at(s[1]), scene_->placed());
        } else if (s[0] == "all") {
            chosen_.clear();
            for (const SceneInstance* i : scene_->placed()) chosen_.toggle(i->id);
        } else if (s[0] == "nothing") {
            chosen_.clear();
        } else if (s[0] == "duplicate") {
            const auto made = scene_->duplicate(chosen());
            if (!made.empty()) chosen_.clear();
            for (const std::string& id : made) chosen_.toggle(id);
        } else if (s[0] == "delete") {
            for (const std::string& id : scene_->remove(chosen())) chosen_.remove(id);
        } else if (s[0] == "rename") {
            const auto name = step.find(' ', step.find(' ') + 1);
            scene_->rename(at(s[1]), step.substr(name + 1));
        } else if (s[0] == "visible") {
            scene_->show(at(s[1]), s[2] == "true");
        } else if (s[0] == "locked") {
            scene_->lock(at(s[1]), s[2] == "true");
        } else if (s[0] == "transform") {
            scene_->transform(at(s[1]), {v(2), v(5), v(8)});
        } else if (s[0] == "undo" || s[0] == "redo") {
            s[0] == "undo" ? scene_->history().undo() : scene_->history().redo();
            forget_gone();
        } else if (s[0] == "camera") {
            set_camera(scene_->camera, {s[1], f(2), f(3), f(4), f(5), v(6)});
        } else if (s[0] == "view") {
            scene_->view.grid = s[1] == "true";
            scene_->view.axes = s[2] == "true";
            scene_->view.unrendered = s[3] == "true";
            scene_->view.snap = s[4] == "true";
            scene_->view.snap_step = f(5);
        } else if (s[0] == "import") {
            scene_->import_models();
        } else if (s[0] == "open") {
            open(root / s[1], project_);
        } else if (s[0] == "elsewhere") {
            open(root / s[1], closed_);
        } else if (s[0] == "save") {
            scene_->first_chosen = !chosen_.empty();
            if (s.size() > 1) CHECK(scene_->save_as(root / (s[1].ends_with(".omsc") ? s[1] : s[1] + ".omsc"), &error) == SaveResult::saved);
            else CHECK(scene_->save(true, &error) == SaveResult::saved);
            compare();
        } else if (s[0] == "keep") {
            scene_->first_chosen = !chosen_.empty();
            CHECK(scene_->save(true, &error) == SaveResult::saved);
            compare();
        } else if (s[0] == "unlisted") {
            cut_out(root / s[1], s[2]);
        } else {
            CHECK(!"a step this test knows");
        }
        if (!error.empty()) std::fprintf(stderr, "%s: %s\n", step.c_str(), error.c_str());
    }

    static void cut_out(const fs::path& file, const std::string& source_name) {
        const auto archive = read_file(file);
        omsc::Scene s = omsc::read(std::as_bytes(std::span(*archive)));
        const auto m = std::ranges::find(s.document.models, source_name, [](const omsc::ModelRef& r) { return r.source_name.value_or(""); });
        CHECK(m != s.document.models.end() && s.models.erase(m->id) == 1);
        const auto out = omsc::write(s);
        CHECK(write_file(file, {reinterpret_cast<const char*>(out.data()), out.size()}));
    }

    // Java forgets what is placed of a model that has neither a file nor a copy. Here it stays in the file.
    std::string without_missing(const fs::path& file) const {
        const auto archive = read_file(file);
        omsc::Document d = omsc::read(std::as_bytes(std::span(*archive))).document;
        const auto gone = [&](std::string_view model) {
            return std::ranges::any_of(scene_->models(), [&](const SceneModel& m) { return m.id == model && !m.asset; });
        };
        CHECK(std::ranges::count_if(d.instances, [&](const omsc::Instance& i) { return gone(i.model); }) == static_cast<std::ptrdiff_t>(scene_->missing().size()));
        std::erase_if(d.instances, [&](const omsc::Instance& i) { return gone(i.model); });
        std::erase_if(d.models, [&](const omsc::ModelRef& m) { return gone(m.id); });
        return omsc::write_manifest(d);
    }

    void compare() {
        const fs::path file = scene_->path();
        std::string name = lower(to_utf8(file.stem()));
        std::ranges::replace(name, ' ', '-');
        name += "-" + std::to_string(++saves_[to_utf8(file)]) + ".json";
        const auto wanted = read_file(kFixtures / "scenes" / name);
        CHECK(wanted);
        std::string wanted_text = wanted.value_or("");
        std::erase(wanted_text, '\r');  // a checkout on Windows
        const std::string told = comparable(scene_->missing().empty() ? manifest_of(file) : without_missing(file));
        if (told == wanted_text) return;
        std::fprintf(stderr, "%s differs\n--- here ---\n%s\n", name.c_str(), told.c_str());
        ++failures;
    }

    std::vector<std::string> state() const {
        std::vector<std::string> out;
        out.push_back("  " + scene_->name() + "; undo: " + scene_->history().undo_label() + "; redo: " + scene_->history().redo_label());
        for (const SceneInstance* i : scene_->placed()) {
            std::string line = std::string("  ") + (i->id == chosen_.first() ? ">" : chosen_.has(i->id) ? "+" : "-") + (i->visible ? " O" : " -") + (i->locked ? " L " : " _ ") + i->name +
                               " | " + name_of(scene_->model_of(*i)->from) + " |";
            for (const auto* part : {&i->placed.position, &i->placed.rotation, &i->placed.scale}) {
                for (const float c : *part) line += " " + number(c);
            }
            out.push_back(std::move(line));
        }
        for (const SceneInstance* i : scene_->missing()) out.push_back("  ? " + i->name);
        return out;
    }

    TempFolder folder_;
    ProjectSession project_ = [this] {
        ProjectSession p;
        std::string error;
        CHECK(p.save_as(folder_.path / "Test.omp", "Test", &error));
        return p;
    }();
    ProjectSession closed_;
    std::shared_ptr<ModelShelf> shelf_ = std::make_shared<ModelShelf>();
    std::unique_ptr<ViewedScene> scene_ = std::make_unique<ViewedScene>(project_, shelf_);
    SceneSelection chosen_;
    std::map<std::string, int> saves_;
    int steps_ = 0;
};

// ---- Picks, drops, drags ---------------------------------------------------------------------------------------------------------------

bool near(float a, float b, float share = 1e-4f) { return std::abs(a - b) <= share * std::max({1.f, std::abs(a), std::abs(b)}); }
bool near(const Vec3& a, const Vec3& b, float share = 1e-4f) { return near(a[0], b[0], share) && near(a[1], b[1], share) && near(a[2], b[2], share); }

void geometry() {
    std::ifstream in(kFixtures / "scenes" / "geometry.txt");
    CHECK(in.good());
    std::vector<PlacedBox> all, shown, free;
    std::vector<int> free_at;
    std::vector<Transform> starts;
    std::vector<bool> stays;
    Eye eye;
    std::size_t follower = 0;
    Transform from, to;
    int picks = 0, hits = 0, drops = 0, follows = 0;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string what;
        s >> what;
        const auto vec = [&] {
            Vec3 v{};
            s >> v[0] >> v[1] >> v[2];
            return v;
        };
        const auto pose = [&] {
            Transform t;
            t.position = vec(), t.rotation = vec(), t.scale = vec();
            return t;
        };
        if (what == "scene") {
            all.clear(), shown.clear(), free.clear(), free_at.clear(), starts.clear(), stays.clear();
        } else if (what == "instance") {
            int visible = 0, locked = 0;
            s >> visible >> locked;
            PlacedBox p;
            p.box.low = vec(), p.box.high = vec(), p.placed = pose();
            if (visible) shown.push_back(p);
            if (visible && !locked) free.push_back(p), free_at.push_back(static_cast<int>(all.size()));
            all.push_back(p);
            starts.push_back(p.placed);
            stays.push_back(locked);
        } else if (what == "camera") {
            float distance = 0, pitch = 0, yaw = 0, fov = 0;
            s >> eye.width >> eye.height >> distance >> pitch >> yaw >> fov;
            Camera c;
            c.set(distance, pitch, yaw, fov);
            c.set_target(vec());
            eye.view = c.view();
            eye.projection = c.projection(eye.width / eye.height);
        } else if (what == "pick") {
            float x = 0, y = 0, distance = 0;
            int which = -1;
            s >> x >> y >> which >> distance;
            const BoxHit hit = hit_box(ray_at(eye, x, y), free);
            CHECK((hit.which < 0 ? -1 : free_at[static_cast<std::size_t>(hit.which)]) == which);
            CHECK(which < 0 || near(hit.distance, distance));
            ++picks;
            hits += which >= 0;
        } else if (what == "drop") {
            float x = 0, y = 0;
            s >> x >> y;
            CHECK(near(drop_point(eye, x, y), vec(), 1e-3f));
            ++drops;
        } else if (what == "bounds") {
            const Box b = around(shown);
            if (!shown.empty()) CHECK(near(b.low, vec()) && near(b.high, vec()));
        } else if (what == "drag") {
            from = starts[0];
            to = starts[0] = pose();
            follower = 1;
        } else if (what == "follows") {
            const Transform wanted = pose(), got = stays[follower] ? starts[follower] : following(starts[follower], from, to);
            CHECK(got == wanted);  // to the last bit
            starts[follower++] = wanted;
            ++follows;
        } else {
            CHECK(!"a line this test knows");
        }
    }
    CHECK(picks == 1000 && hits > 100 && drops == 200 && follows > 300);

    CHECK(snapped_on_ground({1.13f, 0.3f, -0.62f}, 0.25f) == (Vec3{1.25f, 0.3f, -0.5f}));
    CHECK(snapped_on_ground({1.13f, 0.3f, -0.62f}, 0) == (Vec3{1.13f, 0.3f, -0.62f}));
}

// ---- What the Java editor did not do, or not so --------------------------------------------------------------------------------------------

void models_and_files() {
    const TempFolder folder;
    std::string error;
    ProjectSession project;
    CHECK(project.save_as(folder.path / "Test.omp", "Test", &error));
    const auto omo = [&](const char* to, const char* from) { CHECK(write_file(folder.path / to, *read_file(kFixtures / "meshes" / from))); };
    omo("Well.omo", "start.omo");
    omo("Copy.omo", "start.omo");
    const auto shelf = std::make_shared<ModelShelf>();
    SceneDocument scene(project, shelf);
    CHECK(!scene.unsaved() && scene.title() == "Untitled Scene");
    for (int i = 0; i < 20; ++i) scene.place(scene.add_model(folder.path / (i % 2 ? "Well.omo" : "Copy.omo")), "", {static_cast<float>(i), 0, 0});
    CHECK(shelf->size() == 1 && scene.models().front().asset == scene.models().back().asset);  // one model on the graphics card for all

    // Undone back to what was saved is not unsaved.
    CHECK(scene.save(false, &error) == SaveResult::saved && scene.path() == folder.path / "Scenes" / "Untitled Scene.omsc" && !scene.unsaved());
    const std::string id = scene.instances()[3].id;
    scene.rename(id, "Third");
    CHECK(scene.unsaved());
    scene.history().undo();
    CHECK(!scene.unsaved());

    // A drag is one step however long it takes, and none when it ends where it began.
    const Transform was = transform_of(scene.instance(id)->placed);
    const auto steps = [&] { return static_cast<const StepHistory&>(scene.history()).done(); };
    const std::size_t before = steps();
    scene.begin();
    for (int i = 0; i < 10; ++i) scene.move(id, {{static_cast<float>(i), 1, 2}, {}, {1, 1, 1}});
    scene.end("Move Instance");
    CHECK(steps() == before + 1 && scene.instance(id)->placed.position[0] == 9);
    scene.history().undo();
    CHECK(transform_of(scene.instance(id)->placed) == was);
    scene.begin();
    scene.move(id, {});
    scene.move(id, was);
    scene.end("Move Instance");
    CHECK(steps() == before && scene.history().can_redo());

    // A model that is saved shows wherever it is placed, and in no scene that does not have it.
    omo("Well.omo", "topology-8.omo");
    const auto old = scene.models()[1].asset;
    CHECK(scene.reload(folder.path / "Well.omo") && scene.models()[1].asset != old && scene.models()[1].asset == scene.models()[19].asset && scene.models()[0].asset == old);
    CHECK(!scene.reload(folder.path / "Other.omo"));
    CHECK(write_file(folder.path / "Well.omo", "junk"));
    CHECK(!scene.reload(folder.path / "Well.omo", &error) && !error.empty() && scene.models()[1].asset);  // the last good one stays

    // Neither a file nor a copy: listed, kept through a save, and there again with the file.
    const fs::path file = folder.path / "Scenes" / "Lost.omsc";
    {
        omo("Lamp.omo", "shapes-8.omo");
        SceneDocument lost(project, shelf);
        lost.place(lost.add_model(folder.path / "Lamp.omo"), "", {1, 2, 3});
        lost.place(lost.add_model(folder.path / "Copy.omo"), "", {});
        CHECK(lost.save_as(file, &error) == SaveResult::saved);
        fs::remove(folder.path / "Lamp.omo");
        const auto whole = read_file(file);
        omsc::Scene s = omsc::read(std::as_bytes(std::span(*whole)));
        s.models.erase(s.document.models.front().id);
        const auto cut = omsc::write(s);
        CHECK(write_file(file, {reinterpret_cast<const char*>(cut.data()), cut.size()}));
    }
    for (int round = 0; round < 2; ++round) {
        SceneDocument lost(project, shelf, file);
        CHECK(lost.missing().size() == 1 && lost.placed().size() == 1 && lost.missing()[0]->name == "Lamp" && lost.warnings().size() == 1 && lost.wanting_import() == 1);
        CHECK(lost.import_models() == 0);
        lost.show(lost.placed()[0]->id, round == 0);
        lost.rename(lost.placed()[0]->id, "Round " + std::to_string(round));
        CHECK(lost.save(false, &error) == SaveResult::saved);
    }
    SceneDocument lost(project, shelf, file);
    omo("Lamp.omo", "shapes-8.omo");
    CHECK(lost.reload(folder.path / "Lamp.omo") && lost.missing().empty() && lost.placed().back()->name == "Lamp" && lost.placed().back()->placed.position == (std::array<float, 3>{1, 2, 3}));

    // Without a project somebody has to say where; and a file somebody else wrote is not lost.
    const ProjectSession closed;
    SceneDocument alone(closed, shelf);
    CHECK(alone.save(false, &error) == SaveResult::nowhere && alone.import_models() == 0);
    CHECK(write_file(scene.path(), "somebody else's"));
    scene.rename(id, "Fourth");
    CHECK(scene.save(false, &error) == SaveResult::changed && scene.unsaved());
}

// A scene from the Java editor, as it is in somebody's project, is written back with the same content.
void unchanged(const fs::path& file) {
    const auto archive = read_file(file);
    CHECK(archive);
    if (!archive) return;
    const omsc::Scene s = omsc::read(std::as_bytes(std::span(*archive)));
    CHECK(omsc::write_manifest(s.document) == manifest_of(file));
    const auto again = omsc::write(s);
    const omsc::Scene back = omsc::read(again);
    CHECK(omsc::write_manifest(back.document) == manifest_of(file) && back.models == s.models && s.warnings.empty());
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) unchanged(from_utf8(argv[i]));  // files of one's own
    if (argc == 1) {
        Replay().run();
        geometry();
        models_and_files();
        for (const auto& e : fs::directory_iterator(kFixtures / "scenes")) {
            if (e.path().extension() == ".omsc") unchanged(e.path());
        }
    }
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    return failures ? 1 : 0;
}
