#include "uidoc/scrubber.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uidoc {

void Scrubber::attach(Screen* screen) {
    const std::uint64_t serial = screen == nullptr ? 0 : screen->serial();
    if (serial != serial_) {
        serial_ = serial;
        owner_ = 0;
        token_ = 0;
        playing_ = false;
    }
    screen_ = screen;
}

double Scrubber::time() {
    if (!playing_) return time_;
    if (screen_ != nullptr && screen_->playing(token_)) {
        const double elapsed = screen_->elapsed(token_), duration = clip_->duration;
        time_ = looping_ && duration > 0 ? std::fmod(elapsed, duration) : std::min(elapsed, duration);
    } else {
        playing_ = false;  // it played once, to its end
        time_ = clip_ ? clip_->duration : 0;
    }
    return time_;
}

void Scrubber::show(const ui::Clip& clip, double seconds) {
    if (screen_ == nullptr) return;
    time_ = std::clamp(seconds, 0.0, clip.duration);
    if (playing_ || !clip_ || ui::write_clip(clip) != ui::write_clip(*clip_) || !screen_->playing(token_)) {
        start(clip, ui::Loop::kOnce, 0);
        playing_ = false;
    }
    screen_->seek(token_, time_);
}

void Scrubber::play(const ui::Clip& clip, bool looping) {
    if (screen_ == nullptr) return;
    const double from = time_ >= clip.duration ? 0 : time_;
    looping_ = looping;
    start(clip, looping ? ui::Loop::kLoop : ui::Loop::kOnce, 1);
    screen_->seek(token_, from);
    playing_ = true;
}

void Scrubber::pause() {
    time();
    playing_ = false;
    if (screen_ != nullptr && clip_) show(ui::Clip(*clip_), time_);
}

void Scrubber::release() {
    if (screen_ != nullptr && owner_ != 0) screen_->release_held(owner_);
    token_ = 0;
    playing_ = false;
    clip_.reset();
}

void Scrubber::start(const ui::Clip& clip, ui::Loop loop, double speed) {
    clip_ = clip;
    if (owner_ == 0) owner_ = screen_->new_owner();
    screen_->clear_animations(owner_);
    ui::PlayOptions options;
    options.speed = speed;
    options.loop = loop;
    token_ = screen_->play(owner_, clip, options);
    screen_->release_held(owner_, token_);  // of tracks the clip does not have any more
}

}  // namespace mason::editor::uidoc
