// Mason sound (msnd_*, OpenMason #221). First the recorded session: every operation the Java sound system was given, played
// again here, must submit the same commands to the mixer in the same order, to the bit. Then the rules one by one.

#include "mason/sound.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

constexpr int32_t kRate = 48000;
constexpr float kCentre = 0.70710678f;  // a mono sound in the middle, per channel

using Bytes = std::vector<uint8_t>;

Bytes wav(const std::vector<int16_t>& samples, int channels) {
    Bytes out;
    const auto text = [&](const char* s) { out.insert(out.end(), s, s + 4); };
    const auto number = [&](size_t v, int size) {
        for (int i = 0; i < size; i++) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    const size_t data = samples.size() * 2, frame = static_cast<size_t>(channels) * 2;
    text("RIFF"), number(36 + data, 4), text("WAVE"), text("fmt "), number(16, 4), number(1, 2);
    number(static_cast<size_t>(channels), 2), number(kRate, 4), number(kRate * frame, 4), number(frame, 2), number(16, 2);
    text("data"), number(data, 4);
    for (const int16_t s : samples) number(static_cast<uint16_t>(s), 2);
    return out;
}

Bytes constant(int frames, int channels, int16_t value = 1000) {
    return wav(std::vector<int16_t>(static_cast<size_t>(frames * channels), value), channels);
}

const Bytes kNotAudio = {'n', 'o', 't', ' ', 'a', 'u', 'd', 'i', 'o'};

int32_t load(msnd_system* s, const char* name, const Bytes& bytes, int32_t kind = MSND_SOUND) {
    return msnd_load(s, name, kind, bytes.data(), static_cast<int64_t>(bytes.size()));
}

float real(const std::string& hex) {
    const auto bits = static_cast<uint32_t>(std::stoul(hex, nullptr, 16));
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
double real64(const std::string& hex) {
    const uint64_t bits = std::stoull(hex, nullptr, 16);
    double d;
    std::memcpy(&d, &bits, 8);
    return d;
}
std::string bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    char out[16];
    std::snprintf(out, sizeof out, "%x", b);
    return out;
}

// ---- the recorded session ----------------------------------------------------------------------------------------------

struct Replay {
    msnd_system* s = msnd_create();
    std::vector<std::string> got;  // what this system answers, in the lines of the recording
    std::map<int, msnd_stride> walkers;

    static void tapped(void* self, const ca_command* commands, int32_t count) {
        for (int32_t i = 0; i < count; i++) {
            const ca_command& c = commands[i];
            std::ostringstream line;
            line << "> " << c.kind << ' ' << c.sound << ' ' << c.bus << ' ' << c.flags << ' ' << c.priority << ' ' << c.voice;
            for (const float f : c.f) line << ' ' << bits(f);
            static_cast<Replay*>(self)->got.push_back(line.str());
        }
    }

    Replay() { msnd_tap(s, tapped, this); }
    ~Replay() { msnd_destroy(s); }
    Replay(const Replay&) = delete;
    Replay& operator=(const Replay&) = delete;

    void answer(const std::string& text) { got.push_back("= " + text); }
    void answer(int64_t value) { answer(std::to_string(value)); }

    void define(const std::vector<std::string>& a, const std::vector<std::vector<std::string>>& defs) {
        std::vector<msnd_sound> sounds;
        for (const auto& d : defs) {
            msnd_sound sound{};
            sound.event = d[1].c_str();
            const bool file = d[2] == "file";
            sound.file = file ? d[3].c_str() : nullptr;
            sound.resource = file ? nullptr : d[3].c_str();
            sound.checksum = d[4] == "-" ? " " : d[4].c_str();
            sound.volume = real(d[5]);
            sound.pitch_min = real(d[6]);
            sound.pitch_max = real(d[7]);
            sound.variation = d[8] == "1";
            sounds.push_back(sound);
        }
        const int32_t id = msnd_define(s, a[1].c_str(), a[2].c_str(), sounds.data(), static_cast<int32_t>(sounds.size()));
        CHECK(id > 0);
        for (int32_t i; (i = msnd_define_next(s, id)) >= 0;) {
            const auto& d = defs[static_cast<size_t>(i)];
            got.push_back("wants " + d[3]);
            if (d[3].find("missing") != std::string::npos) continue;
            const Bytes bytes = d[3].find("broken") != std::string::npos ? kNotAudio : constant(d[2] == "file" ? 2400 : 4800, 1);
            msnd_define_sample(s, id, bytes.data(), static_cast<int64_t>(bytes.size()));
        }
    }

    void scene(const char* scene) {
        const char *name = nullptr, *path = nullptr;
        while (msnd_music_update(s, scene, &name, &path) == 1) {
            got.push_back(std::string("wants ") + name + " " + path);
            CHECK(load(s, name, constant(std::string(name) == "m2" ? 4800 : 9600, 2), MSND_MUSIC) == MSND_OK);
        }
        const char* on = msnd_music_scene(s);
        answer(on == nullptr ? "-" : on);
    }

    void run(const std::vector<std::string>& a) {
        const std::string& op = a[0];
        const auto f = [&](size_t i) { return real(a[i]); };
        const auto n = [&](size_t i) { return static_cast<int32_t>(std::stol(a[i])); };
        if (op == "open") CHECK(msnd_open(s, CA_DEVICE_OFFLINE, n(1)) == MSND_OK);
        else if (op == "close") msnd_close(s);
        else if (op == "seed") msnd_seed(s, std::stoull(a[1], nullptr, 16), std::stoull(a[2], nullptr, 16));
        else if (op == "load") CHECK(load(s, a[1].c_str(), constant(n(2), 1)) == MSND_OK);
        else if (op == "music") CHECK(load(s, a[1].c_str(), constant(n(2), 2), MSND_MUSIC) == MSND_OK);
        else if (op == "playlist") {
            std::vector<msnd_track> tracks;
            for (size_t i = 3; i < a.size(); i += 2) tracks.push_back({a[i].c_str(), a[i + 1].c_str()});
            CHECK(msnd_music_playlist(s, a[1].c_str(), tracks.data(), n(2)) == MSND_OK);
        } else if (op == "play2d") msnd_play(s, a[1].c_str(), MSND_BUS_SFX, 0, 0, f(2), f(3), 0, 0, 0);
        else if (op == "play3d") msnd_play(s, a[1].c_str(), MSND_BUS_SFX, MSND_SPATIAL, 0, f(2), f(3), f(4), f(5), f(6));
        else if (op == "play")
            answer(static_cast<int64_t>(msnd_play(s, a[1].c_str(), n(2), (n(5) ? MSND_SPATIAL : 0) | (n(6) ? MSND_LOOP : 0), n(7),
                                                  f(3), f(4), f(8), f(9), f(10))));
        else if (op == "stop") msnd_stop(s, std::stoull(a[1]), f(2));
        else if (op == "event")
            answer(msnd_play_event(s, a[1].c_str(), a[2].c_str(), n(3) ? MSND_SPATIAL : 0, f(4), f(5), f(6), f(7)));
        else if (op == "loop") msnd_loop(s, a[1].c_str(), f(2));
        else if (op == "delay") answer(msnd_delay(s, real64(a[1]), real64(a[2]), 0.4, a[3].c_str(), f(4), f(5)));
        else if (op == "due") answer(msnd_delay_due(s, real64(a[1])));
        else if (op == "thunderclear") msnd_delay_clear(s);
        else if (op == "walker") {
            const float length = msnd_stride_length(f(2));
            answer(bits(length));
            msnd_stride_init(&walkers[n(1)], length);
        } else if (op == "stepvolume") answer(bits(msnd_stride_volume(f(1))));
        else if (op == "walk") answer(msnd_stride_update(&walkers[n(1)], f(2), f(3), n(4), n(5)));
        else if (op == "walkreset") msnd_stride_init(&walkers[n(1)], walkers[n(1)].length);
        else if (op == "master") msnd_set_volume(s, MSND_VOLUME_MASTER, f(1)), answer(bits(msnd_volume(s, MSND_VOLUME_MASTER)));
        else if (op == "musicvolume")
            msnd_set_volume(s, MSND_VOLUME_MUSIC, f(1)), answer(bits(msnd_volume(s, MSND_VOLUME_MUSIC)));
        else if (op == "environment")
            msnd_set_volume(s, MSND_VOLUME_ENVIRONMENT, f(1)), msnd_set_volume(s, MSND_VOLUME_LOW_PASS, f(2));
        else if (op == "listener") {
            float placement[9];
            for (size_t i = 0; i < 9; i++) placement[i] = f(i + 1);
            msnd_listener(s, placement);
        } else if (op == "musicon") msnd_music_enable(s, n(1));
        else if (op == "scene") scene(a[1] == "-" ? nullptr : a[1].c_str());
        else if (op == "playmusic") msnd_music_play(s, a[1].c_str());
        else if (op == "stopmusic") msnd_music_stop(s);
        else if (op == "musicplaying") answer(msnd_music_playing(s));
        else if (op == "emitter") CHECK(msnd_emitter_add(s, a[1].c_str(), f(2), f(3), f(4), f(5), f(6)) > 0);
        else if (op == "emitters") msnd_emitters_update(s, f(1), real64(a[2]), real64(a[3]), real64(a[4]));
        else if (op == "render") {
            std::vector<float> out(static_cast<size_t>(n(1)) * 2);
            CHECK(msnd_render(s, out.data(), n(1)) == MSND_OK);
            msnd_update(s);
        } else {
            std::fprintf(stderr, "unknown operation: %s\n", op.c_str());
            ++failures;
        }
    }
};

std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> out;
    for (std::string word; in >> word;) out.push_back(word);
    return out;
}

