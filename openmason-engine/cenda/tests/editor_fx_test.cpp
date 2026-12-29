// FX documents without their window (apps/editor fx/; OpenMason #209): edits, timelines and how a preview plays, recorded from the Java
// editor (fixtures/editor/fx, by FxStepsFixtureTest), and what is only here.

#include "fx/fx_document.hpp"
#include "fx/player.hpp"
#include "fx/presets.hpp"
#include "fx/sprite_files.hpp"
#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>
#include <stdexcept>

using namespace mason::editor;
using namespace mason::editor::fx;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

// Where the particles are to the last bit is only held to where it was recorded: sin and exp are the platform's.
#if defined(__linux__) && defined(__x86_64__)
constexpr bool kSameNumbers = true;
#else
constexpr bool kSameNumbers = false;
#endif

const fs::path kFixtures = fs::path(MASON_EDITOR_FIXTURES) / "fx";

struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("mason-fx-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

template <typename Call>
std::string refusal(const Call& call) {
    try {
        call();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

[[noreturn]] void refuse(const char* why) { throw std::invalid_argument(why); }

// --- What the files say ---

Value json(const std::string& text) {
    std::string error;
    auto v = parse_json(text, &error);
    if (!v) throw std::logic_error(text + ": " + error);
    return std::move(*v);
}

// Parts between blanks. "..." is a JSON text, and blanks inside of that or of brackets do not count.
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::string word;
    bool quoted = false;
    int depth = 0;
    for (std::size_t i = 0; i <= line.size(); ++i) {
        const char c = i < line.size() ? line[i] : ' ';
        if (c == ' ' && !quoted && depth == 0) {
            if (!word.empty()) out.push_back(word.front() == '"' ? json(word).as_string() : word);
            word.clear();
            continue;
        }
        word += c;
        if (quoted && c == '\\') word += line[++i];
        else if (c == '"') quoted = !quoted;
        else if (!quoted && (c == '[' || c == '{')) ++depth;
        else if (!quoted && (c == ']' || c == '}')) --depth;
    }
    return out;
}

using Words = std::vector<std::string>;

// The words from `from` on, taken apart at ";".
std::vector<Words> parts(const Words& s, std::size_t from) {
    std::vector<Words> out(1);
    for (std::size_t i = from; i < s.size(); ++i) {
        if (s[i] == ";") out.emplace_back();
        else out.back().push_back(s[i]);
    }
    return out;
}

int integer(const std::string& s) { return std::atoi(s.c_str()); }
float real(const std::string& s) { return std::strtof(s.c_str(), nullptr); }
bool on(const std::string& s) { return s == "1"; }
std::string key(const std::string& s) { return s == "-" ? "" : s; }
std::uint32_t rgba(const std::string& s) { return static_cast<std::uint32_t>(std::stoul(s.substr(1), nullptr, 16)); }

std::vector<float> reals(const Value& list) {
    std::vector<float> out;
    for (const Value& v : *list.array()) out.push_back(static_cast<float>(v.as_number(0)));
    return out;
}
std::vector<std::string> texts(const std::string& list) {
    const Value all = json(list);
    std::vector<std::string> out;
    for (const Value& v : *all.array()) out.push_back(v.as_string());
    return out;
}
std::set<std::string> names(const std::string& list) {
    const auto all = texts(list);
    return {all.begin(), all.end()};
}

template <typename E>
E pick(const std::string& name) {
    const auto all = names_of<E>();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (name == all[i]) return static_cast<E>(i);
    }
    throw std::logic_error("what is " + name);
}

std::string joined(const std::vector<std::string>& all, const char* between = ", ") {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : between) + s;
    return out;
}

