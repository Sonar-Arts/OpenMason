// Textures without their window (apps/editor paint/; OpenMason #208): strokes, transforms, layers, filters and files recorded from the Java
// editor (fixtures/editor/textures, by TextureStepsFixtureTest), and what is only here.

#include "paint/painter.hpp"
#include "paint/palette.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

using namespace mason::editor;
using namespace mason::editor::paint;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

const fs::path kFixtures = fs::path(MASON_EDITOR_FIXTURES) / "textures";

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("mason-textures-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line);
    return {std::istream_iterator<std::string>(in), {}};
}

int integer(const std::string& s) { return std::atoi(s.c_str()); }
float real(const std::string& s) { return std::strtof(s.c_str(), nullptr); }

Color color_of(const std::string& rrggbbaa) { return std::byteswap(static_cast<Color>(std::stoul(rrggbbaa, nullptr, 16))); }

std::string hex_of(Color c) { return to_hex(c); }

// FNV-1a, as the recorder has it.
class Digest {
public:
    void byte(int v) { hash_ = (hash_ ^ static_cast<std::uint8_t>(v)) * 0x100000001b3ULL; }
    void word(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) byte(static_cast<int>(v >> (8 * i) & 0xFF));
    }
    void number(int v) { word(static_cast<std::uint32_t>(v)); }
    void pixels(const Pixels& p) {
        for (const Color c : p.all()) word(c);
    }
    std::string text() const {
        char out[17];
        std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(hash_));
        return out;
    }

private:
    std::uint64_t hash_ = 0xcbf29ce484222325ULL;
};

class Replay {
public:
    explicit Replay(const std::string& name) : name_(name) {}

    int run() {
        std::ifstream in(kFixtures / name_);
        CHECK(in.good());
        std::string line, step;
        int steps = 0;
        while (std::getline(in, line)) {
            if (line.empty() || line.starts_with('#')) continue;
            if (!line.starts_with("= ")) {
                step = line;
                continue;
            }
            work(step);
            ++steps;
            if (const std::string told = state(step.starts_with('~')); told != line.substr(2)) {
                std::fprintf(stderr, "%s: after \"%s\" (step %d) it is not as in Java\n", name_.c_str(), step.c_str(), steps);
                ++failures;
                return steps;  // what follows would only say so again
            }
        }
        return steps;
    }

private:
    TextureDocument& doc() { return *doc_; }
    LayerStack& layers() { return doc().layers_for_scripts(); }

    void open(std::shared_ptr<TextureDocument> next) {
        painter_.settle();
        painter_.show(nullptr);
        panned_ = {};
        doc_ = std::move(next);
        painter_.show(doc_.get());
    }

    std::string state(bool held) {
        Digest d;
        const LayerStack& all = doc().layers();
        d.number(all.width()), d.number(all.height()), d.number(all.size()), d.number(all.active_index());
        for (const Layer& l : all.all()) {
            for (const char c : l.name) d.byte(c);
            d.byte(0), d.byte(l.visible), d.word(std::bit_cast<std::uint32_t>(l.opacity));
            d.pixels(*l.pixels);
        }
        d.pixels(held ? *painter_.shown() : *all.composite());
        if (const SelectionPtr s = doc().selection(); s && !s->empty()) {
            const Box& b = s->bounds();
            d.byte(1), d.byte(s->kind() == Selection::Kind::rectangle ? 0 : 1);
            d.number(b.x), d.number(b.y), d.number(b.w), d.number(b.h);
            for (int y = b.y; y < b.y + b.h; ++y) {
                for (int x = b.x; x < b.x + b.w; ++x) d.byte(s->contains(x, y));
            }
        } else {
            d.byte(0);
        }
        d.byte(doc().history().can_undo()), d.byte(doc().history().can_redo());
        return d.text();
    }

