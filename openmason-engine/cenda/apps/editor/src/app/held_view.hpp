// Something in the hand of a character that a view shows: which item of the game, chosen from a list, and where it is in the pose.
// Any preview of a character can have one.
#pragma once

#include "model/held_items.hpp"
#include "view/viewport.hpp"

namespace mason::editor {

class HeldView {
public:
    HeldView(const Contributions& known, const GameTargets& targets) : items_(known, targets) {}

    void hold(const std::string& item) { holding_ = item; }  // of HeldItems::list; "" = nothing
    const std::string& holding() const { return holding_; }
    HeldItems& items() { return items_; }                    // for a list of the caller's
    const std::string& problem() const { return problem_; }  // why it does not show, after a picture; "" when it does

    // The list, on the line of the last widget. Nothing when the game has no items.
    void draw_choice();
    void draw_problem() const;
    // It as a scene, for a pose of the character (a matrix a joint). False when there is nothing to show. Needs the GL context.
    bool place(const CharacterDocument& character, const float* skin, Scene& into);

private:
    HeldItems items_;
    std::string holding_, problem_;
    std::shared_ptr<const HeldItem> item_;  // whose model that is:
    std::unique_ptr<GpuModel> gpu_;
};

}  // namespace mason::editor
