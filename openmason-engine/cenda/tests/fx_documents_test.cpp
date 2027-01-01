// FX documents as handles (mfx_document_*, OpenMason #222): what they say, what is played of them, and what a game's container keeps.
//
// fixtures/particles: presets.txt and shipped.txt are recordings of the Java model of effects before it went - what it said of the
// engine's presets and of every FX Stonebreak shipped, and digests of 200 steps of each: two instances, the second with other
// parameters, one moved, events raised, bursts of every effect, wind, a floor with half blocks, a moved anchor. A few of the files are
// here; `--data` plays all of them from a checkout of the game.

#include "mason/particles.h"
#include "recorded.hpp"

#include "omformat/omfx_container.hpp"
#include "omformat/zip_archive.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace omfx = cenda::omformat::omfx;

namespace {

// Where the particles are to the last bit is only held to where it was recorded: sin and exp are the platform's.
#if defined(__linux__) && defined(__x86_64__)
constexpr bool kSameNumbers = true;
#else
constexpr bool kSameNumbers = false;
#endif

const fs::path kFixtures = MASON_PARTICLE_FIXTURES;

using Document = std::unique_ptr<mfx_document, void (*)(mfx_document*)>;
using System = std::unique_ptr<mfx_system, void (*)(mfx_system*)>;
using Sprites = std::unique_ptr<mfx_sprites, void (*)(mfx_sprites*)>;

std::string read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

const std::string& container() {
    static const std::string text = read_file(kFixtures / "container.json");
    return text;
}

Document open(const std::string& bytes, const char* as = nullptr) {
    return {mfx_document_open(reinterpret_cast<const uint8_t*>(bytes.data()), static_cast<int64_t>(bytes.size()), as), mfx_document_close};
}

std::string taken(mfx_bytes* made) {
    const std::unique_ptr<mfx_bytes, void (*)(mfx_bytes*)> bytes(made, mfx_bytes_free);
    return made == nullptr ? "" : std::string(reinterpret_cast<const char*>(mfx_bytes_data(made)), static_cast<size_t>(mfx_bytes_size(made)));
}

std::span<const std::byte> view(const std::string& s) { return std::as_bytes(std::span(s)); }

// ---- the recording -------------------------------------------------------------------------------

struct Digest {
    uint64_t h = 0xcbf29ce484222325ULL;
    void byte(unsigned v) { h = (h ^ (v & 0xFFU)) * 0x100000001b3ULL; }
    void word(uint32_t v) {
        for (unsigned s = 0; s < 32; s += 8) byte(v >> s);
    }
    void number(float v) { word(std::bit_cast<uint32_t>(v)); }
    void number(double v) {
        const auto bits = std::bit_cast<uint64_t>(v);
        word(static_cast<uint32_t>(bits));
        word(static_cast<uint32_t>(bits >> 32U));
    }
    void text(const std::string& s) {
        for (const char c : s) byte(static_cast<unsigned char>(c));
        byte(0);
    }
    void bytes(const uint8_t* data, int64_t size) {
        for (int64_t i = 0; i < size; i++) byte(data[i]);
    }
    [[nodiscard]] std::string str() const {
        char out[17];
        std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
        return out;
    }
};

std::string bits(float v) {
    char out[9];
    std::snprintf(out, sizeof out, "%08x", std::bit_cast<uint32_t>(v));
    return out;
}
std::string word_of(const char* s) { return s == nullptr ? "~" : *s == 0 ? "-" : s; }
std::string number(int64_t v) { return std::to_string(v); }

struct Reports {
    std::vector<std::string> lines;
    void add(std::initializer_list<std::string> words) {
        std::string line;
        for (const std::string& w : words) line += (line.empty() ? "" : " ") + w;
        lines.push_back(line);
    }
};

mfx_document_info info_of(const mfx_document* d) {
    mfx_document_info i{};
    CHECK(mfx_document_get(d, &i) == MFX_OK);
    return i;
}

void describe(Reports& out, const mfx_document* d) {
    const mfx_document_info i = info_of(d);
    out.add({"id", i.id, "object", *i.object_id != 0 ? i.object_id : "~", "endless", number(i.endless), "author", word_of(i.author)});
    for (int32_t k = 0; k < i.parameters; k++) {
        mfx_parameter p{};
        CHECK(mfx_document_parameter(d, k, &p) == MFX_OK);
        out.add({"parameter", p.name, number(p.type), bits(p.value[0]), bits(p.value[1]), bits(p.value[2]), bits(p.value[3])});
    }
    for (int32_t k = 0; k < i.effects; k++) out.add({"effect", mfx_document_effect(d, k)});
    for (int32_t k = 0; k < i.emitters; k++) {
        int32_t effect = -1;
        const char* name = mfx_document_emitter(d, k, &effect);
        out.add({"emitter", name, mfx_document_effect(d, effect)});
    }
    for (int32_t k = 0; k < i.cues; k++) out.add({"cue", mfx_document_cue(d, k)});
    for (int32_t k = 0; k < i.handlers; k++) {
        mfx_handler h{};
        CHECK(mfx_document_handler(d, k, &h) == MFX_OK);
        out.add({"handler", word_of(h.custom), word_of(h.forward), word_of(h.sound)});
    }
    for (int32_t k = 0; k < i.sounds; k++) {
        mfx_sound s{};
        CHECK(mfx_document_sound(d, k, &s) == MFX_OK);
        Digest file;
        if (s.data != nullptr) file.bytes(s.data, s.size);
        out.add({"sound", s.event, word_of(s.file), word_of(s.checksum), word_of(s.resource), bits(s.volume), bits(s.pitch_min), bits(s.pitch_max),
                 number(s.variation), s.data != nullptr ? file.str() : "~"});
    }
}

std::string layers_of(const std::vector<const mfx_document*>& all) {
    const Sprites sprites(mfx_sprites_create(64), mfx_sprites_destroy);
    for (const mfx_document* d : all) {
        const int32_t layers = mfx_sprites_add_document(sprites.get(), d);  // before the count: compilers differ in which side of == they do first
        CHECK(layers == mfx_sprites_count(sprites.get()));
    }
    Digest pixels;
    pixels.bytes(mfx_sprites_pixels(sprites.get()), int64_t{mfx_sprites_count(sprites.get())} * 64 * 64 * 4);
    CHECK(std::string(mfx_sprites_problems(sprites.get())).find("is in no file") == std::string::npos);
    return "layers " + number(mfx_sprites_count(sprites.get())) + " " + pixels.str();
}

void floor_with_halves(void*, const int32_t* x, const int32_t* y, const int32_t* z, int32_t count, float* heights) {
    for (int32_t i = 0; i < count; i++) heights[i] = y[i] < 0 ? 1.F : y[i] == 0 && ((x[i] + z[i]) & 3) == 0 ? 0.5F : 0.F;
}

void play(Reports& out, const mfx_document* d) {
    const mfx_document_info about = info_of(d);
    const System system(mfx_system_create(8192, 0x5EED), mfx_system_destroy);
    mfx_system* s = system.get();
    mfx_world* w = mfx_world_create(s, 64);
    mfx_system_collider(s, floor_with_halves, nullptr);
    mfx_system_wind(s, 0.7F, 0.1F, -0.4F);
    mfx_system_viewer(s, 0, 2, 0);
    const int32_t fx = mfx_world_compile_document(w, d), first = mfx_system_compile_document(s, d);
    CHECK(fx == 0 && first == 0 && mfx_world_compile_document(w, d) == fx);
    Digest told;
    const int32_t a = mfx_world_play(w, fx, 0.5, 2.25, 0.5);
    int32_t b = -1;
    const auto c = [](unsigned v) { return static_cast<float>(v) / 255.F; };
    constexpr float kSteps[] = {1.F / 60.F, 1.F / 30.F, 0.011F};
    for (int f = 0; f < 200; f++) {
        if (f == 20) {
            b = mfx_world_play(w, fx, 3.5, 1.5, -2.5);
            for (int32_t k = 0; k < about.parameters; k++) {
                mfx_parameter p{};
                mfx_document_parameter(d, k, &p);
                const float* v = p.value;
                if (p.type == MFX_PARAMETER_NUMBER) mfx_instance_set(w, b, k, v[0] * 0.5F + 0.25F, 0, 0, 0);
                else if (p.type == MFX_PARAMETER_VECTOR) mfx_instance_set(w, b, k, v[0] * 0.5F + 0.3F, v[1] - 0.2F, v[2] * 0.5F + 0.1F, 0);
                else mfx_instance_set(w, b, k, c(0xC0), c(0x80), c(0x40), c(0xE0));
            }
        }
        if (f == 30) mfx_instance_move(w, a, 1.5, 2.0, 0.25);
        if (f == 40) {
            // The recorder raised on both, event after event.
            for (int32_t k = 0; k < about.handlers; k++) {
                mfx_handler h{};
                mfx_document_handler(d, k, &h);
                if (h.custom == nullptr) continue;
                int32_t from = 0;  // the first handler that listens stands for all of them
                for (mfx_handler g{}; mfx_document_handler(d, from, &g) == MFX_OK && (g.custom == nullptr || std::string(g.custom) != h.custom);) from++;
                CHECK(mfx_instance_raise(w, a, from) == MFX_OK && mfx_instance_raise(w, b, from) == MFX_OK);
            }
        }
        if (f == 50) {
            for (int32_t k = 0; k < about.effects; k++) mfx_system_burst_tinted(s, first + k, -1, 3, 1, 0.2F, 1.F, -0.3F, 3, 0xC08040E0U);
        }
        if (f == 60) mfx_system_anchor(s, 16, 0, -16);
        if (f == 90) {
            mfx_instance_stop(w, b, 0.5F);
            mfx_instance_release(w, b);
        }
        if (f == 120) mfx_instance_stop(w, a, 0.F);
        for (int32_t phase = MFX_PHASE_START; phase <= MFX_PHASE_RETIRE; phase++) {
            const int32_t outputs = mfx_world_phase(w, phase, kSteps[f % 3]);
            const mfx_output* o = mfx_world_outputs(w);
            for (int32_t k = 0; k < outputs; k++) {
                mfx_handler h{};
                if (o[k].kind != MFX_CUE) mfx_document_handler(d, o[k].index, &h);
                told.text(o[k].kind == MFX_EVENT ? "event" : "sound");
                told.text(o[k].kind == MFX_CUE ? mfx_document_cue(d, o[k].index) : o[k].kind == MFX_EVENT ? h.forward : h.sound);
                for (const double v : {o[k].x, o[k].y, o[k].z}) told.number(v);
                told.number(o[k].kind == MFX_EVENT ? 0.F : o[k].volume);
            }
        }
        if (f % 20 != 19) continue;
        Digest particles, lights;
        mfx_particles p{};
        mfx_system_particles(s, &p);
        for (int32_t k = 0; k < p.live; k++) {
            for (const float* column : {p.position[0], p.position[1], p.position[2], p.velocity[0], p.velocity[1], p.velocity[2], p.age,
                                        p.inv_life, p.rotation, p.spin, p.size[0], p.size[1]}) {
                particles.number(column[k]);
            }
            particles.word(p.tint[k]);
            particles.word(static_cast<uint32_t>(p.owner[k]));
            particles.text(mfx_document_effect(d, p.effect[k] - first));
        }
        const mfx_light* light = nullptr;
        for (int32_t k = 0, n = mfx_world_lights(w, &light); k < n; k++) {
            for (const double v : {light[k].x, light[k].y, light[k].z}) lights.number(v);
            for (const float v : {light[k].r, light[k].g, light[k].b, light[k].intensity, light[k].radius}) lights.number(v);
        }
        mfx_system_info i{};
        mfx_system_get(s, &i);
        mfx_world_info all{};
        mfx_world_get(w, &all);
        out.add({"at", number(f), "live", number(p.live), particles.str(), told.str(), lights.str(), "instances", number(all.instances), "spawned",
                 number(i.spawned), "dropped", number(i.dropped) + "/" + number(i.lod_skipped)});
    }
}

// What the recording has more of than a handle tells.
std::string without_what_stays_native(const std::string& line) {
    const std::vector<std::string> w = recorded::split(line, ' ');
    if (w[0] == "effect") return w[0] + " " + w[1];                                                         // where it runs
    if (w[0] == "handler") return w[0] + " " + (w[1] == "2" ? w[2] : "~") + " " + w[3] + " " + w[4];         // whose particles set it off
    if (w[0] == "layers") return w[0] + " " + w[1] + " " + w[2];                                            // the textures' names
    return line;
}

int compared = 0;

// Compares the part of a recording under one heading with what is so here.
void compare(const std::string& heading, const std::vector<std::string>& wanted, const Reports& here) {
    compared++;
    CHECK(wanted.size() == here.lines.size());
    for (size_t i = 0; i < std::min(wanted.size(), here.lines.size()); i++) {
        const std::string line = without_what_stays_native(wanted[i]);
        if (!kSameNumbers && line.starts_with("at ")) continue;
        if (line == here.lines[i]) continue;
        std::fprintf(stderr, "%s:\n  Java %s\n  here %s\n", heading.c_str(), line.c_str(), here.lines[i].c_str());
        recorded::failures++;
        return;  // the rest would only say so again
    }
}

// A recording, by its headings: "system campfire", "file SB_Leaf_Litter.sbfx".
void each_part(const char* file, const std::function<void(const std::vector<std::string>&, const std::vector<std::string>&)>& part) {
    std::ifstream in(kFixtures / file, std::ios::binary);
    std::vector<std::string> heading, lines;
    const auto done = [&] {
        if (!heading.empty()) part(heading, lines);
        lines.clear();
    };
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line.starts_with('#')) continue;
        std::vector<std::string> words = recorded::split(line, ' ');
        if (words[0] == "system" || words[0] == "effect-alone" || words[0] == "file" || words[0] == "all") {
            done();
            heading = std::move(words);
        } else {
            lines.push_back(line);
        }
    }
    done();
}