// FNV-1a, as the recorder has it.
class Digest {
public:
    Digest& bytes(const void* data, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) hash_ = (hash_ ^ static_cast<const unsigned char*>(data)[i]) * 0x100000001b3ULL;
        return *this;
    }
    Digest& text(const std::string& s) { return bytes(s.data(), s.size()); }
    Digest& number(float v) {
        const auto bits = std::bit_cast<std::uint32_t>(v);
        for (unsigned shift = 0; shift < 32; shift += 8) {
            const auto b = static_cast<unsigned char>(bits >> shift);
            bytes(&b, 1);
        }
        return *this;
    }
    std::string str() const { return std::format("{:016x}", hash_); }

private:
    std::uint64_t hash_ = 0xcbf29ce484222325ULL;
};

std::string bits(double v) { return std::format("{:016x}", std::bit_cast<std::uint64_t>(v)); }

// Asks for each line and compares with the "= " below it. What follows a difference would only say so again.
int replay(const fs::path& file, const std::function<std::string(const std::string&)>& answer) {
    std::ifstream in(file, std::ios::binary);
    CHECK(in.good());
    std::string line, question;
    int steps = 0;
    for (int number = 1; std::getline(in, line); ++number) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty() || line.starts_with('#')) continue;
        if (!line.starts_with("= ")) {
            question = line;
            continue;
        }
        ++steps;
        if (const std::string told = "= " + answer(question); told != line) {
            std::fprintf(stderr, "%s:%d: after \"%s\"\n  Java %s\n  here %s\n", file.filename().string().c_str(), number, question.c_str(), line.c_str(), told.c_str());
            ++failures;
            return steps;
        }
    }
    CHECK(steps > 0);
    return steps;
}

// --- A document, and the preview of it ---

omfx::Module module_of(const Words& s) {
    if (s[0] == "curl") return curl_noise_velocity(real(s[1]), real(s[2]), real(s[3]));
    if (s[0] == "attractor") return attractor(real(s[1]), real(s[2]), real(s[3]), real(s[4]));
    if (s[0] == "pulse") return pulsing_rate(real(s[1]));
    if (s[0] == "builtin") return builtin_module(s[1]);
    if (s[0] == "empty") return *GraphDraft::empty(s[1]).lower().module;
    return omfx::read_graph(R"({"format":"openmason.fxgraph","version":1,"attributes":[],"stages":[{"stage":"particle_update","modules":[)" + s[0] + "]}]}").stages[0].modules[0];
}

void change_draft(GraphDraft& g, const Words& s) {
    if (s[0] == "add") g.add(pick<omfx::Op>(s[1]), real(s[2]), real(s[3]));
    else if (s[0] == "remove") g.remove(s[1]);
    else if (s[0] == "link") g.link(s[1], s[2], integer(s[3]));
    else if (s[0] == "unlink") g.unlink(s[1], integer(s[2]));
    else if (s[0] == "move") g.move(s[1], real(s[2]), real(s[3]));
    else if (s[0] == "values") g.set_values(s[1], reals(json(s[2])));
    else if (s[0] == "attribute") g.set_attribute(s[1], s[2]);
    else if (s[0] == "op") g.set_op(s[1], pick<omfx::Op>(s[2]));
    else if (s[0] == "rename") g.rename(s[1], s[2]);
    else throw std::logic_error("what is " + s[0]);
}

