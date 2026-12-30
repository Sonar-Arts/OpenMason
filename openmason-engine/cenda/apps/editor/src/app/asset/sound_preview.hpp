// Plays a sound of an asset once, on the engine's mixer (cenda/audio.h). The Java editor's SoundPreviewService: the device is opened with the first
// sound, and each sample is decoded once.
#pragma once

#include "asset/asset_state.hpp"

#include <cenda/audio.h>

namespace mason::editor::assetui {

class SoundPreview {
public:
    static inline std::int32_t device = CA_DEVICE_DEFAULT;  // tests: CA_DEVICE_NULL, which nobody hears

    explicit SoundPreview(const GameTargets& targets) : targets_(targets) {}

    // At its volume, and at any pitch it can have. Why it does not play; "" = it does.
    std::string play(const asset::Sound& s);
    void update();  // once a frame
    int played() const { return played_; }

private:
    struct Free {
        void operator()(ca_engine* e) const { ca_engine_destroy(e); }
    };
    std::int32_t load(const asset::Sound& s, std::string* why_not);

    const GameTargets& targets_;
    std::unique_ptr<ca_engine, Free> engine_;
    std::map<asset::Blob, std::int32_t> embedded_;  // keeps them: another sample never has the address of one of these
    std::map<std::string, std::int32_t> resources_;
    int played_ = 0;
};

}  // namespace mason::editor::assetui