void presets_play_as_they_did() {
    each_part("presets.txt", [](const auto& heading, const auto& wanted) {
        const Document d(mfx_document_preset(heading[1].c_str(), heading[0] == "effect-alone"), mfx_document_close);
        CHECK(d != nullptr);
        if (!d) return;
        Reports here;
        describe(here, d.get());
        play(here, d.get());
        compare(heading[0] + " " + heading[1], wanted, here);
    });
    CHECK(compared == 20);
}

// The game's checkout beside this one, if there is one.
fs::path shipped_files() {
    if (const char* set = std::getenv("STONEBREAK_SBFX")) return set;
    for (const char* name : {"Stonebreak", "SB - Project - IntelliJ"}) {
        if (const fs::path p = fs::path(MASON_REPOSITORY) / ".." / name / "stonebreak-game/src/main/resources/sbfx"; fs::exists(p)) return p;
    }
    return {};
}

void shipped_fx_play_as_they_did(const fs::path& folder, int least) {
    compared = 0;
    std::vector<Document> all;
    each_part("shipped.txt", [&](const auto& heading, const auto& wanted) {
        if (heading[0] == "all") {
            if (std::to_string(all.size()) != heading[1]) return;
            std::vector<const mfx_document*> in;
            for (const Document& d : all) in.push_back(d.get());
            const std::string mine = layers_of(in);
            CHECK(mine == without_what_stays_native(wanted.at(0)));
            return;
        }
        const fs::path file = folder / heading[1];
        if (!fs::exists(file)) return;
        const std::string bytes = read_file(file);
        Document d = open(bytes, container().c_str());
        if (!d) std::fprintf(stderr, "%s: %s\n", heading[1].c_str(), mfx_last_error());
        CHECK(d != nullptr);
        if (!d) return;
        Reports here;
        describe(here, d.get());
        here.lines.push_back(layers_of({d.get()}));
        play(here, d.get());
        compare(heading[1], wanted, here);
        // Written again it says the same and holds the same pictures and sounds. (Its JSON may have been laid out by another tool.)
        const std::string again = taken(mfx_document_save(d.get(), container().c_str()));
        const Document back = open(again, container().c_str());
        CHECK(back != nullptr && taken(mfx_document_text(back.get())) == taken(mfx_document_text(d.get())));
        CHECK(taken(mfx_document_save(back.get(), container().c_str())) == again);
        const auto before = cenda::omformat::read_zip(view(bytes)), after = cenda::omformat::read_zip(view(again));
        CHECK(before.size() == after.size());
        for (size_t i = 0; i < std::min(before.size(), after.size()); i++) {
            CHECK(before[i].name == after[i].name && (before[i].name.ends_with(".json") || before[i].data == after[i].data));
        }
        all.push_back(std::move(d));
    });
    CHECK(compared >= least);
    std::printf("%d shipped FX compared\n", compared);
}