void change_effect(omfx::Effect& e, const Words& s) {
    const std::string& f = s[0];
    const auto n = [&](std::size_t i) { return real(s[i]); };
    // As the inspector makes them: what cannot be is refused before it is part of an effect.
    const auto range = [&] {
        const omfx::Range r{n(1), n(2)};
        omfx::validate(r);
        return r;
    };
    const auto three = [&] { return std::array{n(1), n(2), n(3)}; };
    if (f == "name") e.name = s[1];
    else if (f == "lifetime") e.lifetime = range();
    else if (f == "rate") e.rate = n(1);
    else if (f == "shape") e.shape = pick<omfx::Shape>(s[1]), e.radius = n(2), e.half = {n(3), n(4), n(5)};
    else if (f == "speed") e.speed = range();
    else if (f == "direction") e.direction = three();
    else if (f == "spread") e.spread = n(1);
    else if (f == "gravity") e.gravity = three();
    else if (f == "drag") e.drag = n(1);
    else if (f == "wind") e.wind = n(1);
    else if (f == "startSize") e.start_size = range();
    else if (f == "endSize") e.end_size = range();
    else if (f == "sizeKeys") {
        e.size_keys.clear();
        const Value all = json(s[1]);
        for (const Value& k : *all.array()) {
            const auto v = reals(k);
            e.size_keys.push_back({v[0], v[1]});
            omfx::validate(e.size_keys.back());
        }
    } else if (f == "colors") e.color_start = rgba(s[1]), e.color_end = rgba(s[2]);
    else if (f == "colorKeys") {
        e.color_keys.clear();
        const Value all = json(s[1]);
        for (const Value& k : *all.array()) {
            e.color_keys.push_back({static_cast<float>((*k.array())[0].as_number(0)), rgba((*k.array())[1].as_string())});
            omfx::validate(e.color_keys.back());
        }
    } else if (f == "colorJitter") e.color_jitter = n(1);
    else if (f == "fade") e.fade_in = n(1), e.fade_out = n(2);
    else if (f == "additive") e.additive = n(1);
    else if (f == "emissive") e.emissive = on(s[1]);
    else if (f == "softness") e.softness = n(1);
    else if (f == "orientation") e.orientation = pick<omfx::Orientation>(s[1]);
    else if (f == "stretch") e.stretch = n(1);
    else if (f == "rotation") e.rotation = range();
    else if (f == "spin") e.spin = range();
    else if (f == "sprite") e.sprite = pick<omfx::Sprite>(s[1]);
    else if (f == "textures") e.textures = texts(s[1]);
    else if (f == "animate") e.animate = on(s[1]);
    else if (f == "collides") e.collides = on(s[1]), e.bounce = n(2), e.friction = n(3);
    else if (f == "subEmitters") {
        e.sub_emitters.clear();
        const Value all = json(s[1]);
        for (const Value& x : *all.array()) {
            const Array& v = *x.array();
            e.sub_emitters.push_back({v[0].as_string(), pick<omfx::Trigger>(v[1].as_string()), static_cast<std::int32_t>(v[2].as_integer(0)),
                                      static_cast<float>(v[3].as_number(0)), static_cast<float>(v[4].as_number(0))});
            omfx::validate(e.sub_emitters.back());
        }
    } else if (f == "maxLive") e.max_live = integer(s[1]);
    else if (f == "priority") e.priority = pick<omfx::Priority>(s[1]);
    else if (f == "lodDistance") e.lod_distance = n(1);
    else if (f == "simulation") e.simulation = pick<omfx::Simulation>(s[1]);
    else throw std::logic_error("what is " + f);
}

class Replay {
public:
    explicit Replay(bool plays) : player_(plays ? std::make_unique<Player>() : nullptr) {}