void test_recorded_session() {
    std::ifstream file(std::string(MASON_SOUND_FIXTURES) + "/session.txt");
    std::vector<std::string> lines;
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();  // a Windows checkout
        if (!line.empty() && line[0] != '#') lines.push_back(line);
    }
    CHECK(lines.size() > 4000);

    Replay replay;
    int commands = 0;
    for (size_t at = 0; at < lines.size();) {
        const size_t first = at;
        const auto op = words(lines[at++]);
        std::vector<std::vector<std::string>> defs;
        for (; at < lines.size() && lines[at].starts_with("def "); at++) defs.push_back(words(lines[at]));
        std::vector<std::string> expected;
        for (; at < lines.size() && (lines[at][0] == '>' || lines[at][0] == '=' || lines[at].starts_with("wants ")); at++)
            expected.push_back(lines[at]);
        replay.got.clear();
        if (op[0] == "define") replay.define(op, defs);
        else replay.run(op);
        for (const auto& line : expected) commands += line[0] == '>';
        if (replay.got == expected) continue;
        std::fprintf(stderr, "session line %zu differs: %s\n", first, lines[first].c_str());
        for (const auto& line : expected) std::fprintf(stderr, "  java   %s\n", line.c_str());
        for (const auto& line : replay.got) std::fprintf(stderr, "  native %s\n", line.c_str());
        ++failures;
        return;  // everything after it would differ too
    }
    CHECK(commands == 845);
}