// ---- documents -----------------------------------------------------------------------------------

const char* const kSmall = R"({"format": "openmason.fx", "version": 2, "id": "small", "author": "me", "system": {
    "effects": [{"name": "spark", "rate": 0, "lifetime": 1, "speed": 0, "sprite": "texture", "textures": ["b", "c"]},
                {"name": "puff", "rate": 5, "sprite": "texture", "textures": ["a", "b"], "subEmitters": [{"effect": "spark", "count": 2}]}],
    "emitters": [{"name": "main", "effect": "puff"}, {"name": "extra", "effect": "spark", "burst": 3, "duration": 0}],
    "parameters": [{"name": "power", "type": "float", "default": 2}],
    "bindings": [{"parameter": "power", "target": "rate"}],
    "events": [{"trigger": "custom", "source": "boom", "forward": "boomed"}, {"trigger": "death", "source": "main", "forward": "gone"}]}})";

void a_text_is_a_document() {
    const Document d = open(kSmall);
    CHECK(d != nullptr);
    if (!d) return;
    const mfx_document_info i = info_of(d.get());
    CHECK(std::string(i.id) == "small" && std::string(i.author) == "me" && *i.object_id == 0 && i.endless == 1 && i.gpu == 0);
    CHECK(i.effects == 2 && std::string(mfx_document_effect(d.get(), 0)) == "spark");  // what is spawned comes first
    int32_t effect = -1;
    CHECK(std::string(mfx_document_emitter(d.get(), 0, &effect)) == "main" && effect == 1);
    const std::string text = taken(mfx_document_text(d.get()));
    CHECK(taken(mfx_document_text(open(text).get())) == text);

    // What is not there is an error and no crash.
    mfx_parameter p{};
    mfx_handler h{};
    mfx_sound s{};
    CHECK(mfx_document_parameter(d.get(), 1, &p) == MFX_ERR_ARG && mfx_document_handler(d.get(), -1, &h) == MFX_ERR_ARG);
    CHECK(mfx_document_sound(d.get(), 0, &s) == MFX_ERR_ARG && mfx_document_effect(d.get(), 2) == nullptr);
    CHECK(mfx_document_emitter(nullptr, 0, nullptr) == nullptr && mfx_document_cue(d.get(), 0) == nullptr);
    CHECK(mfx_document_preset("nope", 0) == nullptr && mfx_last_code() == MFX_ERR_INVALID);
    CHECK(mfx_document_save(nullptr, nullptr) == nullptr && mfx_document_get(nullptr, nullptr) == MFX_ERR_ARG);
    for (const char* bad : {"", "{", "[]", "{}", R"({"format": "openmason.fx", "version": 3, "id": "x", "system": {}})",
                            R"({"format": "openmason.fx", "version": 2, "id": " ", "system": {}})", R"({"format": "openmason.fx", "version": 2, "id": "x"})",
                            R"({"format": "openmason.fx", "version": 2, "id": "x", "system": {"effects": [], "emitters": []}})"}) {
        CHECK(open(bad) == nullptr && mfx_last_code() == MFX_ERR_FORMAT);
    }
}

