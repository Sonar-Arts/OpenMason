// Sounds by name, volumes, the listener (mason/sound.h).

#include "system.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace {

using mason::sound::fail;
using mason::sound::guarded;

constexpr int32_t kVoices = 128;
constexpr int32_t kAmbientPriority = 1;  // thunder outranks effects when voices run out
constexpr float kVolumeRamp = 0.05f;     // long enough not to click, short enough to feel instant
constexpr float kMusicFade = 0.15f;
constexpr size_t kWarnings = 64;

thread_local std::string t_error;

float audible(float volume) { return std::isnan(volume) ? 0.0f : std::max(0.0f, volume); }

ca_command command(int32_t kind) {
    ca_command c{};
    c.kind = kind;
    return c;
}

int32_t text_out(const std::string& text, char* out, int32_t capacity) {
    if (out != nullptr && capacity > 0) {
        const size_t n = std::min(text.size(), static_cast<size_t>(capacity) - 1);
        std::memcpy(out, text.data(), n);
        out[n] = 0;
    }
    return static_cast<int32_t>(text.size());
}

std::string names_of(const mason::sound::ByName<int32_t>& table) {
    std::vector<std::string> names;
    for (const auto& entry : table) names.push_back(entry.first);
    std::sort(names.begin(), names.end());
    std::string text = "(" + std::to_string(names.size()) + "):";
    for (const auto& name : names) text += " " + name;
    return text;
}

}  // namespace

namespace mason::sound {

int32_t fail(int32_t code, std::string why) {
    t_error = std::move(why);
    return code;
}

uint32_t Random::next() {
    state += step;
    uint64_t z = (state ^ (state >> 33)) * 0xff51afd7ed558ccdull;
    z = (z ^ (z >> 33)) * 0xc4ceb9fe1a85ec53ull;
    return static_cast<uint32_t>(z >> 32);
}

int32_t Random::below(int32_t bound) {
    const auto limit = static_cast<uint32_t>(bound);
    uint32_t bits = next() >> 1;
    if ((limit & (limit - 1)) == 0) return static_cast<int32_t>((uint64_t{limit} * bits) >> 31);
    // The last, incomplete run of numbers is drawn again.
    while (bits - bits % limit + (limit - 1) > 0x7fffffffu) bits = next() >> 1;
    return static_cast<int32_t>(bits % limit);
}

}  // namespace mason::sound

void msnd_system::submit(ca_command* commands, int32_t count) {
    if (mixer == nullptr) return;
    ca_submit(mixer, commands, count);
    if (tap != nullptr) tap(tap_user, commands, count);
}

void msnd_system::warn(std::string text) {
    if (warnings.size() < kWarnings) warnings.push_back(std::move(text));
}

void msnd_system::warn_missing(std::string_view what, std::string_view name) {
    std::string text = std::string(what) + " not found: " + std::string(name);
    if (warned.insert(text).second) warn(std::move(text));
}

uint64_t msnd_system::play(std::string_view name, int32_t bus, int32_t flags, int32_t priority, float volume, float pitch,
                           float x, float y, float z) {
    if (mixer == nullptr) return 0;
    const auto sound = sounds.find(name);
    if (sound == sounds.end()) {
        warn_missing("Sound", name);
        return 0;
    }
    ca_command c = command(CA_CMD_PLAY);
    c.sound = sound->second;
    c.bus = bus;
    c.flags = flags;
    c.priority = priority;
    c.f[0] = audible(volume);
    c.f[1] = pitch;
    c.f[2] = x;
    c.f[3] = y;
    c.f[4] = z;
    submit(&c, 1);
    return c.voice;
}

bool msnd_system::ambient(std::string_view name, float volume, float pitch) {
    return play(name, MSND_BUS_AMBIENT, 0, kAmbientPriority, volume, pitch, 0, 0, 0) != 0;
}

void msnd_system::stop(uint64_t voice, float fade) {
    if (voice == 0) return;
    ca_command c = command(CA_CMD_STOP);
    c.voice = voice;
    c.f[0] = fade;
    submit(&c, 1);
}

