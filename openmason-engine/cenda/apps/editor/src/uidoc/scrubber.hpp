// A clip at the playhead of the Timeline, shown on the designer's screen by the runtime's own sampler. The document is never touched, and
// events of the clip go nowhere.
#pragma once

#include "uidoc/screen.hpp"

namespace mason::editor::uidoc {

class Scrubber {
public:
    void attach(Screen* screen);  // another one: what played is over
    bool playing() const { return playing_; }
    double time();  // of the playhead, in seconds of the clip
    void show(const ui::Clip& clip, double seconds);  // still
    void play(const ui::Clip& clip, bool looping);    // from the playhead
    void pause();
    void release();  // gives everything it posed back to the cascade

private:
    void start(const ui::Clip& clip, ui::Loop loop, double speed);

    Screen* screen_ = nullptr;
    std::uint64_t serial_ = 0, owner_ = 0;
    std::optional<ui::Clip> clip_;
    std::int64_t token_ = 0;
    bool playing_ = false, looping_ = false;
    double time_ = 0;
};

}  // namespace mason::editor::uidoc