    void drag(int button, const std::string& mods, Grip grip, std::span<const std::string> points) {
        mouse_.shift = mods.contains('s'), mouse_.ctrl = mods.contains('c'), mouse_.alt = mods.contains('a');
        (button == 0 ? mouse_.left : mouse_.right) = true;
        for (const std::string& p : points) {
            at_ = {integer(p), integer(p.substr(p.find(',') + 1))};
            if (&p == points.data()) painter_.moving().hovered = grip;
            frame();
        }
    }

    // The recorder's mouse is on the screen, where the grabber moves the canvas away under it.
    void frame() {
        const bool pans = mouse_.left && painter_.tool().id() == ToolId::grabber && painter_.get<Grabber>(ToolId::grabber).held();
        if (pans && mouse_.panning) panned_ = {panned_.x + at_.x - last_.x, panned_.y + at_.y - last_.y};
        mouse_.panning = pans;
        last_ = at_;
        mouse_.at = {at_.x - panned_.x, at_.y - panned_.y};
        painter_.mouse(mouse_);
    }

    void up() {
        mouse_.left = mouse_.right = false;
        frame();
    }

    void work(const std::string& line) {
        const bool stay = line.starts_with('~');
        const std::vector<std::string> w = words(stay ? line.substr(1) : line);
        const std::string& what = w[0];
        const auto rest = [&](std::size_t n) {  // of the line, after n words
            std::size_t at = stay ? 1 : 0;
            for (; n > 0; --n) at = line.find(' ', at) + 1;
            return line.substr(at);
        };
        const std::span all(w);
        if (what == "new") return open(std::make_shared<TextureDocument>("Untitled-1", integer(w[1]), integer(w[2])));
        if (what == "open" || what == "importpng") {
            try {
                open(what == "open" ? std::make_shared<TextureDocument>(kFixtures / w[1]) : TextureDocument::of_picture(kFixtures / w[1], integer(w[2]), integer(w[3])));
            } catch (const std::runtime_error&) {
                CHECK(w[1].starts_with("broken"));
            }
            return;
        }
        if (what == "face") {
            const int width = integer(w[1]), height = integer(w[2]);
            const std::array uv{real(w[3]), real(w[4]), real(w[5]), real(w[6])};
            std::vector<float> xs, ys;
            for (std::size_t i = 8; i + 1 < w.size(); i += 2) xs.push_back(real(w[i])), ys.push_back(real(w[i + 1]));
            const MaskPtr mask = xs.empty() ? nullptr : PolygonMask::of_region(width, height, uv, xs, ys);
            return open(TextureDocument::of_face(Pixels(width, height, 0xFFCCCCCC), 0, 1, uv, mask));
        }
        if (what == "color") painter_.color = color_of(w[1]);
        else if (what == "tool") {
            const std::string name = rest(1);
            const auto it = std::ranges::find_if(painter_.tools(), [&](const auto& t) { return t->name() == name; });
            CHECK(it != painter_.tools().end());
            painter_.take((*it)->id());
        } else if (what == "brush") {
            if (int* const size = painter_.tool().brush()) *size = std::clamp(integer(w[1]), 1, kMostBrush);
        } else if (what == "shape") {
            painter_.shapes().shape = static_cast<Shapes::Shape>(std::ranges::find(Shapes::kNames, w[1]) - Shapes::kNames.begin());
        } else if (what == "option") {
            (w[1] == "fill" ? painter_.fill_shapes : painter_.move_options.skip_transparent) = w[2] == "1";
        } else if (what == "symmetry") {
            const std::map<std::string, Mirror> modes{{"NONE", Mirror::none}, {"HORIZONTAL", Mirror::horizontal}, {"VERTICAL", Mirror::vertical}, {"QUADRANT", Mirror::quadrant}};
            painter_.symmetry.mode = modes.at(w[1]);
            painter_.symmetry.offset_x = integer(w[2]), painter_.symmetry.offset_y = integer(w[3]);
        } else if (what == "symtool") {
            painter_.symmetry.tools[w[1]] = w[2] == "1";
        } else if (what == "stroke") {
            drag(integer(w[1]), w[2], Grip::none, all.subspan(3));
            if (!stay) up();
        } else if (what == "handle") {
            const std::map<std::string, Grip> grips{{"SCALE_NORTH_WEST", Grip::north_west}, {"SCALE_NORTH_EAST", Grip::north_east}, {"SCALE_SOUTH_EAST", Grip::south_east},
                                                    {"SCALE_SOUTH_WEST", Grip::south_west}, {"SCALE_NORTH", Grip::north},           {"SCALE_EAST", Grip::east},
                                                    {"SCALE_SOUTH", Grip::south},           {"SCALE_WEST", Grip::west},             {"PIVOT_CENTER", Grip::pivot}};
            drag(0, w[2], grips.at(w[1]), all.subspan(3));
            if (!stay) up();
        } else if (what == "rotate") {
            const std::string start = "0,0";
            drag(0, w[1], Grip::rotate, {&start, 1});
            for (const std::string& dx : all.subspan(2)) {
                painter_.moving().turn(real(dx));
                frame();
            }
            if (!stay) up();
        } else if (what == "up") up();
        else if (what == "confirm") painter_.confirm();
        else if (what == "cancel") painter_.cancel();
        else if (what == "deselect") painter_.deselect();
        else if (what == "settle") painter_.settle();
        else if (what == "copy") painter_.copy();
        else if (what == "cut") painter_.cut();
        else if (what == "paste") painter_.paste();
        else if (what == "delete") painter_.erase_selected();
        else if (what == "undo") doc().history().undo();
        else if (what == "redo") doc().history().redo();
        else if (what == "layer") layer(w, rest(w[1] == "name" ? 3 : 2));
        else if (what == "noise") {
            NoiseSettings s;
            s.kind = static_cast<NoiseSettings::Kind>(std::ranges::find(NoiseSettings::kNames, w[1]) - NoiseSettings::kNames.begin());
            s.strength = real(w[2]), s.gradient = w[3] == "1", s.scale = real(w[4]), s.blur = real(w[5]), s.octaves = integer(w[6]);
            s.spread = real(w[7]), s.softness = real(w[8]), s.seed = std::stoll(w[9]);
            NoisePreview preview;
            preview.start(doc_, s);
            preview.accept();
        } else if (what == "facepng") {
            doc().paint_face(picture(w[1]));
        } else if (what == "droppng") {
            // Not the document's: there it is a step to undo, which Java had not.
            Box at;
            for (const std::string& file : all.subspan(1)) {
                if (file.starts_with("broken")) return;
                TextureDocument other("", doc().width(), doc().height());
                const std::string name = file.substr(0, file.rfind('.'));
                at = other.add_picture(name, picture(file));
                layers().insert(layers().size(), other.layers().active());
            }
            painter_.lift_imported(at);
        } else if (what == "omtflat" || what == "omtlayers") {
            const TextureDocument other(kFixtures / w[1]);
            TextureDocument scratch("", doc().width(), doc().height());
            try {
                scratch.add_layers(w[1].substr(0, w[1].rfind('.')), other.layers(), what == "omtflat");
            } catch (const std::runtime_error&) {
                return;
            }
            for (int i = 1; i < scratch.layers().size(); ++i) layers().insert(layers().size(), scratch.layers().at(i));
        } else if (what == "op") op(w);
        else if (what == "save") save(w[1]);
        else if (what == "png") CHECK(picture(w[1]).all() == read_picture(write_png(*doc().layers().composite())).all());
        else {
            std::fprintf(stderr, "%s: nobody knows \"%s\"\n", name_.c_str(), line.c_str());
            ++failures;
        }
    }