bool msnd_system::playing(uint64_t voice) const {
    return mixer != nullptr && voice != 0 && ca_voice_state(mixer, voice) != CA_VOICE_DONE;
}

void msnd_system::play_music(std::string_view name) {
    if (mixer == nullptr) return;
    const auto track = music.find(name);
    if (track == music.end()) {
        warn_missing("Music track", name);
        return;
    }
    std::array<ca_command, 2> batch{command(CA_CMD_STOP), command(CA_CMD_PLAY)};
    batch[0].voice = music_voice;
    batch[0].f[0] = kMusicFade;
    batch[1].sound = track->second;
    batch[1].bus = MSND_BUS_MUSIC;
    batch[1].f[0] = 1;
    batch[1].f[1] = 1;
    if (music_voice != 0) submit(batch.data(), 2);
    else submit(&batch[1], 1);
    music_voice = batch[1].voice;
}

void msnd_system::stop_music() { stop(std::exchange(music_voice, 0), kMusicFade); }

void msnd_system::apply_bus(int32_t bus, float gain, float cutoff, float ramp) {
    if (mixer == nullptr) return;
    auto& has = sent[static_cast<size_t>(bus)];
    const std::pair wanted{gain, cutoff};
    if (has == wanted) return;
    has = wanted;
    ca_command c = command(CA_CMD_BUS);
    c.bus = bus;
    c.f[0] = gain;
    c.f[1] = cutoff;
    c.f[2] = ramp;
    submit(&c, 1);
}

void msnd_system::apply_volumes(float ramp) {
    apply_bus(MSND_BUS_MASTER, master * environment, 0, ramp);
    apply_bus(MSND_BUS_MUSIC, music_volume, 0, ramp);
    apply_bus(MSND_BUS_SFX, 1, low_pass, ramp);
    apply_bus(MSND_BUS_AMBIENT, 1, low_pass, ramp);
}

void msnd_system::place_listener() {
    ca_command c = command(CA_CMD_LISTENER);
    std::copy(listener.begin(), listener.end(), c.f);
    submit(&c, 1);
}

extern "C" {

int32_t msnd_abi_version(void) { return MSND_ABI_VERSION; }

const char* msnd_last_error(void) { return t_error.c_str(); }

msnd_system* msnd_create(void) {
    return guarded<msnd_system*>(nullptr, [] {
        auto system = std::make_unique<msnd_system>();
        std::random_device device;
        const auto clock = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        system->random.state = (uint64_t{device()} << 32 | device()) ^ clock;
        return system.release();
    });
}

void msnd_destroy(msnd_system* s) {
    msnd_close(s);
    delete s;
}

int32_t msnd_open(msnd_system* s, int32_t device_mode, int32_t sample_rate) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::unique_lock gate(s->gate);
        const std::lock_guard lock(s->mutex);
        if (s->mixer != nullptr) return int32_t{MSND_OK};
        s->mixer = ca_engine_create(device_mode, sample_rate, kVoices);
        if (s->mixer == nullptr) return fail(MSND_ERR_DEVICE, ca_last_error());
        s->apply_volumes(0);
        s->place_listener();
        return int32_t{MSND_OK};
    });
}

void msnd_close(msnd_system* s) {
    if (s == nullptr) return;
    const std::unique_lock gate(s->gate);
    const std::lock_guard lock(s->mutex);
    ca_engine* mixer = std::exchange(s->mixer, nullptr);
    s->sounds.clear();
    s->music.clear();
    s->loops.clear();
    s->assets.clear();
    s->definitions.clear();
    s->delayed.clear();
    s->sent.fill(std::nullopt);
    s->music_voice = 0;
    for (auto& [scene, list] : s->playlists)
        for (auto& track : list.tracks) track.asked = false;
    if (mixer != nullptr) ca_engine_destroy(mixer);
}

int32_t msnd_is_open(msnd_system* s) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    return s->mixer != nullptr;
}