void a_document_is_compiled_once() {
    const System s(mfx_system_create(1000, 1), mfx_system_destroy);
    mfx_world* w = mfx_world_create(s.get(), 8);
    const Document a = open(kSmall), b = open(kSmall);
    const int32_t first = mfx_system_compile_document(s.get(), a.get());
    CHECK(first == 0 && mfx_system_compile_document(s.get(), a.get()) == 0);
    CHECK(mfx_system_compile_document(s.get(), b.get()) == 2);  // another one, whatever is in it
    const int32_t fa = mfx_world_compile_document(w, a.get());
    CHECK(mfx_world_compile_document(w, a.get()) == fa && mfx_world_compile_document(w, b.get()) != fa);
    mfx_system_info i{};
    mfx_system_get(s.get(), &i);
    CHECK(i.effects == 4);
    // A system nothing plays any more gives its id back; the document is compiled again when it is asked for.
    const int32_t slot = mfx_world_play(w, fa, 0, 0, 0), fb = mfx_world_compile_document(w, b.get());
    CHECK(mfx_instance_retarget(w, slot, fb) == 1);
    const int32_t again = mfx_world_compile_document(w, a.get());
    CHECK(again >= 0 && again != fb && mfx_world_play(w, again, 0, 0, 0) >= 0);
}