    std::string answer(const std::string& line) {
        const Words s = words(line);
        const auto before = doc_ ? doc_->content() : nullptr;
        const bool steps = (s[0] == "undo" && doc_->history().can_undo()) || (s[0] == "redo" && doc_->history().can_redo());
        std::string told;
        try {
            const std::string made = step(s);
            if (!made.empty()) told = " -> " + made;
        } catch (const std::logic_error& e) {
            if (std::string_view(e.what()).starts_with("what is ")) throw;
            told = std::string(" ! ") + e.what();
        } catch (const std::exception& e) {
            told = std::string(" ! ") + e.what();
        }
        if (s[0] == "save") {
            saved_ = doc_->content();
            dirty_in_java_ = false;
        } else if (doc_->content() != before || steps) {
            dirty_in_java_ = !fresh_;
        }
        fresh_ = false;
        // Undoing back to what was saved is no unsaved change here; in the Java editor it was one.
        CHECK(doc_->unsaved() == (doc_->content() != saved_));
        return (player_ ? playing() : state()) + told;
    }

private:
    std::string state() const {
        Digest d;
        for (const auto& e : cenda::omformat::read_zip(omfx::write(*doc_->content()))) d.text(e.name).bytes("", 1).bytes(e.data.data(), e.data.size());
        const History& h = doc_->history();
        std::string out = d.str() + " " + (dirty_in_java_ ? "*" : "") + (h.can_undo() ? "u" : "") + (h.can_redo() ? "r" : "") + ".";
        if (const auto& at = doc_->graph_at()) {
            const GraphDraft& draft = *doc_->draft();
            Digest g;
            g.text(draft.name);
            for (const DraftNode& n : draft.nodes) {
                g.text("\n" + n.id + "|" + name_of(n.op) + "|");
                for (std::size_t i = 0; i < n.inputs.size(); ++i) g.text((i ? "," : "") + n.inputs[i]);
                g.text("|" + n.attribute.value_or("~") + "|");
                for (const float v : n.values) g.number(v);
                g.number(n.x).number(n.y);
            }
            out += std::format(" [{}/{}/{} {} {}]", at->effect, name_of(at->stage), at->index, draft.nodes.size(), g.str());
        }
        for (const auto& [node, why] : doc_->problems()) out += " {" + node + ": " + why + "}";
        return out;
    }

    std::string playing() const {
        const mfx_system_info info = player_->info();
        mfx_particles all{};
        CHECK(mfx_system_particles(player_->particles().get(), &all) == MFX_OK);
        Digest d;
        for (int i = 0; i < all.live; ++i) {
            for (const float* column : all.position) d.number(column[i]);
        }
        return std::format("{} live {} dropped {} at {} [{}]", bits(player_->time()), info.live, info.dropped, d.str(), joined({player_->log().begin(), player_->log().end()}));
    }

    void open(std::unique_ptr<FxDocument> next) {
        doc_ = std::move(next);
        saved_ = doc_->content();
        fresh_ = true;
        dirty_in_java_ = false;
        muted_.clear();
        soloed_.clear();
        if (player_) {
            show();
            player_->restart();
        }
    }
    void show() { player_->show(doc_->content(), muted_, soloed_); }

    fs::path file(const std::string& name) const {
        const fs::path made = temp_.path / from_utf8(name);
        return fs::exists(made) ? made : kFixtures / from_utf8(name);
    }

    // What the panels only offer when it is there.
    int module(const std::string& effect, omfx::Stage stage, const std::string& index) const {
        if (integer(index) < 0 || integer(index) >= static_cast<int>(doc_->stack(effect, stage).size())) refuse("(no such module)");
        return integer(index);
    }
    int entry(const std::string& section, const std::string& index) const {
        if (integer(index) < 0 || integer(index) >= static_cast<int>(doc_->view()[section].array()->size())) refuse("(no such entry)");
        return integer(index);
    }

