// The one way an agent writes a file: its path is checked against the sandbox, the policy says whether somebody is asked, and what came of
// it is an answer, not an error: a "no" is none.
#pragma once

#include "agent/main_thread.hpp"
#include "agent/prompts.hpp"
#include "agent/write_sandbox.hpp"

namespace mason::editor::agent {

// In assistant.properties, "mcp.write.policy", shared with the Java editor.
enum class WritePolicy { ask_always, ask_risky, ask_never_in_project, never_ask };
inline constexpr std::array kWritePolicies{WritePolicy::ask_always, WritePolicy::ask_risky, WritePolicy::ask_never_in_project, WritePolicy::never_ask};
std::string_view name_of(WritePolicy p);   // "ASK_RISKY"
std::string_view label_of(WritePolicy p);  // "Ask for overwrites and game resources"
WritePolicy write_policy(std::string_view name, WritePolicy fallback = WritePolicy::ask_risky);

struct WriteRequest {
    WriteKind kind;
    std::optional<std::string> path = {};  // as the agent spelled it; nothing: somebody chooses
    bool prompt = false;                   // ask in any case
    bool overwrite = false;                // it knows that there is a file
    std::string name = {};                 // offered in the sheet
    std::optional<WriteRoot> root = {};    // and these; else those of the kind
    std::optional<std::string> folder = {};
    std::vector<std::string> details = {};
    bool saves_model_first = false;
    int timeout_seconds = 0;               // 0: three minutes
};

struct WriteOutcome {
    bool ok = false;
    std::string status;  // "saved", "declined", "failed"
    std::string path, root;
    std::optional<bool> overwritten, prompted, in_place;
    std::string reason, message;

    Value value() const;  // {ok, status, path, root, overwritten, promptedUser, inPlace, reason, message} without what is not there
    static WriteOutcome failed(std::string reason, std::string message, const fs::path& path = {});
    static WriteOutcome declined(std::string reason, std::string message);
};

class FileWriter {
public:
    // Writes the file, on the editor's thread; its folder is there. False, or what it throws: it could not.
    using Write = std::function<bool(const fs::path&)>;

    // sheet null: there is nobody to ask.
    FileWriter(MainThread& main, WriteSandbox sandbox, std::function<WritePolicy()> policy, SaveSheetGate* sheet, ApprovalGate* approvals)
        : main_(main), sandbox_(std::move(sandbox)), policy_(std::move(policy)), sheet_(sheet), approvals_(approvals) {}

    // On a tool's thread. Throws Refusal for a path that will not do.
    WriteOutcome save(const WriteRequest& request, const Write& write);
    // A file that is open is saved where it is, without a question.
    WriteOutcome save_in_place(const fs::path& file, const Write& write);

    const WriteSandbox& sandbox() const { return sandbox_; }
    WritePolicy policy() const { return policy_(); }
    ApprovalGate* approvals() const { return approvals_; }

    Value targets() const;        // save_targets
    Value prompt_status() const;  // ui_prompt_status

    std::function<std::vector<WriteKind>()> more_kinds;  // of plugins

private:
    WriteOutcome put(const fs::path& file, const Write& write, WriteOutcome saved);
    SaveSheetQuestion question(const WriteRequest& r, const std::optional<WriteTarget>& target) const;

    MainThread& main_;
    WriteSandbox sandbox_;
    std::function<WritePolicy()> policy_;
    SaveSheetGate* sheet_;
    ApprovalGate* approvals_;
};

}  // namespace mason::editor::agent
