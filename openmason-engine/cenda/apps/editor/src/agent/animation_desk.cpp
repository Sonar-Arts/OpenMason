#include "agent/animation_desk.hpp"

#include <algorithm>

namespace mason::editor::agent {

float AnimationDesk::time(AnimationDocument& a) {
    const AnimationPlayer& p = player(a);
    const bool ours = p.playing && played_.lock().get() == &a;
    return std::min(ours ? from_ : p.time(), a.state()->duration);
}

void AnimationDesk::play(AnimationDocument& a) {
    from_ = time(a);
    played_ = animation();
    player(a).playing = true;
}

void AnimationDesk::stop(AnimationDocument& a) {
    AnimationPlayer& p = player(a);
    p.seek(time(a));
    p.playing = false;
    played_.reset();
}

}  // namespace mason::editor::agent