// ---- the rules -----------------------------------------------------------------------------------------------------------

struct Offline {
    msnd_system* s = msnd_create();
    std::vector<ca_command> commands;

    Offline() {
        CHECK(msnd_open(s, CA_DEVICE_OFFLINE, kRate) == MSND_OK);
        msnd_tap(s, [](void* self, const ca_command* c, int32_t n) {
            auto& list = static_cast<Offline*>(self)->commands;
            list.insert(list.end(), c, c + n);
        }, this);
    }
    ~Offline() { msnd_destroy(s); }
    Offline(const Offline&) = delete;
    Offline& operator=(const Offline&) = delete;

    std::vector<float> render(int frames) {
        std::vector<float> out(static_cast<size_t>(frames) * 2);
        CHECK(msnd_render(s, out.data(), frames) == MSND_OK);
        return out;
    }
    std::vector<std::string> warnings() {
        std::vector<std::string> out;
        CHECK(msnd_update(s) >= 0);
        char line[256];
        while (msnd_warning(s, line, sizeof line) == 1) out.emplace_back(line);
        return out;
    }
};

bool near(float a, float b, float within = 2e-3f) { return std::abs(a - b) <= within; }

// The volumes are heard at once in what already plays; the low-pass muffles effects.
void test_volumes_are_live() {
    Offline o;
    load(o.s, "hum", constant(kRate, 1, 16384));
    msnd_loop(o.s, "hum", 1);
    o.render(512);
    msnd_set_volume(o.s, MSND_VOLUME_MASTER, 0.5f);
    msnd_set_volume(o.s, MSND_VOLUME_ENVIRONMENT, 0.5f);
    auto out = o.render(kRate / 10);
    CHECK(near(out[out.size() - 2], 0.5f * 0.25f * kCentre));
    msnd_loop(o.s, "hum", 0);
    out = o.render(kRate / 10);
    CHECK(near(out[out.size() - 2], 0));
    msnd_loop(o.s, "hum", 1);
    out = o.render(kRate / 10);
    CHECK(near(out[out.size() - 2], 0.5f * 0.25f * kCentre));

    o.commands.clear();
    for (int i = 0; i < 3; i++) msnd_set_volume(o.s, MSND_VOLUME_MASTER, 0.5f);
    msnd_set_volume(o.s, MSND_VOLUME_MASTER, NAN);
    CHECK(o.commands.empty());  // nothing changed, nothing sent

    std::vector<int16_t> hiss(kRate);
    for (size_t i = 0; i < hiss.size(); i++) hiss[i] = i % 2 == 0 ? 16384 : -16384;
    Offline water;
    load(water.s, "hiss", wav(hiss, 1));
    msnd_set_volume(water.s, MSND_VOLUME_LOW_PASS, 400);
    msnd_loop(water.s, "hiss", 1);
    out = water.render(kRate / 10);
    CHECK(std::abs(out[out.size() - 2]) < 0.05f);
}

