// A conversation, and where conversations are kept: ~/.openmason/chats, a JSON file each, in the Java editor's format. The assistant's thread
// writes it while the panel shows it.
#pragma once

#include "core/files.hpp"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor::assistant {

enum class Role { system, user, assistant, tool };
enum class CallStatus { pending, awaiting_approval, running, ok, error, denied };
std::string_view name_of(Role r);        // "USER"
std::string_view name_of(CallStatus s);  // "AWAITING_APPROVAL"

struct ToolCall {
    std::string id, name, arguments;  // arguments: JSON, as the model wrote it
    CallStatus status = CallStatus::pending;
    std::optional<std::string> result = {};
    std::shared_ptr<const std::string> png = {};  // shown here, never sent or kept
};

struct Message {
    Role role = Role::assistant;
    std::int64_t at = 0;  // milliseconds since 1970
    std::string text = {}, reasoning = {};
    std::vector<ToolCall> calls = {};
    std::optional<std::string> notice = {};  // what the editor has to say about it: "[cancelled]"
    std::optional<std::string> call_id = {};  // of a tool's result: the call it answers
    std::uint64_t id = 0;  // of this run of the editor; never the same twice

    static Message of(Role role, std::string text = {});  // now
};
using MessagePtr = std::shared_ptr<const Message>;

// Any thread may call it.
class Chat {
public:
    std::uint64_t add(Message m);
    // Changes a message that is there; whoever holds the old one keeps that.
    template <typename F>
    void edit(std::uint64_t id, F&& change) {
        const std::lock_guard lock(mutex_);
        for (MessagePtr& m : messages_) {
            if (m->id != id) continue;
            auto copy = std::make_shared<Message>(*m);
            change(*copy);
            m = std::move(copy);
            ++revision_;
            return;
        }
    }
    std::vector<MessagePtr> messages() const;
    std::uint64_t revision() const;  // another one after every change

    std::string model() const;  // that it was last held with; "" before the first answer
    void set_model(std::string id);
    void record_usage(long long prompt, long long completion);
    long long prompt_tokens() const;  // of the last answer: how full the context is

private:
    friend class ChatFiles;
    mutable std::mutex mutex_;
    std::vector<MessagePtr> messages_;
    std::uint64_t revision_ = 0;
    std::string model_, file_;  // file_: its name in the folder, once it has one
    long long prompt_tokens_ = 0;
};

class ChatFiles {
public:
    explicit ChatFiles(fs::path folder) : folder_(std::move(folder)) {}
    void save(Chat& chat);                // one that is empty is not
    std::vector<std::string> list() const;  // the newest first, thirty at most
    // Saving it writes the same file again. Throws std::runtime_error.
    std::shared_ptr<Chat> load(const std::string& name) const;

private:
    fs::path folder_;
    std::mutex mutex_;
};

}  // namespace mason::editor::assistant