    Pixels picture(const std::string& file) { return read_picture(*read_file(kFixtures / file)); }

    void layer(const std::vector<std::string>& w, const std::string& name) {
        const int i = w.size() > 2 ? integer(w[2]) : 0;
        if (w[1] == "add") doc().add_layer(name);
        else if (w[1] == "duplicate") doc().duplicate_layer(i);
        else if (w[1] == "remove") doc().remove_layer(i);
        else if (w[1] == "move") doc().move_layer(i, integer(w[3]));
        else if (w[1] == "merge") layers().merge_down(i);
        else if (w[1] == "visible") doc().show_layer(i, w[3] == "1");
        else if (w[1] == "opacity") doc().set_opacity(i, real(w[3]));
        else if (w[1] == "name") doc().rename_layer(i, name);
        else doc().activate_layer(i);
    }

    void op(const std::vector<std::string>& w) {
        const Surface on = doc().surface();
        const Writer write = [&](int x, int y, Color c) {
            const Color before = on.pixels.at(x, y);
            on.put(x, y, c);
            return on.pixels.at(x, y) != before ? 1 : 0;
        };
        if (w[1] == "ellipse" || w[1] == "rect") {
            const Box box{integer(w[2]), integer(w[3]), integer(w[4]), integer(w[5])};
            (w[1] == "rect" ? draw_rectangle : draw_ellipse)(write, box, color_of(w[6]), w[7] == "1");
        } else if (w[1] == "line") {
            draw_line(write, {integer(w[2]), integer(w[3])}, {integer(w[4]), integer(w[5])}, color_of(w[6]));
        } else if (w[1] == "flood") {
            draw_flood(on.pixels, write, [&](int x, int y) { return on.pixels.editable(x, y); }, {integer(w[2]), integer(w[3])}, color_of(w[4]));
        } else {
            draw_outline(on.pixels, write, w[2] == "1", w[3] == "-" ? std::nullopt : std::optional(color_of(w[3])));
        }
    }