void test_ambience_outranks_effects() {
    Offline o;
    load(o.s, "thunder", constant(kRate, 1));
    load(o.s, "step", constant(kRate, 1));
    std::vector<uint64_t> voices;
    for (int i = 0; i < 128; i++) voices.push_back(msnd_play(o.s, "step", MSND_BUS_SFX, 0, 0, 1, 1, 0, 0, 0));
    o.render(256);
    CHECK(msnd_ambient(o.s, "thunder", 0.1f, 1) == 1);
    o.render(256);
    int left = 0;
    for (const uint64_t voice : voices) left += msnd_is_playing(o.s, voice);
    CHECK(left == 127);
    CHECK(msnd_is_playing(o.s, voices.back() + 1) == 1);
}

// What is wrong is said once per name, and again only after the name was loaded meanwhile.
void test_warnings() {
    Offline o;
    for (int i = 0; i < 5; i++) CHECK(msnd_play(o.s, "nope", MSND_BUS_SFX, 0, 0, 1, 1, 0, 0, 0) == 0);
    CHECK(msnd_ambient(o.s, "nope", 1, 1) == 0);
    msnd_loop(o.s, "nope", 1);
    msnd_music_play(o.s, "nope");
    CHECK((o.warnings() == std::vector<std::string>{"Sound not found: nope", "Music track not found: nope"}));
    CHECK(o.warnings().empty());
    CHECK(o.commands.empty());
    CHECK(load(o.s, "bad", kNotAudio) == MSND_ERR_DATA);
    CHECK(std::strlen(msnd_last_error()) > 0);
    CHECK(msnd_is_loaded(o.s, "bad", MSND_SOUND) == 0);
    char tiny[6];
    msnd_play(o.s, "again", MSND_BUS_SFX, 0, 0, 1, 1, 0, 0, 0);
    CHECK(msnd_warning(o.s, tiny, sizeof tiny) == 1 && std::string(tiny) == "Sound");
}