int32_t msnd_update(msnd_system* s) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    if (s->mixer != nullptr) ca_update(s->mixer);
    return static_cast<int32_t>(s->warnings.size());
}

int32_t msnd_warning(msnd_system* s, char* out, int32_t capacity) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    if (s->warnings.empty()) return 0;
    text_out(s->warnings.front(), out, capacity);
    s->warnings.pop_front();
    return 1;
}

int32_t msnd_summary(msnd_system* s, char* out, int32_t capacity) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        if (s->mixer == nullptr) return fail(MSND_ERR_CLOSED, "not open");
        std::array<int64_t, CA_STAT_COUNT> v{};
        ca_stats(s->mixer, v.data(), CA_STAT_COUNT);
        const auto n = [&](int stat) { return static_cast<long long>(v[static_cast<size_t>(stat)]); };
        std::array<char, 512> line{};
        std::snprintf(line.data(), line.size(),
                      "' | voices %lld (peak %lld, stolen %lld, dropped %lld) | sounds %lld (%.1f MiB) | "
                      "streams %lld (underruns %lld) | mix %.2f ms (max %.2f)",
                      n(CA_STAT_VOICES_ACTIVE), n(CA_STAT_VOICES_PEAK), n(CA_STAT_VOICES_STOLEN), n(CA_STAT_PLAYS_DROPPED),
                      n(CA_STAT_SOUNDS), static_cast<double>(n(CA_STAT_SOUND_BYTES)) / (1024.0 * 1024.0), n(CA_STAT_STREAMS),
                      n(CA_STAT_STREAM_UNDERRUNS), static_cast<double>(n(CA_STAT_MIX_NANOS_LAST)) / 1e6,
                      static_cast<double>(n(CA_STAT_MIX_NANOS_MAX)) / 1e6);
        return text_out(std::to_string(n(CA_STAT_SAMPLE_RATE)) + " Hz '" + ca_engine_device_name(s->mixer) + line.data() +
                            "\nLoaded sounds " + names_of(s->sounds) + "\nLoaded music " + names_of(s->music),
                        out, capacity);
    });
}

int32_t msnd_load(msnd_system* s, const char* name, int32_t kind, const void* bytes, int64_t length) {
    if (s == nullptr || name == nullptr || bytes == nullptr || length < 0 || (kind != MSND_SOUND && kind != MSND_MUSIC))
        return fail(MSND_ERR_ARG, "no name or no bytes");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::shared_lock gate(s->gate);  // the mixer stays while this thread decodes; others go on playing
        ca_engine* mixer = nullptr;
        {
            const std::lock_guard lock(s->mutex);
            mixer = s->mixer;
        }
        if (mixer == nullptr) return fail(MSND_ERR_CLOSED, "not open");
        const int32_t sound = ca_sound_load(mixer, bytes, length, kind == MSND_MUSIC ? CA_LOAD_STREAM : 0);
        if (sound <= 0) return fail(MSND_ERR_DATA, ca_last_error());
        const std::lock_guard lock(s->mutex);
        auto& table = kind == MSND_MUSIC ? s->music : s->sounds;
        int32_t& has = table[name];
        if (has != 0) ca_sound_free(mixer, has);
        has = sound;
        s->warned.erase((kind == MSND_MUSIC ? "Music track not found: " : "Sound not found: ") + std::string(name));
        return int32_t{MSND_OK};
    });
}

int32_t msnd_is_loaded(msnd_system* s, const char* name, int32_t kind) {
    if (s == nullptr || name == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    return (kind == MSND_MUSIC ? s->music : s->sounds).contains(std::string_view(name));
}

uint64_t msnd_play(msnd_system* s, const char* name, int32_t bus, int32_t flags, int32_t priority, float volume,
                   float pitch, float x, float y, float z) {
    if (s == nullptr || name == nullptr || bus < 0 || bus >= CA_BUS_COUNT) return 0;
    return guarded<uint64_t>(0, [&] {
        const std::lock_guard lock(s->mutex);
        return s->play(name, bus, flags, priority, volume, pitch, x, y, z);
    });
}

int32_t msnd_stop(msnd_system* s, uint64_t voice, float fade) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    s->stop(voice, fade);
    return MSND_OK;
}