    // The same texture in it; other programs pack a PNG otherwise.
    void save(const std::string& file) {
        const TempFolder folder;
        const fs::path mine = folder.path / "mine.omt";
        CHECK(write_file(mine, doc().bytes()));
        const TextureDocument here(mine), java(kFixtures / file);
        const auto &a = here.layers(), &b = java.layers();
        CHECK(a.width() == b.width() && a.height() == b.height() && a.active_index() == b.active_index() && a.size() == b.size());
        for (int i = 0; i < std::min(a.size(), b.size()); ++i) {
            CHECK(a.at(i).name == b.at(i).name && a.at(i).visible == b.at(i).visible && a.at(i).opacity == b.at(i).opacity);
            CHECK(a.at(i).pixels->all() == b.at(i).pixels->all());
        }
    }

    std::string name_;
    Painter painter_;
    std::shared_ptr<TextureDocument> doc_;
    Painter::Mouse mouse_;
    paint::Point at_, last_, panned_;
};

// Not "rotate-frames.steps": in the Java editor a turn alone could not be confirmed. Here it can (`turning`).
void replay() {
    int steps = 0;
    for (const char* name : {"brushes", "lines", "shapes", "fill", "selections", "move", "transform", "clipboard", "layers", "noise", "symmetry", "faces", "files", "history", "random"}) {
        steps += Replay(std::string(name) + ".steps").run();
    }
    CHECK(steps > 1900);
}

// ---- Questions to the pure functions

bool near(float a, float b) { return a == b; }

