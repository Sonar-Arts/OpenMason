// The assistant: what somebody writes goes to a language model, which may call the editor's tools (the ones agents have) as often as it needs,
// and answers. One thread of its own does all of that; tools go to the editor's thread by themselves.
#pragma once

#include "assistant/chat.hpp"
#include "assistant/context.hpp"
#include "assistant/settings.hpp"
#include "assistant/tool_use.hpp"

#include <condition_variable>
#include <deque>
#include <functional>
#include <set>
#include <thread>

namespace mason::editor::assistant {

class Assistant {
public:
    struct Around {
        const agent::ToolBox* tools;  // as it stays
        std::function<Settings()> settings;
        std::function<PromptFacts()> facts;  // but for the model and the extras; asked on the assistant's thread
        fs::path chats;                      // the folder
    };
    explicit Assistant(Around around);
    // Whatever a tool waits for has to be closed before.
    ~Assistant();
    Assistant(const Assistant&) = delete;
    Assistant& operator=(const Assistant&) = delete;

    // ---- For the panel, on the editor's thread
    void send(std::string_view text);  // nothing happens while it is busy
    void compact();                    // makes a summary the conversation; the same
    void cancel();                     // ends the answer that is written, and declines what it asks for
    void begin_new();
    void load(const std::string& name);
    void say(std::string notice);      // a line of the editor's own in the conversation
    void probe();                      // asks whether the server is there

    bool busy() const { return busy_; }
    std::shared_ptr<Chat> chat() const;
    ChatFiles& files() { return files_; }

    struct Probe {
        bool online = false;
        std::string model;
        std::string error = "not probed yet";
    };
    Probe last_probe() const;
    long long context_limit() const;

    struct Question {
        std::string tool, arguments;
    };
    std::optional<Question> question() const;  // it wants to call this
    void answer(bool yes, bool always);        // always: until there is a new conversation

private:
    using ChatPtr = std::shared_ptr<Chat>;
    void run();
    void enqueue(std::function<void()> job);
    void start(std::function<ChatPtr(const ChatPtr&)> work);
    Probe ask_server();
    ChatPtr turn(ChatPtr chat);
    ChatPtr shortened(const ChatPtr& chat, const std::string& why);  // null: it was not
    std::string call_tool(Chat& chat, std::uint64_t message, std::size_t at, const Settings& settings);
    bool allowed(const ToolCall& call);
    void stream(const Settings& s, Object body, const std::function<void(const Delta&)>& take, Cancel& cancel);

    const Around around_;
    ChatFiles files_;
    std::atomic<bool> busy_ = false;

    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::function<void()>> jobs_;
    bool closing_ = false, probing_ = false;
    ChatPtr chat_ = std::make_shared<Chat>();
    Probe probe_;
    Cancel* stream_ = nullptr;
    std::optional<Question> question_;
    std::optional<bool> answer_;
    std::set<std::string> always_;
    std::thread thread_;
};

}  // namespace mason::editor::assistant