void test_assets() {
    Offline o;
    msnd_sound sounds[2]{};
    sounds[0] = {"step", nullptr, nullptr, "/a.wav", 1, 0.9f, 1.1f, 1, 0};
    sounds[1] = {"step", "x.wav", "  ", nullptr, 1, 2, 3, 0, 0};
    CHECK(msnd_play_event(o.s, "block/a", "step", 0, 0, 0, 0, 1) == MSND_UNKNOWN);
    int32_t id = msnd_define(o.s, "block/a", "sb:a", sounds, 2);
    CHECK(msnd_play_event(o.s, "block/a", "step", 0, 0, 0, 0, 1) == MSND_UNKNOWN);  // still being brought
    const Bytes sample = constant(480, 1);
    const auto length = static_cast<int64_t>(sample.size());
    CHECK(msnd_define_sample(o.s, id, sample.data(), length) == MSND_ERR_ARG);  // not asked yet
    CHECK(msnd_define_next(o.s, id) == 0);
    CHECK(msnd_define_sample(o.s, id, sample.data(), length) == MSND_OK);
    CHECK(msnd_define_next(o.s, id) == 1);
    CHECK(msnd_define_sample(o.s, id, sample.data(), length) == MSND_OK);
    CHECK(msnd_define_next(o.s, id) == -1);
    CHECK(msnd_define_next(o.s, id) == -1);
    CHECK(msnd_is_loaded(o.s, "res:/a.wav", MSND_SOUND) == 1);
    CHECK(msnd_is_loaded(o.s, "snd:sb:a/x.wav", MSND_SOUND) == 1);

    int natural = 0;
    float low = 9, high = 0;
    for (int i = 0; i < 400; i++) {
        o.commands.clear();
        CHECK(msnd_play_event(o.s, "block/a", "step", 0, 5, 6, 7, 0.5f) == 1);
        CHECK(o.commands.size() == 1 && o.commands[0].f[0] == 0.5f && o.commands[0].f[2] == 0);
        const float pitch = o.commands[0].f[1];
        if (o.commands[0].sound == 2) natural += pitch == 1.0f;
        else low = std::min(low, pitch), high = std::max(high, pitch);
    }
    CHECK(natural > 100 && natural < 300);
    CHECK(low >= 0.9f && high <= 1.1f && high - low > 0.1f);

    // A sample another asset has is not asked for again.
    id = msnd_define(o.s, "block/b", "sb:b", sounds, 1);
    CHECK(msnd_define_next(o.s, id) == -1);
    CHECK(msnd_play_event(o.s, "block/b", "break", 0, 0, 0, 0, 1) == 0);
    msnd_forget(o.s, "block/");
    CHECK(msnd_play_event(o.s, "block/b", "step", 0, 0, 0, 0, 1) == MSND_UNKNOWN);
    sounds[0].file = "both";
    CHECK(msnd_define(o.s, "x", "x", sounds, 1) == MSND_ERR_ARG);
}

void test_music() {
    Offline o;
    const msnd_track menu[] = {{"m1", "/m1"}, {"m2", "/m2"}};
    CHECK(msnd_music_playlist(o.s, "menu", menu, 2) == MSND_OK);
    const char *name = nullptr, *path = nullptr;
    CHECK(msnd_music_update(o.s, "menu", &name, &path) == 0);  // off until switched on
    CHECK(msnd_music_scene(o.s) == nullptr);
    msnd_music_enable(o.s, 1);
    CHECK(msnd_music_preload(o.s, "menu", &name, &path) == 1 && std::string(path) == "/m1");
    load(o.s, name, constant(2400, 2), MSND_MUSIC);
    CHECK(msnd_music_update(o.s, "menu", &name, &path) == 1 && std::string(name) == "m2");
    CHECK(msnd_music_update(o.s, "menu", &name, &path) == 0);  // m2 did not come: m1 plays, m2 is passed over
    CHECK(msnd_music_playing(o.s) == 1);
    o.render(3000);
    CHECK(msnd_music_playing(o.s) == 0);
    msnd_music_update(o.s, "menu", &name, &path);
    CHECK(msnd_music_playing(o.s) == 0);
    msnd_music_update(o.s, "menu", &name, &path);
    CHECK(msnd_music_playing(o.s) == 1);
    msnd_music_update(o.s, nullptr, &name, &path);
    o.render(kRate / 2);
    CHECK(msnd_music_playing(o.s) == 0);
}