std::string answer(const std::vector<std::string>& w, const std::string& line) {
    const auto f = [&](std::size_t i) { return real(w.at(i)); };
    const auto digest = [](const PolygonMask& mask, int width, int height) {
        Digest d;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) d.byte(mask.editable(x, y));
        }
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) d.word(std::bit_cast<std::uint32_t>(mask.coverage(x, y)));
        }
        return d.text();
    };
    const auto points = [&](std::size_t from) {
        std::pair<std::vector<float>, std::vector<float>> out;
        for (std::size_t i = from; w[i] != "="; i += 2) out.first.push_back(f(i)), out.second.push_back(f(i + 1));
        return out;
    };
    if (w[0] == "detect") {
        const Placement p = Placement::of(std::stod(w[7]), std::stod(w[8]), std::stod(w[9]), std::stod(w[10]), std::stod(w[11]));
        const Grip g = grip_at(f(1), f(2), {integer(w[3]), integer(w[4]), integer(w[5]), integer(w[6])}, p, {f(15), f(16), f(12), f(13), f(14)});
        constexpr const char* kNames[] = {"NONE",        "SCALE_NORTH_WEST", "SCALE_NORTH_EAST", "SCALE_SOUTH_EAST", "SCALE_SOUTH_WEST", "SCALE_NORTH",
                                          "SCALE_EAST", "SCALE_SOUTH",       "SCALE_WEST",       "ROTATE",           "PIVOT_CENTER"};
        return kNames[static_cast<std::size_t>(g)];
    }
    if (w[0] == "polygon") {
        const auto [xs, ys] = points(4);
        return digest(PolygonMask(integer(w[1]), integer(w[2]), xs, ys), integer(w[1]), integer(w[2]));
    }
    if (w[0] == "uvpolygon") {
        const auto [xs, ys] = points(8);
        return digest(*PolygonMask::of_region(integer(w[1]), integer(w[2]), {f(3), f(4), f(5), f(6)}, xs, ys), integer(w[1]), integer(w[2]));
    }
    if (w[0] == "hsv") return hex_of(from_hsv({f(1), f(2), f(3)}, integer(w[4])));
    if (w[0] == "hex") return hex_of(from_hex(line.substr(5, line.rfind("\" = ") - 5)));
    if (w[0] == "blend") return hex_of(blend(color_of(w[1]), color_of(w[2])));
    if (w[0] == "coverage") return hex_of(blend_covered(color_of(w[1]), color_of(w[2]), f(3)));
    return "?";
}

std::vector<float> numbers(const std::vector<std::string>& w) {
    const auto f = [&](std::size_t i) { return real(w.at(i)); };
    if (w[0] == "rgb") {
        const Hsv c = to_hsv(pack(integer(w[1]), integer(w[2]), integer(w[3]), 255));
        return {c.h, c.s, c.v};
    }
    CanvasView v;
    if (w[1] == "fit") return {CanvasView::zoom_to_fit(integer(w[2]), integer(w[3]), f(4), f(5))};
    v.set_zoom(f(2));
    if (w[1] == "zoom") return {v.zoom};
    if (w[1] == "in") return v.set_zoom(v.zoom * f(3)), std::vector{v.zoom};
    if (w[1] == "out") return v.set_zoom(v.zoom / f(3)), std::vector{v.zoom};
    v.pan_x = f(3), v.pan_y = f(4);
    if (w[1] == "coords") {
        const paint::Point p = v.pixel(f(5), f(6), f(7), f(8));
        return {static_cast<float>(p.x), static_cast<float>(p.y)};
    }
    if (w[1] == "reset") v.reset();
    else v.frame({f(5), f(6), f(7), f(8)}, integer(w[9]), integer(w[10]), f(11), f(12));
    return {v.zoom, v.pan_x, v.pan_y};
}

void geometry() {
    std::ifstream in(kFixtures / "geometry.txt");
    CHECK(in.good());
    std::string line;
    int asked = 0, wrong = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line.starts_with('#')) continue;
        // Java's parseInt takes signs and digits of other scripts. Nobody can type those: the field has hexadecimal digits only.
        if (line.starts_with("hex") && std::ranges::any_of(line.substr(0, line.rfind(" = ")), [](char c) { return c == '+' || c == '-' || static_cast<unsigned char>(c) > 126; })) continue;
        ++asked;
        const std::vector<std::string> w = words(line);
        const std::string wanted = line.substr(line.rfind(" = ") + 3);
        bool right;
        if (w[0] == "rgb" || w[0] == "view") {
            const auto got = numbers(w), java = [&] {
                std::vector<float> out;
                for (const std::string& n : words(wanted)) out.push_back(real(n));
                return out;
            }();
            right = std::ranges::equal(got, java, near);
        } else {
            right = answer(w, line) == wanted;
        }
        if (!right && ++wrong <= 10) std::fprintf(stderr, "geometry: %s\n", line.c_str());
    }
    CHECK(asked > 1500);
    CHECK(wrong == 0);
}

// ---- What is only here