    std::string step(const Words& s) {
        const std::string& what = s[0];
        const auto stage = [&] { return pick<omfx::Stage>(s[2]); };
        if (what == "new") open(std::make_unique<FxDocument>(Presets::get().document(s[1])));
        else if (what == "open") open(std::make_unique<FxDocument>(file(s[1])));
        else if (what == "migrate") {
            const omfx::Migration m = FxDocument::migrate(file(s[1]));
            std::vector<std::string> ids;
            for (const omfx::Document& d : m.documents) ids.push_back(d.system.name);
            const auto it = std::ranges::find(ids, s[2]);
            CHECK(it != ids.end());
            open(std::make_unique<FxDocument>(m.documents.at(static_cast<std::size_t>(it - ids.begin()))));
            return joined(ids) + "; " + joined(m.warnings, "; ");
        } else if (what == "save") {
            std::string error;
            CHECK(doc_->save_as(temp_.path / s[1], &error) == SaveResult::saved);
            // Unedited, a file keeps its bytes, also one that was not written by an editor.
            const fs::path as = doc_->history().can_undo() ? fs::path(s[1]) : fs::path("foreign.omfx");
            CHECK(read_file(temp_.path / s[1]) == read_file(kFixtures / as));
        } else if (what == "seal") doc_->seal();
        else if (what == "undo") doc_->history().undo();
        else if (what == "redo") doc_->history().redo();

        else if (what == "addemitter") return doc_->add_emitter(s[1]);
        else if (what == "dupemitter") return doc_->duplicate_emitter(s[1]);
        else if (what == "removeemitter") return std::to_string(doc_->remove_emitter(s[1]));
        else if (what == "renameemitter") doc_->rename_emitter(s[1], s[2]);
        else if (what == "moveemitter") doc_->move_emitter(s[1], integer(s[2]));
        else if (what == "emitterfield") doc_->set_emitter_field(s[1], s[2], json(s[3]));
        else if (what == "playing") return "[" + joined(doc_->emitters_playing(s[1])) + "]";

        else if (what == "effect") {
            const omfx::Effect* const old = doc_->effect(s[2]);
            if (!old) refuse("(no such effect)");
            omfx::Effect next = *old;
            for (const Words& part : parts(s, 3)) change_effect(next, part);
            doc_->put_effect(key(s[1]), s[2], next);
        } else if (what == "addmodule") doc_->add_module(s[1], stage(), module_of(Words(s.begin() + 4, s.end())), integer(s[3]));
        else if (what == "removemodule") doc_->remove_module(s[1], stage(), module(s[1], stage(), s[3]));
        else if (what == "movemodule") doc_->move_module(s[1], stage(), module(s[1], stage(), s[3]), integer(s[4]));
        else if (what == "attributes") {
            std::vector<omfx::Attribute> all;
            const Value list = json(s[2]);
            for (const Value& a : *list.array()) {
                all.push_back({(*a.array())[0].as_string(), pick<omfx::ValueType>((*a.array())[1].as_string()), reals((*a.array())[2])});
                omfx::validate(all.back());
            }
            doc_->set_attributes(s[1], std::move(all));
        }

        else if (what == "param") {
            const auto v = reals(json(s[5]));
            doc_->put_parameter(key(s[1]), key(s[2]), {s[3], pick<omfx::ParameterType>(s[4]), {v[0], v[1], v[2], v[3]}});
        } else if (what == "removeparam") return std::to_string(doc_->remove_parameter(s[1]));
        else if (what == "entry") doc_->add_entry(s[1], json(s[2]));
        else if (what == "removeentry") doc_->remove_entry(s[1], entry(s[1], s[2]));
        else if (what == "entryfield") doc_->set_entry_field(s[1], entry(s[1], s[2]), s[3], json(s[4]));
        else if (what == "light") doc_->set_light(key(s[1]), json(s[2]));
        else if (what == "sprite") {
            const std::string bytes = read_file(file(s[2])).value();
            const auto* const data = reinterpret_cast<const std::byte*>(bytes.data());
            doc_->embed_sprite(s[1], {data, data + bytes.size()});
        } else if (what == "removesprite") doc_->remove_sprite(s[1]);
        else if (what == "users") return "[" + joined(doc_->sprite_users(s[1])) + "] [" + joined(external_textures(*doc_->content())) + "]";

        else if (what == "graph") doc_->open_graph(ModuleRef{s[1], stage(), module(s[1], stage(), s[3])});
        else if (what == "closegraph") doc_->open_graph(std::nullopt);
        else if (what == "g") {
            doc_->edit_graph(key(s[1]), [&](GraphDraft& g) {
                for (const Words& part : parts(s, 2)) change_draft(g, part);
            });
        }

        // The preview
        else if (what == "mute") on(s[2]) ? void(muted_.insert(s[1])) : void(muted_.erase(s[1]));
        else if (what == "solo") on(s[2]) ? void(soloed_.insert(s[1])) : void(soloed_.erase(s[1]));
        else if (what == "step") {
            for (int i = 0; i < integer(s[2]); ++i) {
                show();
                player_->step(real(s[1]));
                CHECK(mfx_system_viewer(player_->particles().get(), 3, 2, 5) == MFX_OK);  // as every picture does
            }
            show();
        } else if (what == "set") {
            const auto v = reals(json(s[2]));
            player_->set_parameter(s[1], {v[0], v[1], v[2], v[3]});
        } else if (what == "resetparams") player_->reset_parameters();
        else if (what == "raise") return player_->raise(s[1]) ? "true" : "false";
        else if (what == "restart") player_->restart();
        else if (what == "floor") player_->set_floor(on(s[1]));
        else if (what == "loop") player_->loop = on(s[1]);
        else if (what == "playing?") player_->playing = on(s[1]);
        else if (what == "speed") player_->speed = real(s[1]);
        else if (what == "wind") player_->wind = real(s[1]);
        else throw std::logic_error("what is " + what);
        return {};
    }

