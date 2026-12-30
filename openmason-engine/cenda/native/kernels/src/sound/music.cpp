// Background music: playlists by scene, one voice (mason/sound.h).

#include "system.hpp"

namespace {

using mason::sound::fail;
using mason::sound::guarded;
using mason::sound::Playlist;

Playlist* playlist(msnd_system& s, const char* scene) {
    if (scene == nullptr) return nullptr;
    const auto found = s.playlists.find(std::string_view(scene));
    return found == s.playlists.end() || found->second.tracks.empty() ? nullptr : &found->second;
}

// The next track the host has to load, each asked for once: one that cannot be loaded is passed over in silence.
bool wants_track(const msnd_system& s, Playlist& list, const char** name, const char** path) {
    for (auto& track : list.tracks) {
        if (track.asked) continue;
        track.asked = true;
        if (s.music.contains(track.name)) continue;
        *name = track.name.c_str();
        *path = track.path.c_str();
        return true;
    }
    return false;
}

}  // namespace

extern "C" {

int32_t msnd_music_play(msnd_system* s, const char* name) {
    if (s == nullptr || name == nullptr) return fail(MSND_ERR_ARG, "no name");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        s->play_music(name);
        return int32_t{MSND_OK};
    });
}

int32_t msnd_music_stop(msnd_system* s) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    s->stop_music();
    return MSND_OK;
}

int32_t msnd_music_playing(msnd_system* s) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    return s->playing(s->music_voice);
}

int32_t msnd_music_playlist(msnd_system* s, const char* scene, const msnd_track* tracks, int32_t count) {
    if (s == nullptr || scene == nullptr || *scene == 0 || count < 0 || (tracks == nullptr && count > 0))
        return fail(MSND_ERR_ARG, "no scene or no tracks");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        Playlist list;
        for (int32_t i = 0; i < count; i++) {
            if (tracks[i].name == nullptr || tracks[i].path == nullptr) return fail(MSND_ERR_ARG, "a track has a name and a path");
            list.tracks.push_back({tracks[i].name, tracks[i].path});
        }
        const std::lock_guard lock(s->mutex);
        s->playlists.insert_or_assign(scene, std::move(list));
        return int32_t{MSND_OK};
    });
}

int32_t msnd_music_enable(msnd_system* s, int32_t on) {
    if (s == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    s->music_on = on != 0;
    return MSND_OK;
}

int32_t msnd_music_enabled(msnd_system* s) {
    if (s == nullptr) return 0;
    const std::lock_guard lock(s->mutex);
    return s->music_on;
}

int32_t msnd_music_update(msnd_system* s, const char* scene, const char** name, const char** path) {
    if (s == nullptr || name == nullptr || path == nullptr) return fail(MSND_ERR_ARG, "no system");
    return guarded<int32_t>(MSND_ERR_ALLOC, [&] {
        const std::lock_guard lock(s->mutex);
        Playlist* list = s->music_on ? playlist(*s, scene) : nullptr;
        const std::string_view wanted = list != nullptr ? scene : "";
        if (s->scene != wanted) {
            if (!s->scene.empty()) s->stop_music();
            s->scene = wanted;
        }
        if (list == nullptr || s->mixer == nullptr) return 0;
        if (wants_track(*s, *list, name, path)) return 1;
        if (!s->playing(s->music_voice)) {
            const auto& track = list->tracks[list->next];
            list->next = (list->next + 1) % list->tracks.size();
            s->play_music(track.name);
        }
        return 0;
    });
}

int32_t msnd_music_preload(msnd_system* s, const char* scene, const char** name, const char** path) {
    if (s == nullptr || name == nullptr || path == nullptr) return fail(MSND_ERR_ARG, "no system");
    const std::lock_guard lock(s->mutex);
    Playlist* list = playlist(*s, scene);
    return list != nullptr && s->mixer != nullptr && wants_track(*s, *list, name, path);
}

const char* msnd_music_scene(msnd_system* s) {
    if (s == nullptr) return nullptr;
    const std::lock_guard lock(s->mutex);
    return s->scene.empty() ? nullptr : s->scene.c_str();
}

}  // extern "C"