void files() {
    const TempFolder folder;
    int seen = 0;
    for (const auto& e : fs::directory_iterator(kFixtures)) {
        if (e.path().extension() != ".omt" || e.path().filename() == "broken.omt") continue;
        ++seen;
        const std::string before = *read_file(e.path());
        TextureDocument t(e.path());
        CHECK(t.bytes() == before);  // unchanged, it keeps its bytes
        CHECK(!t.unsaved() && t.title() == e.path().filename());
        t.commit("nothing", std::make_shared<Stroke>(t.layers().active().pixels));
        CHECK(!t.unsaved());
        // There and back again is as it was.
        t.add_layer("one more");
        CHECK(t.unsaved() && t.bytes() != before);
        t.history().undo();
        t.activate_layer(TextureDocument(e.path()).layers().active_index());
        CHECK(!t.unsaved() && t.bytes() == before);
        // What it does not know stays in it.
        t.rename_layer(0, "Renamed");
        const auto bytes = t.bytes();
        const auto a = cenda::omformat::omo::omt::read(std::as_bytes(std::span(before))), b = cenda::omformat::omo::omt::read(std::as_bytes(std::span(bytes)));
        CHECK(b.layers.front().name == "Renamed" && b.layers.front().png == a.layers.front().png);
        CHECK(a.other_entries == b.other_entries && a.materials == b.materials && a.face_mappings == b.face_mappings);
        const fs::path saved = folder.path / e.path().filename();
        std::string error;
        CHECK(t.save_as(saved, &error) == SaveResult::saved && !t.unsaved() && t.path() == saved);
        t.set_opacity(0, 0.5f);
        CHECK(t.unsaved() && t.save(false, &error) == SaveResult::saved && !t.unsaved());
        CHECK(TextureDocument(saved).layers().at(0).opacity == 0.5f);
    }
    CHECK(seen >= 5);
    try {
        const TextureDocument broken(kFixtures / "broken.omt");
        CHECK(false);
    } catch (const std::runtime_error&) {
    }
    TextureDocument fresh("Untitled-1", 4, 4);
    std::string error;
    CHECK(fresh.save(false, &error) == SaveResult::nowhere && !fresh.unsaved());
    const auto png = TextureDocument::of_picture(kFixtures / "leaf-10x6.png", 10, 6);
    CHECK(png->unsaved() && png->path().empty() && png->title() == "leaf-10x6.png" && png->layers().at(0).name == "Imported");
}

std::vector<Color> look(const TextureDocument& t) { return t.layers().composite()->all(); }

void steps() {
    const Pixels red(2, 2, 0xFF0000FF);
    TextureDocument t("t", 4, 4);
    const auto empty = look(t);
    CHECK((t.add_picture("small", red) == Box{1, 1, 2, 2}));
    const auto with = look(t);
    CHECK(t.layers().size() == 2 && t.layers().active_index() == 1 && with != empty && t.canvas().at(1, 1) == 0xFF0000FF && t.canvas().at(0, 0) == 0);
    t.history().undo();
    CHECK(t.layers().size() == 1 && look(t) == empty && !t.unsaved());
    t.history().redo();
    CHECK(look(t) == with);

    t.set_opacity(1, 0.5f);
    const auto faded = look(t);
    t.merge_layer_down(1);
    CHECK(t.layers().size() == 1 && look(t) == faded);
    t.history().undo();
    CHECK(t.layers().size() == 2 && look(t) == faded && t.layers().at(1).opacity == 0.5f);
    t.history().redo();
    CHECK(t.layers().size() == 1 && look(t) == faded);

    LayerStack more(4, 4);
    more.insert(1, {"Top", std::make_shared<Pixels>(4, 4, 0xFF00FF00), true, 1});
    t.add_layers("more", more, false);
    CHECK(t.layers().size() == 3 && t.layers().active_index() == 2);
    t.history().undo();
    CHECK(t.layers().size() == 1 && t.layers().active_index() == 0);
    t.add_layers("more", more, true);
    CHECK(t.layers().size() == 2 && t.layers().at(1).name == "more");
    try {
        t.add_layers("large", LayerStack(8, 4), true);
        CHECK(false);
    } catch (const std::runtime_error& e) {
        CHECK(std::string(e.what()) == ".OMT dimensions (8x4) don't match canvas size (4x4)");
    }
    t.rename_layer(0, "  ");
    CHECK(t.layers().at(0).name == "Background");
}