int32_t msnd_is_playing(msnd_system* s, uint64_t voice) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    return s->playing(voice);
}

int32_t msnd_loop(msnd_system* s, const char* name, float volume) {
    if (s == nullptr || name == nullptr) return fail(MSND_ERR_ARG, "no name");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        const float gain = audible(volume);
        auto loop = s->loops.find(std::string_view(name));
        if (loop != s->loops.end() && !s->playing(loop->second.voice)) {
            s->loops.erase(loop);
            loop = s->loops.end();
        }
        if (loop == s->loops.end()) {
            if (gain <= 0) return int32_t{MSND_OK};
            const uint64_t voice = s->play(name, MSND_BUS_AMBIENT, MSND_LOOP, kAmbientPriority, gain, 1, 0, 0, 0);
            if (voice != 0) s->loops.emplace(name, mason::sound::Loop{voice, gain});
        } else if (loop->second.gain != gain) {
            loop->second.gain = gain;
            ca_command c = command(CA_CMD_VOICE_GAIN);
            c.voice = loop->second.voice;
            c.f[0] = gain;
            c.f[1] = kVolumeRamp;
            s->submit(&c, 1);
        }
        return int32_t{MSND_OK};
    });
}

int32_t msnd_ambient(msnd_system* s, const char* name, float volume, float pitch) {
    if (s == nullptr || name == nullptr) return 0;
    return guarded<int32_t>(0, [&] {
        const std::lock_guard lock(s->mutex);
        return static_cast<int32_t>(s->ambient(name, volume, pitch));
    });
}

int32_t msnd_listener(msnd_system* s, const float* placement) {
    if (s == nullptr || placement == nullptr) return fail(MSND_ERR_ARG, "no placement");
    const std::lock_guard lock(s->mutex);
    std::copy_n(placement, s->listener.size(), s->listener.begin());
    s->place_listener();
    return MSND_OK;
}

int32_t msnd_set_volume(msnd_system* s, int32_t which, float value) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    if (std::isnan(value)) return MSND_OK;  // one gain that is not a number would silence a bus for good
    const std::lock_guard lock(s->mutex);
    const float unit = std::max(0.0f, std::min(1.0f, value));
    switch (which) {
        case MSND_VOLUME_MASTER: s->master = unit; break;
        case MSND_VOLUME_ENVIRONMENT: s->environment = unit; break;
        case MSND_VOLUME_MUSIC: s->music_volume = unit; break;
        case MSND_VOLUME_LOW_PASS: s->low_pass = std::max(0.0f, value); break;
        default: return fail(MSND_ERR_ARG, "no such volume");
    }
    s->apply_volumes(kVolumeRamp);
    return MSND_OK;
}

float msnd_volume(msnd_system* s, int32_t which) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    switch (which) {
        case MSND_VOLUME_MASTER: return s->master;
        case MSND_VOLUME_ENVIRONMENT: return s->environment;
        case MSND_VOLUME_MUSIC: return s->music_volume;
        case MSND_VOLUME_LOW_PASS: return s->low_pass;
        default: return 0;
    }
}

int32_t msnd_render(msnd_system* s, float* out, int32_t frames) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    if (s->mixer == nullptr) return fail(MSND_ERR_CLOSED, "not open");
    return ca_render(s->mixer, out, frames) < 0 ? fail(MSND_ERR_ARG, "only an offline system is mixed by its host")
                                                : int32_t{MSND_OK};
}

int32_t msnd_seed(msnd_system* s, uint64_t state, uint64_t step) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    s->random.state = state;
    s->random.step = step != 0 ? step : mason::sound::Random::kStep;
    return MSND_OK;
}

int32_t msnd_tap(msnd_system* s, msnd_tap_fn tap, void* user) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    s->tap = tap;
    s->tap_user = user;
    return MSND_OK;
}

}  // extern "C"