omfx::Document with_pictures(const char* id, std::vector<std::pair<std::string, omfx::Bytes>> pictures) {
    omfx::Document d = omfx::read_text(kSmall);
    d.system.name = id;
    for (auto& [name, bytes] : pictures) d.sprites.push_back({name, std::move(bytes)});
    return d;
}

Document opened(const omfx::Document& d) {
    const omfx::Bytes file = omfx::write(d);
    return {mfx_document_open(reinterpret_cast<const uint8_t*>(file.data()), static_cast<int64_t>(file.size()), nullptr), mfx_document_close};
}

void sprites_come_out_of_documents() {
    // The leaf Stonebreak ships, and one byte more of it: another picture to whoever compares.
    const auto leaf_file = omfx::read_container(omfx::read_container_description(container()), view(read_file(kFixtures / "SB_Leaf_Litter.sbfx")));
    const omfx::Bytes leaf = leaf_file.document.sprites.at(0).bytes;
    omfx::Bytes other = leaf, broken(leaf.begin(), leaf.begin() + 30);
    other.push_back(std::byte{0});
    const Document one = opened(with_pictures("one", {{"a", leaf}, {"b", leaf}})), two = opened(with_pictures("two", {{"b", other}, {"c", broken}}));
    const Sprites s(mfx_sprites_create(8), mfx_sprites_destroy);
    CHECK(mfx_sprites_add_document(s.get(), one.get()) == 2);
    CHECK(mfx_sprites_layer(s.get(), "a") == 0 && mfx_sprites_layer(s.get(), "b") == 1 && mfx_sprites_layer(s.get(), "c") == -1);
    CHECK(std::string(mfx_sprites_problems(s.get())) == "'c' is in no file");
    CHECK(mfx_sprites_add_document(s.get(), two.get()) == 2);
    const std::string problems = mfx_sprites_problems(s.get());
    CHECK(problems.find("'c' cannot be read") != std::string::npos && problems.find("'b' of two is not the picture another FX has") != std::string::npos);
    const Document three = opened(with_pictures("three", {{"c", leaf}}));
    CHECK(mfx_sprites_add_document(s.get(), three.get()) == 3 && mfx_sprites_layer(s.get(), "c") == 2);
    CHECK(std::string(mfx_sprites_problems(s.get())).find("'c'") == std::string::npos);
}