void drag(Painter& p, paint::Point from, paint::Point to) {
    p.mouse({from, true});
    p.mouse({to, true});
    p.mouse({to});
}

// A turn is confirmed like any other transform, and goes to the layer that was active when it was made.
void turning() {
    TextureDocument t("t", 8, 8);
    t.canvas().put(2, 3, 0xFF0000FF);
    Painter p;
    p.show(&t);
    t.select(Selection::rectangle(2, 2, 3, 3));
    p.take(ToolId::move);
    p.moving().hovered = Grip::rotate;
    p.mouse({{2, 0}, true});
    CHECK(p.moving().turning());
    p.moving().turn(-180);  // half a degree a pixel
    p.mouse({{2, 0}, true});
    CHECK(p.moving().placement().degrees == 90 && t.canvas().at(2, 3) == 0xFF0000FF);
    CHECK(p.shown()->at(2, 2) == 0xFF0000FF && p.shown()->at(2, 3) == 0);
    p.mouse({{2, 0}});
    CHECK(!p.moving().turning() && p.moving().active());
    p.confirm();
    CHECK(t.canvas().at(2, 2) == 0xFF0000FF && t.canvas().at(2, 3) == 0 && p.tool().id() == ToolId::grabber);
    CHECK(t.history().undo_label() == "Transform selection - rotate 90.0 deg");
    t.history().undo();
    CHECK(t.canvas().at(2, 3) == 0xFF0000FF && t.canvas().at(2, 2) == 0);

    // Escape while the grip is held lets go of it, and once more of the selection.
    p.take(ToolId::move);
    p.moving().hovered = Grip::rotate;
    p.mouse({{2, 0}, true});
    p.moving().turn(-100);
    p.cancel();
    CHECK(!p.moving().active() && t.has_selection());
    p.mouse({{2, 0}});
    p.cancel();
    CHECK(!t.has_selection());
}

// Whatever floats is put down before another texture comes to the front.
void switching() {
    TextureDocument a("a", 8, 8), b("b", 8, 8);
    a.canvas().fill(0xFF112233);
    Painter p;
    p.show(&a);
    a.select(Selection::rectangle(0, 0, 1, 1));
    p.copy();
    CHECK(p.can_paste());
    p.take(ToolId::pencil);
    p.paste();
    CHECK(p.pasting() && p.tool().id() == ToolId::move);
    drag(p, {1, 0}, {5, 4});  // beside the grip in the middle
    CHECK(p.moving().active());
    p.show(&b);
    CHECK(!p.pasting() && p.tool().id() == ToolId::pencil && !p.moving().active());
    CHECK(a.history().undo_label().starts_with("Transform selection - move"));
    // The clipboard goes along.
    p.paste();
    CHECK(b.canvas().at(0, 0) == 0xFF112233);
    p.show(nullptr);
    p.mouse({{0, 0}, true});
    p.paste(), p.copy(), p.cut(), p.confirm(), p.cancel(), p.deselect(), p.settle(), p.erase_selected();
    CHECK(!p.shown() && !p.shown_selection());
}