    TempFolder temp_;
    std::unique_ptr<FxDocument> doc_;
    std::unique_ptr<Player> player_;
    std::set<std::string> muted_, soloed_;
    std::shared_ptr<const omfx::Document> saved_;
    bool dirty_in_java_ = false, fresh_ = false;
};

void recorded() {
    int steps = 0, plays = 0;
    for (const auto& f : fs::directory_iterator(kFixtures)) {
        const bool play = f.path().extension() == ".play";
        if (!play && f.path().extension() != ".steps") continue;
        if (play && !kSameNumbers) continue;
        Replay r(play);
        (play ? plays : steps) += replay(f.path(), [&](const std::string& line) { return r.answer(line); });
    }
    CHECK(steps > 1400);
    std::printf("%d steps, %d of a preview\n", steps, plays);
}

// --- Timelines ---

omfx::Emitter emitter_of(const std::string& name, const Words& s, std::size_t at = 0) {
    omfx::Emitter e;
    e.name = name;
    e.effect = "sparks";
    e.delay = real(s[at]);
    e.duration = s[at + 1] == "forever" ? omfx::kForever : real(s[at + 1]);
    e.interval = real(s[at + 2]);
    e.loops = integer(s[at + 3]);
    e.burst = integer(s[at + 4]);
    return e;
}

std::string timeline(const std::string& line) {
    const Words s = words(line);
    if (s[0] == "cycles") {
        const auto all = cycles_of(emitter_of("e", s, 1), std::strtod(s[6].c_str(), nullptr));
        Digest d;
        for (const Cycle& c : all) d.text(std::format("{} {} {} {}\n", c.index, bits(c.start), bits(c.end), c.burst));
        return std::format("{} {}", all.size(), d.str()) + (all.empty() ? "" : " " + bits(all.back().start) + " " + bits(all.back().end));
    }
    if (s[0] == "length") {
        omfx::System system;
        for (const Words& e : parts(s, 1)) system.emitters.push_back(emitter_of("e" + std::to_string(system.emitters.size()), e));
        return bits(length_of(system));
    }
    if (s[0] == "filter") {
        std::string out;
        for (const omfx::Emitter& e : filtered(Presets::get().document(s[1]).system, names(s[2]), names(s[3])).emitters) {
            out += std::format("{}{} {} {} {};", out.empty() ? "" : " ", e.name, e.burst, bits(static_cast<double>(e.rate_scale)), bits(static_cast<double>(e.delay)));
        }
        return out;
    }
    CHECK(s[0] == "presets");
    return joined(Presets::get().names(), " ");
}

// --- What the recordings do not say ---

