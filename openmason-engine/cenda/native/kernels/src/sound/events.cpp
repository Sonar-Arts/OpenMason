// The sounds of an asset as data: which sample an event plays, and at which pitch (mason/sound.h).

#include "system.hpp"

#include <algorithm>

namespace {

using mason::sound::Definition;
using mason::sound::Entry;
using mason::sound::fail;
using mason::sound::guarded;

std::string_view text(const char* s) { return s != nullptr ? std::string_view(s) : std::string_view(); }

bool blank(std::string_view s) { return s.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos; }

// Assets that use the same sample share it: by path, or by what is in it.
std::string key_of(const msnd_sound& sound, std::string_view owner) {
    const std::string_view file = text(sound.file), checksum = text(sound.checksum);
    if (blank(file)) return "res:" + std::string(text(sound.resource));
    if (!blank(checksum)) return "snd:" + std::string(checksum);
    return "snd:" + std::string(owner) + "/" + std::string(file);
}

float pitch_of(const Entry& entry, mason::sound::Random& random) {
    if (!entry.variation) return 1.0f;
    if (entry.pitch_min >= entry.pitch_max) return entry.pitch_min;
    return entry.pitch_min + random.unit() * (entry.pitch_max - entry.pitch_min);
}

}  // namespace

extern "C" {

int32_t msnd_define(msnd_system* s, const char* asset, const char* owner, const msnd_sound* sounds, int32_t count) {
    if (s == nullptr || asset == nullptr || count < 0 || (sounds == nullptr && count > 0))
        return fail(MSND_ERR_ARG, "no asset or no sounds");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        Definition definition;
        definition.name = asset;
        definition.owner = text(owner);
        for (int32_t i = 0; i < count; i++) {
            const msnd_sound& sound = sounds[i];
            if (blank(text(sound.event)) || blank(text(sound.file)) == blank(text(sound.resource)))
                return fail(MSND_ERR_ARG, "a sound has an event and either a file or a resource");
            definition.sounds.push_back({sound.event, key_of(sound, definition.owner),
                                         blank(text(sound.file)) ? sound.resource : sound.file, sound.volume, sound.pitch_min,
                                         sound.pitch_max, sound.variation != 0});
        }
        const std::lock_guard lock(s->mutex);
        if (s->mixer == nullptr) return fail(MSND_ERR_CLOSED, "not open");
        const int32_t id = ++s->last_definition;
        s->definitions.emplace(id, std::move(definition));
        return id;
    });
}

int32_t msnd_define_next(msnd_system* s, int32_t id) {
    if (s == nullptr) return -1;
    return guarded<int32_t>(-1, [&] {
        const std::lock_guard lock(s->mutex);
        const auto found = s->definitions.find(id);
        if (found == s->definitions.end()) return -1;
        Definition& definition = found->second;
        for (; definition.next < definition.sounds.size(); definition.next++, definition.asked = false) {
            auto& sound = definition.sounds[definition.next];
            if (s->sounds.contains(sound.key)) {
                definition.asset[sound.event].push_back(
                    {sound.key, sound.volume, sound.pitch_min, sound.pitch_max, sound.variation});
            } else if (!definition.asked) {
                definition.asked = true;
                return static_cast<int32_t>(definition.next);
            } else {
                s->warn("Sound '" + sound.event + "' of " + definition.owner + " is left out: " + sound.source +
                        " did not load");
            }
        }
        s->assets.try_emplace(std::move(definition.name), std::move(definition.asset));  // the first of two threads wins
        s->definitions.erase(found);
        return -1;
    });
}

int32_t msnd_define_sample(msnd_system* s, int32_t id, const void* bytes, int64_t length) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        std::string key;
        {
            const std::lock_guard lock(s->mutex);
            const auto found = s->definitions.find(id);
            if (found == s->definitions.end() || !found->second.asked) return fail(MSND_ERR_ARG, "no sample was asked for");
            key = found->second.sounds[found->second.next].key;
        }
        return msnd_load(s, key.c_str(), MSND_SOUND, bytes, length);
    });
}

int32_t msnd_play_event(msnd_system* s, const char* asset, const char* event, int32_t flags, float x, float y, float z,
                        float volume) {
    if (s == nullptr || asset == nullptr || event == nullptr) return 0;
    return guarded<int32_t>(0, [&] {
        const std::lock_guard lock(s->mutex);
        if (s->mixer == nullptr) return 0;
        const auto sounds = s->assets.find(std::string_view(asset));
        if (sounds == s->assets.end()) return int32_t{MSND_UNKNOWN};
        const auto bound = sounds->second.find(std::string_view(event));
        if (bound == sounds->second.end()) return 0;
        const auto& choices = bound->second;
        const size_t pick =
            choices.size() == 1 ? 0 : static_cast<size_t>(s->random.below(static_cast<int32_t>(choices.size())));
        const Entry& entry = choices[pick];
        const float pitch = pitch_of(entry, s->random);
        if ((flags & MSND_SPATIAL) == 0) x = y = z = 0;
        s->play(entry.key, MSND_BUS_SFX, flags, 0, entry.volume * volume, pitch, x, y, z);
        return 1;
    });
}

int32_t msnd_forget(msnd_system* s, const char* prefix) {
    if (s == nullptr || prefix == nullptr) return fail(MSND_ERR_ARG, "no prefix");
    const std::lock_guard lock(s->mutex);
    std::erase_if(s->assets, [&](const auto& asset) { return asset.first.starts_with(prefix); });
    return MSND_OK;
}

}  // extern "C"