void faces() {
    const auto triangle = PolygonMask::of_region(16, 16, {0, 0, 1, 1}, {0.5f, 1, 0}, {0, 1, 1});
    const auto t = TextureDocument::of_face(Pixels(16, 16, 0xFFFFFFFF), 7, 3, {0, 0, 1, 1}, triangle);
    CHECK(t->title() == "Face 7" && TextureDocument::of_face(Pixels(2, 2), -1, 3, {0, 0, 1, 1}, nullptr)->title() == "Face (material 3)");
    t->set_face_number(5);
    CHECK(t->title() == "Face 5" && t->face()->material == 3);
    CHECK(t->canvas().at(0, 0) == 0 && t->canvas().at(8, 12) == 0xFFFFFFFF);
    Painter p;
    p.show(t.get());
    p.take(ToolId::fill);
    p.color = 0xFF0000FF;
    p.mouse({{8, 12}, true});
    p.mouse({{8, 12}});
    CHECK(t->canvas().at(8, 12) == 0xFF0000FF && t->canvas().at(0, 0) == 0);
    CHECK(!t->unsaved());  // it is the model that is
    const TempFolder folder;
    std::string error;
    CHECK(t->save_as(folder.path / "copy.omt", &error) == SaveResult::saved && t->path().empty());
    t->select(Selection::rectangle(0, 0, 1, 1));
    t->replace_face(t->layers().composite()->resized(32, 32), {0, 0, 1, 1}, nullptr);
    CHECK(t->width() == 32 && !t->history().can_undo() && !t->has_selection() && t->canvas().at(16, 24) == 0xFF0000FF);
}

void palettes() {
    const TempFolder folder;
    const fs::path file = folder.path / "config.properties";
    {
        Preferences none(file);
        Palettes p = Palettes::read(none);
        CHECK(p.all().size() == 1 && p.active().name == "Default" && p.colors().size() == 32 && p.colors()[2] == pack(69, 40, 60, 255) && p.chosen() == -1);
        CHECK(!p.create(" ") && !p.create("Default") && p.create("  Moss \"1\" ", std::vector<Color>{0x80112233}) && p.active().name == "Moss \"1\"");
        p.add(0xFFFFFFFF);
        CHECK(p.chosen() == 1);
        p.replace(0, 0xFF010203);
        p.write(none);
        none.save();
    }
    Preferences again(file);
    CHECK(again.text(paint::pref::kPalettes).starts_with(R"({"active":"Moss \"1\"","palettes":{"Default":["FF000000","FF342022")"));
    Palettes p = Palettes::read(again);
    CHECK(p.active().name == "Moss \"1\"" && (p.colors() == std::vector<Color>{0xFF010203, 0xFFFFFFFF}));
    p.choose(1), p.erase(1);
    CHECK(p.chosen() == 0);
    CHECK(p.activate("Default") && !p.activate("Default") && !p.activate("none") && p.remove("Default") && !p.remove("Moss \"1\"") && p.colors().size() == 1);
    again.set(paint::pref::kPalettes, "{broken");
    again.set(paint::pref::kOnePalette, "FF0000FF, zz,80FFFFFF");
    CHECK((Palettes::read(again).colors() == std::vector<Color>{0xFF0000FF, 0x80FFFFFF}));
    CHECK(write_colors({0xFF0000FF, 1}) == "FF0000FF,00000001");
}

void noise() {
    const auto t = std::make_shared<TextureDocument>("t", 8, 8);
    t->canvas().fill(0xFF808080);
    const auto before = look(*t);
    NoisePreview preview;
    NoiseSettings s;
    s.seed = 5;
    preview.start(t, s);
    const auto first = look(*t);
    CHECK(preview.active() && first != before && !t->history().can_undo());
    s.strength = 1;
    preview.update(s);
    CHECK(look(*t) != first);
    preview.cancel();
    CHECK(!preview.active() && look(*t) == before && !t->history().can_undo());
    preview.start(t, s);
    preview.accept();
    CHECK(t->history().undo_label() == "Apply Noise");
    t->history().undo();
    CHECK(look(*t) == before);
    // Its texture is closed meanwhile.
    auto gone = std::make_shared<TextureDocument>("t", 8, 8);
    preview.start(gone, s);
    gone.reset();
    preview.update(s);
    CHECK(!preview.active());
}

}  // namespace

int main() {
    replay();
    geometry();
    files();
    steps();
    turning();
    switching();
    faces();
    palettes();
    noise();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::puts("textures: ok");
    return failures ? 1 : 0;
}