void drafts() {
    const omfx::Module curl = curl_noise_velocity(2, 0.5f, 1);
    const GraphDraft d = GraphDraft::of(curl, {{"p", {-50.f, 7.f}}});
    CHECK(d.lower().module == curl);
    CHECK(d.node("p")->x == -50 && d.node("p")->y == 7);
    CHECK(d.node("out")->x > d.node("v2")->x && d.node("v2")->x > d.node("v")->x);  // right of what it reads
    CHECK((GraphDraft{"m", {}}.lower().problems == Problems{{"", "a custom module needs at least one node"}}));
    CHECK(GraphDraft::empty("m").lower().module);

    // One made late that feeds one made early comes before it.
    GraphDraft late = GraphDraft::of({"m", std::nullopt, {{"v", omfx::Op::read, {}, {}, "velocity"}, {"out", omfx::Op::write, {"v"}, {}, "velocity"}}}, {});
    CHECK(late.add(omfx::Op::neg, 0, 0) == "neg");
    late.link("v", "neg", 0);
    late.link("neg", "out", 0);
    const auto lowered = late.lower();
    CHECK(lowered.module && lowered.module->nodes[1].id == "neg" && lowered.module->nodes[2].id == "out");
    CHECK(!refusal([&] { late.link("out", "neg", 0); }).empty() && late.node("neg")->inputs[0] == "v");  // nothing changed
}

void changes() {
    FxDocument d(Presets::get().document("firework"));
    CHECK(d.title() == "firework" && d.path().empty() && !d.unsaved() && d.type() == "omfx" && d.folder().empty());
    const auto before = d.content();
    omfx::Effect trail = *d.effect("firework-trail");
    trail.drag += 1;
    d.put_effect("", trail.name, trail);
    const auto now = changed_effects(*before, *d.content());
    CHECK(now.size() == 1 && now[0]->name == "firework-trail");  // what spawns it names it, and stays as it is
    CHECK(changed_effects(*d.content(), *before).size() == 1);

    const auto then = d.content();
    d.set_emitter_field(d.system().emitters[0].name, "delay", 0.3);
    CHECK(changed_effects(*then, *d.content()).empty());
    CHECK(d.view()["emitters"].array()->front()["delay"].as_number(0) == 0.3);
    CHECK(&d.view() == &d.view());

    // A file that changed meanwhile, or is gone, is the document's business: only its own folder counts here.
    CHECK(sprite_file("a/../b.png", kFixtures) == normalized(kFixtures / "b.png") && sprite_file("b.png", {}).empty());
    CHECK(sprite_file(to_utf8(normalized(kFixtures / "b.png")), {}) == normalized(kFixtures / "b.png"));
    CHECK(refusal([] { FxDocument(kFixtures / "gone.omfx"); }) == "cannot be read");
}

void player() {
    Player p;
    CHECK(p.time() == 0 && !p.bounds() && !p.raise("boom") && p.step(1) == 0);  // nothing to play yet
    const auto smoke = std::make_shared<const omfx::Document>(Presets::get().document("smoke"));
    CHECK(p.show(smoke, {}, {}) && !p.show(smoke, {}, {}));
    CHECK(p.step(10) == 0.25f && p.time() > 0);  // a long frame is cut
    for (int i = 0; i < 60; ++i) p.step(1 / 60.f);
    const auto box = p.bounds();
    CHECK(box && box->low[1] >= 0 && box->high[1] > box->low[1]);
    const double time = p.time();
    CHECK(!p.show(smoke, {"smoke"}, {}) && p.time() == time);  // silent, and it goes on
    p.playing = false;
    CHECK(p.step(1) == 0 && p.time() == time);
    p.set_parameter("tint", {1, 0.5f, 0, 1});
    CHECK(p.parameter("tint") && (*p.parameter("tint"))[1] == 0.5f && !p.parameter("other"));
    p.reset_parameters();
    CHECK(!p.parameter("tint") && p.time() == 0);
    CHECK(p.show(std::make_shared<const omfx::Document>(Presets::get().document("campfire")), {}, {}));

    CHECK(pack_color({1, 0.5f, 0, 2}) == 0xFF8000FF && pack_color(unpack_color(0x12345678)) == 0x12345678);
}

}  // namespace

int main() {
    recorded();
    replay(kFixtures / "timeline.txt", timeline);
    drafts();
    changes();
    player();
    if (failures == 0) std::puts("ok");
    return failures == 0 ? 0 : 1;
}
