// What a model is sent of a conversation: the system prompt, and as much of the messages as fits.
#pragma once

#include "assistant/chat.hpp"
#include "assistant/llm.hpp"

namespace mason::editor::assistant {

struct Entry {
    std::string role, content;
    std::optional<std::string> call_id = {};
    std::vector<ToolCall> calls = {};
};

// A message each; those that hold only a notice are left out.
std::vector<Entry> entries_of(const std::string& prompt, const std::vector<MessagePtr>& messages);

// Four letters count as a token. First old tool results go, then the oldest messages; the prompt and the last eight stay. True when something went.
bool fit(std::vector<Entry>& entries, long long context_tokens, long long output_tokens);

Array wire(const std::vector<Entry>& entries);  // "messages" of a request

inline constexpr std::string_view kScriptTool = "run_lua_script";  // as the prompt has it
struct PromptFacts {
    std::string model = {}, open_file = {};  // open_file: a path, or the name of one that has none yet; "": none
    std::string game = {};         // "Stonebreak (namespace stonebreak)"; "": the project has none
    bool libalex = false;
    std::string script_tool = std::string(kScriptTool);
    std::string extras = {};       // of whoever sits here
};
std::string system_prompt(const PromptFacts& facts);

// What a model is asked for when a conversation is to be made short.
std::string compaction_request(const std::vector<MessagePtr>& messages);

}  // namespace mason::editor::assistant