// Without a mixer nothing happens and nothing is kept for later; a mixer opened again starts empty.
void test_silence() {
    msnd_system* s = msnd_create();
    const Bytes sample = constant(16, 1);
    CHECK(msnd_is_open(s) == 0);
    CHECK(load(s, "x", sample) == MSND_ERR_CLOSED);
    CHECK(msnd_play(s, "x", MSND_BUS_SFX, 0, 0, 1, 1, 0, 0, 0) == 0);
    CHECK(msnd_play_event(s, "x", "step", 0, 0, 0, 0, 1) == 0);
    CHECK(msnd_define(s, "x", "x", nullptr, 0) == MSND_ERR_CLOSED);
    msnd_loop(s, "x", 1);
    msnd_music_play(s, "x");
    CHECK(msnd_delay(s, 0, 0, 0, "x", 1, 1) == 0);
    msnd_set_volume(s, MSND_VOLUME_MASTER, 0.25f);
    float out[2];
    CHECK(msnd_render(s, out, 1) == MSND_ERR_CLOSED);
    CHECK(msnd_update(s) == 0);  // silence is no fault
    CHECK(msnd_open(s, CA_DEVICE_OFFLINE, 0) == MSND_ERR_DEVICE);
    CHECK(msnd_open(s, CA_DEVICE_OFFLINE, kRate) == MSND_OK);
    CHECK(msnd_open(s, CA_DEVICE_OFFLINE, kRate) == MSND_OK);
    CHECK(msnd_volume(s, MSND_VOLUME_MASTER) == 0.25f);
    CHECK(load(s, "x", sample) == MSND_OK);
    char text[512];
    CHECK(msnd_summary(s, text, sizeof text) > 0);
    CHECK(std::string(text).find("48000 Hz 'offline'") == 0 && std::string(text).find("(1): x") != std::string::npos);
    msnd_close(s);
    msnd_close(s);
    CHECK(msnd_open(s, CA_DEVICE_OFFLINE, kRate) == MSND_OK);
    CHECK(msnd_is_loaded(s, "x", MSND_SOUND) == 0);
    msnd_destroy(s);
    msnd_destroy(nullptr);
    CHECK(msnd_play(nullptr, "x", 0, 0, 0, 1, 1, 0, 0, 0) == 0);
}

void test_emitters() {
    Offline o;
    load(o.s, "ping", constant(480, 1));
    const int32_t a = msnd_emitter_add(o.s, "ping", 1025, 2, 3, 0.5f, 0.8f);
    CHECK(msnd_emitter_add(o.s, "ping", 4, 5, 6, 99, 1) != a);
    float at[3];
    CHECK(msnd_emitters(o.s, at, 1) == 2 && at[0] == 1025 && at[2] == 3);
    o.commands.clear();
    for (int i = 0; i < 4; i++) msnd_emitters_update(o.s, 0.25f, 1024, 0, 0);
    CHECK(o.commands.size() == 2 && o.commands[0].f[2] == 1 && o.commands[0].flags == MSND_SPATIAL);
    CHECK(msnd_emitter_remove(o.s, a) == 1 && msnd_emitter_remove(o.s, a) == 0);
}

// Plays, loads and volumes from several threads while the system is closed under them.
void test_threads() {
    msnd_system* s = msnd_create();
    std::atomic<bool> done = false;
    std::vector<std::thread> threads;
    CHECK(msnd_open(s, CA_DEVICE_OFFLINE, kRate) == MSND_OK);
    for (int t = 0; t < 3; t++)
        threads.emplace_back([&, t] {
            const Bytes sample = constant(64, 1);
            while (!done) {
                if (t == 0) load(s, "x", sample);
                msnd_play(s, "x", MSND_BUS_SFX, 0, 0, 1, 1, 0, 0, 0);
                msnd_loop(s, "x", 0.5f);
                msnd_set_volume(s, MSND_VOLUME_MASTER, t == 0 ? 0.5f : 1);
            }
        });
    std::vector<float> out(512);
    for (int i = 0; i < 200; i++) {
        if (i % 20 == 19) msnd_close(s), msnd_open(s, CA_DEVICE_OFFLINE, kRate);
        msnd_render(s, out.data(), 256);
        msnd_update(s);
    }
    done = true;
    for (auto& thread : threads) thread.join();
    msnd_destroy(s);
}

}  // namespace

int main() {
    CHECK(msnd_abi_version() == MSND_ABI_VERSION);
    test_recorded_session();
    test_volumes_are_live();
    test_ambience_outranks_effects();
    test_warnings();
    test_assets();
    test_music();
    test_silence();
    test_emitters();
    test_threads();
    if (failures == 0) std::puts("sound: all checks passed");
    return failures == 0 ? 0 : 1;
}
