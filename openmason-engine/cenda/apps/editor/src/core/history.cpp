#include "core/history.hpp"

#include <utility>

namespace mason::editor {

void StepHistory::push(Step step) {
    steps_.erase(steps_.begin() + static_cast<std::ptrdiff_t>(at_), steps_.end());
    const bool merges = !sealed_ && at_ > 0 && !step.merge_key.empty() && steps_.back().step.merge_key == step.merge_key;
    sealed_ = false;
    if (merges) {
        steps_.back().step.redo = std::move(step.redo);
        steps_.back().state = ++last_;
        return;
    }
    steps_.push_back({std::move(step), ++last_});
    if (steps_.size() > most_) {
        base_ = steps_.front().state;
        steps_.erase(steps_.begin());
    }
    at_ = steps_.size();
}

void StepHistory::clear() {
    steps_.clear();
    at_ = 0;
    base_ = saved_ = ++last_;
    sealed_ = true;
}

bool StepHistory::undo() {
    if (!can_undo()) return false;
    steps_[--at_].step.undo();
    sealed_ = true;
    return true;
}

bool StepHistory::redo() {
    if (!can_redo()) return false;
    steps_[at_++].step.redo();
    sealed_ = true;
    return true;
}

void StepHistory::mark_saved() {
    saved_ = state();
    sealed_ = true;  // a merge would change the state that was saved without a step back to it
}

}  // namespace mason::editor