// ---- containers ----------------------------------------------------------------------------------

void what_the_engine_does_not_know_survives() {
    omfx::Document d = omfx::read_text(kSmall);
    const std::string quirky = "{\"tier\":  3, \"tags\" : [ \"a\",\"b\" ] ,\"n\": 1.50 }";
    d.extensions = {{"game:rules", quirky}, {"other:x", "[ ]"}};
    d.foreign_fields = {{"legacy", "[1,2 ,3]"}};
    d.extra["game/data.bin"] = omfx::Bytes(3, std::byte{7});
    const Document from = opened(d);
    for (const char* as : {static_cast<const char*>(nullptr), container().c_str()}) {
        const std::string saved = taken(mfx_document_save(from.get(), as));
        const Document back = open(saved, as);
        CHECK(back != nullptr && taken(mfx_document_save(back.get(), as)) == saved);
        CHECK(taken(mfx_document_save(back.get(), nullptr)) == taken(mfx_document_save(from.get(), nullptr)));
        const auto files = cenda::omformat::read_zip(view(saved));
        const std::string manifest(reinterpret_cast<const char*>(files.at(0).data.data()), files.at(0).data.size());
        CHECK(manifest.find(quirky) != std::string::npos && manifest.find("[1,2 ,3]") != std::string::npos && manifest.find("[ ]") != std::string::npos);
        CHECK(std::any_of(files.begin(), files.end(), [](const auto& f) { return f.name == "game/data.bin" && f.data.size() == 3; }));
    }
}

