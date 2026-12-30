// Edits of a UI document. They are ops of its own batch format (uidoc/op_batch.hpp), checked one by one as a script makes them and done as one batch,
// one step to undo, when the script went well.
#pragma once

#include "script/command.hpp"

namespace mason::editor::script {

// The UI documents that are open. What cannot be done is thrown, with its reason.
class UiTarget {
public:
    virtual ~UiTarget() = default;
    virtual Value apply(const Text& document, const Value& batch) = 0;  // no document: the one in front
    virtual Value read(const Text& document, std::string_view what, const Text& key, bool flag) = 0;  // "documents", "tree" (flag: internals), "get" (computed)
    virtual void roll_back() = 0;  // the last apply: a later part of the run failed
};

class UiCommands {
public:
    explicit UiCommands(UiTarget* target) : target_(target) {}  // null: there is no editor

    void use(const Text& document);  // before the first op
    void label(const Text& text);    // of the step
    void queue(const Value& op);
    Value batch() const;
    Value read(std::string_view what, const Text& key, bool flag);

    std::optional<Value> finish();  // what the batch answered; nothing when there was none
    void roll_back();

private:
    UiTarget& need();
    UiTarget* target_;
    Text document_, label_;
    Array ops_;
    bool done_ = false;
};

}  // namespace mason::editor::script
