// Edits of a UI document as JSON, for the ui_* tools: {"ops": [{"op": "create", "type": "Label", ...}, ...], "label": "..."}. A batch is
// checked as a whole before anything runs, and is then one command: one step to undo, or, when an op fails, none at all.
//
// Ops name elements by key ("panel", or "quit/label" inside a component, where a change is an override) or by "#name". One that makes
// elements may be given "as": "x"; later ops call these "$x", since their ids are not known before.
#pragma once

#include "core/value.hpp"
#include "uidoc/project.hpp"

namespace mason::editor::uidoc {

inline constexpr int kOpsVersion = 1;

// The batch is not run at all.
struct BadOps : std::runtime_error {
    BadOps(int index, const std::string& message, std::string what_to_do = {}) : std::runtime_error(message), op(index), hint(std::move(what_to_do)) {}
    int op;  // which one; -1: the batch itself
    std::string hint;
};

// Where ops find what is not in the document.
struct OpSources {
    // A component's own row, then all others it needs; empty: it is not known. May throw Refused.
    std::function<std::vector<author::Dependency>(const std::string& component)> rows = {};
    std::function<ArchivePtr(const std::string& component)> archive = {};  // to check keys inside it; null: it cannot be read
    ProjectContext* project = nullptr;  // null: ops on files are refused
};

class OpBatch {
public:
    // Throws BadOps about the first op that is wrong.
    static OpBatch parse(const Value& batch);  // the object above, or only the list of ops
    static OpBatch parse_text(std::string_view json);

    std::size_t size() const { return ops_.size(); }
    std::vector<std::string> names() const;  // of the ops, in order
    std::string label() const;               // the one it was given, else one that says what it does

    // May outlive the batch. `sources.project` has to outlive the command.
    Command command(OpSources sources) const;

    // About the last time the command ran.
    struct Failure {
        int op;
        std::string name, message;
    };
    const std::optional<Failure>& failure() const { return run_->failure; }
    using Aliases = std::map<std::string, Keys>;
    const Aliases& aliases() const { return run_->aliases; }

private:
    struct Run {
        std::optional<Failure> failure;
        Aliases aliases;
    };
    OpBatch(std::vector<Value> ops, std::string label) : ops_(std::move(ops)), label_(std::move(label)), run_(std::make_shared<Run>()) {}
    static void run(const std::vector<Value>& ops, const OpSources& sources, Run& run, Edit& e);

    std::vector<Value> ops_;
    std::string label_;
    std::shared_ptr<Run> run_;
};

// A line for each op there is: "create {parent?, index?, type, as?}".
std::vector<std::string> op_usages();
std::string op_names();  // "create, add_instance, ..."

}  // namespace mason::editor::uidoc