void containers_are_checked() {
    const std::string file = read_file(kFixtures / "SB_Torch_Fire.sbfx");
    const auto changed = [&](const char* entry, const std::string& from, const std::string& to) {
        auto files = cenda::omformat::read_zip(view(file));
        for (auto& f : files) {
            if (f.name != entry) continue;
            std::string text(reinterpret_cast<const char*>(f.data.data()), f.data.size());
            const size_t at = text.find(from);
            CHECK(at != std::string::npos);
            text.replace(at, from.size(), to);
            const auto b = view(text);
            f.data.assign(b.begin(), b.end());
        }
        const omfx::Bytes zip = cenda::omformat::write_zip(files);
        return open({reinterpret_cast<const char*>(zip.data()), zip.size()}, container().c_str());
    };
    const auto refused = [](const Document& d, const char* why) {
        const bool said = d == nullptr && mfx_last_code() == MFX_ERR_FORMAT && std::string(mfx_last_error()).find(why) != std::string::npos;
        if (!said) std::fprintf(stderr, "expected \"%s\" in \"%s\"\n", why, mfx_last_error());
        CHECK(said);
    };
    refused(changed("system.json", "\"rate\" : ", "\"rate\" : 1"), "checksum mismatch");
    refused(changed("manifest.json", "\"stonebreak.fx\"", "\"openmason.fx\""), "'format' must be \"stonebreak.fx\"");
    refused(changed("manifest.json", "\"version\" : 1", "\"version\" : 9"), "'version' must be 1, not 9");
    refused(changed("manifest.json", "\"engineVersion\" : 2", "\"engineVersion\" : 3"), "newer than this engine reads");
    refused(changed("manifest.json", "stonebreak:torch_fire", "torch_fire"), "must be '<namespace>:<name>'");
    refused(changed("manifest.json", "stonebreak:torch_fire", " "), "'objectId' must be a non-blank string");
    refused(open("PK no", container().c_str()), "damaged .sbfx archive");
    // The checksum covers what is in it, not the manifest: another id is a new name, no damage.
    const Document renamed = changed("manifest.json", "\"fxId\" : \"torch_fire\"", "\"fxId\" : \"candle\"");
    CHECK(renamed != nullptr && std::string(info_of(renamed.get()).id) == "candle");
    CHECK(renamed != nullptr && std::string(info_of(renamed.get()).object_id) == "stonebreak:torch_fire");

    for (const char* bad : {"{", R"({"extension": "sbfx", "manifest": {"a": 1}})", R"({"extension": ".x", "manifest": {}})", R"({"extension": ".x"})",
                            R"({"extension": ".x", "manifest": {"a": "$name"}})", R"({"extension": ".x", "manifest": {"a": [1]}})",
                            R"({"extension": ".x", "manifest": {"extensions": "x"}})"}) {
        CHECK(open(file, bad) == nullptr && mfx_last_code() == MFX_ERR_FORMAT);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--data") {
        const fs::path files = shipped_files();
        if (files.empty()) return std::puts("fx_documents: no checkout of the game, nothing compared"), EXIT_SUCCESS;
        shipped_fx_play_as_they_did(files, 50);
    } else {
        presets_play_as_they_did();
        shipped_fx_play_as_they_did(kFixtures, 5);
        a_text_is_a_document();
        a_document_is_compiled_once();
        sprites_come_out_of_documents();
        what_the_engine_does_not_know_survives();
        containers_are_checked();
    }
    if (recorded::failures == 0) std::puts("fx_documents: ok");
    return recorded::failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
