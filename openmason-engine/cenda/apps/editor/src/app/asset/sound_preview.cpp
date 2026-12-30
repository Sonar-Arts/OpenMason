#include "app/asset/sound_preview.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <random>

namespace mason::editor::assetui {

std::string SoundPreview::play(const asset::Sound& s) {
    std::string why;
    const std::int32_t sound = load(s, &why);
    if (sound <= 0) return why;
    float pitch = 1;
    if (s.variation) {
        static std::minstd_rand random{std::random_device{}()};
        const float low = std::max(0.05f, s.pitch_min);
        pitch = std::uniform_real_distribution(low, std::max(low + 0.0001f, s.pitch_max))(random);
    }
    ca_command c{};
    c.kind = CA_CMD_PLAY;
    c.sound = sound;
    c.bus = 1;
    c.f[0] = std::max(0.01f, s.volume);
    c.f[1] = pitch;
    if (ca_submit(engine_.get(), &c, 1) != 1) return std::string("Audio preview unavailable: ") + ca_last_error();
    ++played_;
    return {};
}

// The Java texts, but for a dash that its font did not have.
std::int32_t SoundPreview::load(const asset::Sound& s, std::string* why_not) {
    const auto refuse = [&](std::string why) {
        log_warning("No preview of the sound '{}': {}", s.event, why);
        *why_not = std::move(why);
        return 0;
    };
    if (s.embedded && (!s.sample || s.sample.bytes->empty())) return refuse("No audio picked yet - nothing to preview.");
    if (!s.embedded && s.resource.empty()) return refuse("No resource path set - nothing to preview.");
    const std::string path = s.resource.starts_with('/') ? s.resource.substr(1) : s.resource;
    if (s.embedded) {
        if (const auto known = embedded_.find(s.sample.bytes); known != embedded_.end()) return known->second;
    } else if (const auto known = resources_.find(path); known != resources_.end()) {
        return known->second;
    }

    std::optional<std::string> resource;
    if (!s.embedded) {
        if (const GameTarget* const game = targets_.active()) resource = targets_.read(*game, path);
        if (!resource) return refuse("Resource not found on the game classpath.");
    }
    if (!engine_) {
        engine_.reset(ca_engine_create(device, 0, 0));
        if (!engine_) return refuse(std::string("Audio is off: ") + ca_last_error());
        log_info("Sound preview started on {}", ca_engine_device_name(engine_.get()));
    }
    const std::string& bytes = s.embedded ? *s.sample.bytes : *resource;
    const std::int32_t sound = ca_sound_load(engine_.get(), bytes.data(), static_cast<std::int64_t>(bytes.size()), 0);
    if (sound <= 0) return refuse("Could not decode the sample (WAV, FLAC, MP3 or Ogg Vorbis expected).");
    if (s.embedded) embedded_[s.sample.bytes] = sound;
    else resources_[path] = sound;
    return sound;
}

void SoundPreview::update() {
    if (engine_) ca_update(engine_.get());
}

}  // namespace mason::editor::assetui
