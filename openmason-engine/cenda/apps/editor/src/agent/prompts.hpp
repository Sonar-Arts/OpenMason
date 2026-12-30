// Asking whoever sits at the editor: one question at a time, with a time limit. Asked on a tool's thread, which waits; answered by
// a dialog (app/agent) or the assistant's panel.
#pragma once

#include "agent/tool.hpp"
#include "core/files.hpp"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

namespace mason::editor::agent {

template <typename Question, typename Answer>
class PromptGate {
public:
    using Clock = std::chrono::steady_clock;
    PromptGate(Answer busy, Answer late, Answer closed) : busy_(std::move(busy)), late_(std::move(late)), closed_(std::move(closed)) {}

    // Waits for the answer; `busy` at once while another question is open.
    Answer ask(Question question, std::chrono::seconds patience) {
        std::unique_lock lock(mutex_);
        if (shut_) return closed_;
        if (open_) return busy_;
        const auto mine = std::make_shared<Open>(Open{std::move(question), Clock::now() + patience, {}});
        open_ = mine;
        changed_.wait_until(lock, mine->until, [&] { return mine->answer.has_value(); });
        if (open_ == mine) open_.reset();
        return mine->answer.value_or(late_);
    }

    struct Pending {
        Question question;
        int seconds_left = 0;
        std::shared_ptr<const void> id;  // another one for every question
    };
    std::optional<Pending> pending() const {
        const std::lock_guard lock(mutex_);
        if (!open_ || open_->answer || Clock::now() > open_->until) return std::nullopt;
        return Pending{open_->question, static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(open_->until - Clock::now()).count()), open_};
    }
    // Of the question that is open; nothing without one.
    void answer(Answer a) {
        const std::lock_guard lock(mutex_);
        if (open_ && !open_->answer) open_->answer = std::move(a);
        changed_.notify_all();
    }
    void close() {
        const std::lock_guard lock(mutex_);
        shut_ = true;
        if (open_ && !open_->answer) open_->answer = closed_;
        changed_.notify_all();
    }

private:
    struct Open {
        Question question;
        Clock::time_point until;
        std::optional<Answer> answer;
    };
    const Answer busy_, late_, closed_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::shared_ptr<Open> open_;
    bool shut_ = false;
};

// ---- May an agent do this? For what replaces work that is not saved.
struct Approval {
    std::string action;  // "model_open"
    std::string title;   // "An agent asks to open 'Oak Door' into the editor"
    std::vector<std::string> details;
};
enum class Decision { approved, declined, timeout, busy };

class ApprovalGate : public PromptGate<Approval, Decision> {
public:
    ApprovalGate() : PromptGate(Decision::busy, Decision::timeout, Decision::declined) {}
};

// Asks, on a tool's thread. Nothing when it may, else what the tool answers: {opened: false, reason, message}. `gate` null: nobody is there to ask.
// timeout_seconds 0: a minute.
std::optional<Value> confirm(ApprovalGate* gate, Approval approval, int timeout_seconds);

// ---- Where does this go? The Save Sheet.
struct SaveSheetQuestion {
    std::string kind, extension;  // of the file: "omo", ".omo"
    std::string title;            // "Save .omo — requested by an agent"
    std::string agent;
    std::string root, folder, name;  // offered: "project", "target" or "exports"; a folder in it; the file's name
    std::vector<std::string> details;
    fs::path overwrites;          // when the agent named a file that is there
    bool saves_model_first = false;
};
struct SaveSheetAnswer {
    enum class Status { saved, declined, timeout, busy, unavailable };
    Status status = Status::declined;
    fs::path path;  // whole, with `saved`
};

class SaveSheetGate : public PromptGate<SaveSheetQuestion, SaveSheetAnswer> {
public:
    SaveSheetGate()
        : PromptGate({SaveSheetAnswer::Status::busy, {}}, {SaveSheetAnswer::Status::timeout, {}}, {SaveSheetAnswer::Status::declined, {}}) {}
};

}  // namespace mason::editor::agent
