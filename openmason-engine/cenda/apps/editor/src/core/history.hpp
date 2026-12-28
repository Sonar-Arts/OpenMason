// Undo and redo. A document has one history, whichever keeps it: StepHistory for documents made here, or one the engine
// keeps itself (model/native_history.hpp), which is asked and never wrapped in a second one.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mason::editor {

class History {
public:
    virtual ~History() = default;
    virtual bool can_undo() const = 0;
    virtual bool can_redo() const = 0;
    // False when there is nothing to take back, or not now.
    virtual bool undo() = 0;
    virtual bool redo() = 0;
    virtual std::string undo_label() const = 0;  // "" when there is none
    virtual std::string redo_label() const = 0;
    // What is there differs from what was last saved. Undoing back to that is not a change.
    virtual bool dirty() const = 0;
    virtual void mark_saved() = 0;
};

class StepHistory final : public History {
public:
    struct Step {
        std::string label;
        std::function<void()> undo, redo;
        // Steps that follow each other with the same key are one (a drag, typing). Empty: never.
        std::string merge_key;
    };
    explicit StepHistory(std::size_t most = 100) : most_(most) {}

    // An edit that was just made. What was undone before it is gone.
    void push(Step step);
    // The next step stands on its own, whatever its key.
    void seal() { sealed_ = true; }
    void clear();  // and what is there counts as saved

    std::size_t done() const { return at_; }  // how many steps undo would take back
    bool can_undo() const override { return at_ > 0; }
    bool can_redo() const override { return at_ < steps_.size(); }
    bool undo() override;
    bool redo() override;
    std::string undo_label() const override { return can_undo() ? steps_[at_ - 1].step.label : ""; }
    std::string redo_label() const override { return can_redo() ? steps_[at_].step.label : ""; }
    bool dirty() const override { return state() != saved_; }
    void mark_saved() override;

private:
    struct Entry {
        Step step;
        std::uint64_t state;  // the one it leads to
    };
    std::uint64_t state() const { return at_ > 0 ? steps_[at_ - 1].state : base_; }

    std::vector<Entry> steps_;
    std::size_t at_ = 0, most_;  // steps before it are done
    std::uint64_t base_ = 0, saved_ = 0, last_ = 0;
    bool sealed_ = true;
};

}  // namespace mason::editor
