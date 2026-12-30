// The Animation workspace, as tools see it.
#pragma once

#include "agent/document_desk.hpp"
#include "model/animation_player.hpp"

namespace mason::editor::agent {

class AnimationDesk : public DocumentDesk {
public:
    // What is in front there, or null. Its history is what undo steps through.
    std::shared_ptr<AnimationDocument> animation() { return std::static_pointer_cast<AnimationDocument>(front()); }
    virtual AnimationPlayer& player(AnimationDocument& a) = 0;  // how it is posed there

    // One of these that is not open yet (put). Throws std::runtime_error.
    virtual std::shared_ptr<AnimationDocument> make(const AnimationDocument::Source& source, const fs::path& model) = 0;

    // Where the playhead is, for tools: it only moves when one of them moves it. While a clip plays that a tool started, somebody can
    // watch it, but it stays where it was, and stopping brings it back there.
    float time(AnimationDocument& a);
    void play(AnimationDocument& a);
    void stop(AnimationDocument& a);

private:
    std::weak_ptr<AnimationDocument> played_;
    float from_ = 0;
};

}  // namespace mason::editor::agent
