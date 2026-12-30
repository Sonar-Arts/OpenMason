// The state behind mason/sound.h, shared by the files of src/sound.
#pragma once

#include "mason/sound.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mason::sound {

struct TextHash {
    using is_transparent = void;
    size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
};
template <class V>
using ByName = std::unordered_map<std::string, V, TextHash, std::equal_to<>>;

// Java's ThreadLocalRandom, bit for bit.
class Random {
public:
    static constexpr uint64_t kStep = 0x9e3779b97f4a7c15ull;
    uint64_t state = 0;
    uint64_t step = kStep;

    float unit() { return static_cast<float>(next() >> 8) * 0x1.0p-24f; }
    int32_t below(int32_t bound);

private:
    uint32_t next();
};

struct Entry {  // one sound of an event
    std::string key;
    float volume, pitch_min, pitch_max;
    bool variation;
};
using Asset = ByName<std::vector<Entry>>;

struct Definition {  // an asset whose samples are being brought
    struct Sound {
        std::string event, key, source;
        float volume, pitch_min, pitch_max;
        bool variation;
    };
    std::string name, owner;
    std::vector<Sound> sounds;
    size_t next = 0;
    bool asked = false;  // for the sample of sounds[next]
    Asset asset;
};

struct Delayed {
    double at;
    std::string name;
    float volume, pitch;
};

struct Emitter {
    int32_t id;
    std::string name;
    float x, y, z, interval, volume, timer;
};

struct Playlist {
    struct Track {
        std::string name, path;
        bool asked = false;  // the host was told to load it
    };
    std::vector<Track> tracks;
    size_t next = 0;
};

struct Loop {
    uint64_t voice;
    float gain;
};

int32_t fail(int32_t code, std::string why);

// No exception leaves the C ABI.
template <class R, class F>
R guarded(R failed, F&& body) noexcept {
    try {
        return body();
    } catch (const std::bad_alloc&) {
        return failed;
    } catch (...) {
        return failed;
    }
}

}  // namespace mason::sound

struct msnd_system {
    // Held shared while the mixer is in use outside `mutex` (decoding), exclusively to close it.
    std::shared_mutex gate;
    std::mutex mutex;  // everything below; taken after `gate`

    ca_engine* mixer = nullptr;
    mason::sound::ByName<int32_t> sounds, music;
    mason::sound::ByName<mason::sound::Loop> loops;
    mason::sound::Random random;

    std::deque<std::string> warnings;
    std::unordered_set<std::string, mason::sound::TextHash, std::equal_to<>> warned;  // names not found

    float master = 1, environment = 1, music_volume = 1, low_pass = 0;
    std::array<std::optional<std::pair<float, float>>, CA_BUS_COUNT> sent;  // gain and low-pass each bus has
    std::array<float, 9> listener{0, 0, 0, 0, 0, -1, 0, 1, 0};

    mason::sound::ByName<mason::sound::Asset> assets;
    std::unordered_map<int32_t, mason::sound::Definition> definitions;
    int32_t last_definition = 0;

    std::vector<mason::sound::Delayed> delayed;
    std::vector<mason::sound::Emitter> emitters;
    int32_t last_emitter = 0;

    mason::sound::ByName<mason::sound::Playlist> playlists;
    uint64_t music_voice = 0;
    bool music_on = false;
    std::string scene;  // whose music is on; "" = none

    msnd_tap_fn tap = nullptr;
    void* tap_user = nullptr;

    // All of these want `mutex` held.
    void submit(ca_command* commands, int32_t count);
    void warn(std::string text);
    void warn_missing(std::string_view what, std::string_view name);
    uint64_t play(std::string_view name, int32_t bus, int32_t flags, int32_t priority, float volume, float pitch, float x,
                  float y, float z);
    bool ambient(std::string_view name, float volume, float pitch);
    void stop(uint64_t voice, float fade);
    bool playing(uint64_t voice) const;
    void play_music(std::string_view name);
    void stop_music();
    void apply_bus(int32_t bus, float gain, float low_pass, float ramp);
    void apply_volumes(float ramp);
    void place_listener();
};
