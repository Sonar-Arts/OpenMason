#include "assistant/context.hpp"

#include "assistant/text.hpp"
#include "core/embedded.hpp"

#include <algorithm>

namespace mason::editor::assistant {

namespace {

constexpr long long kSpareTokens = 2'048, kLeastTokens = 4'096;
constexpr std::size_t kKept = 8;             // the last messages, whole
constexpr std::size_t kShortResult = 200;    // not worth leaving out
constexpr std::size_t kLongestTranscript = 60'000;

long long tokens_of(std::string_view text) { return static_cast<long long>((utf16_length(text) + 3) / 4); }

long long tokens_of(const Entry& e) {
    long long sum = tokens_of(e.content) + 8;
    for (const ToolCall& c : e.calls) sum += tokens_of(c.arguments) + 16;
    return sum;
}

}  // namespace

std::vector<Entry> entries_of(const std::string& prompt, const std::vector<MessagePtr>& messages) {
    std::vector<Entry> out{{.role = "system", .content = prompt}};
    for (const MessagePtr& m : messages) {
        switch (m->role) {
            case Role::system: out.push_back({.role = "system", .content = m->text}); break;
            case Role::user: out.push_back({.role = "user", .content = m->text}); break;
            case Role::assistant:
                if (!m->text.empty() || !m->calls.empty()) out.push_back({.role = "assistant", .content = m->text, .calls = m->calls});
                break;
            case Role::tool: out.push_back({.role = "tool", .content = m->text, .call_id = m->call_id}); break;
        }
    }
    return out;
}

bool fit(std::vector<Entry>& entries, long long context_tokens, long long output_tokens) {
    const long long room = std::max(kLeastTokens, context_tokens - output_tokens - kSpareTokens);
    long long sum = 0;
    for (const Entry& e : entries) sum += tokens_of(e);
    bool cut = false;
    for (std::size_t i = 0; i + kKept < entries.size() && sum > room; ++i) {
        Entry& e = entries[i];
        if (e.role != "tool" || utf16_length(e.content) <= kShortResult) continue;
        sum -= tokens_of(e);
        e.content = "[result elided to fit context]";
        sum += tokens_of(e);
        cut = true;
    }
    while (sum > room) {
        const auto last = entries.size() > kKept ? entries.end() - static_cast<std::ptrdiff_t>(kKept) : entries.begin();
        const auto oldest = std::find_if(entries.begin(), last, [](const Entry& e) { return e.role != "system"; });
        if (oldest == last) break;
        sum -= tokens_of(*oldest);
        entries.erase(oldest);
        cut = true;
    }
    return cut;
}

Array wire(const std::vector<Entry>& entries) {
    Array out;
    for (const Entry& e : entries) {
        Object m{{"role", e.role}};
        if (e.role == "tool") m.emplace_back("tool_call_id", e.call_id ? Value(*e.call_id) : Value());
        m.emplace_back("content", e.content.empty() && !e.calls.empty() ? Value() : Value(e.content));
        if (!e.calls.empty()) {
            Array calls;
            for (const ToolCall& c : e.calls) {
                calls.push_back(Object{{"id", c.id}, {"type", "function"}, {"function", Object{{"name", c.name}, {"arguments", blank(c.arguments) ? "{}" : c.arguments}}}});
            }
            m.emplace_back("tool_calls", std::move(calls));
        }
        out.push_back(std::move(m));
    }
    return out;
}

std::string system_prompt(const PromptFacts& f) {
    const auto core = embedded_file("/agent/assistant/system-prompt.md");
    std::string out(core.value_or(""));
    for (std::size_t at = 0; f.script_tool != kScriptTool && (at = out.find(kScriptTool, at)) != std::string::npos; at += f.script_tool.size()) out.replace(at, kScriptTool.size(), f.script_tool);
    out += "\n\n## Session\n- Model: " + (f.model.empty() ? "unknown" : f.model) + "\n";
    if (!blank(f.open_file)) out += "- Open model/project: " + f.open_file + "\n";
    out += "- Game target: " + (f.game.empty() ? "none (a project-only editor: no game assets, ids use the custom: namespace)" : f.game) + "\n";
    out += std::string("- knowledge_search (libalex): ") + (f.libalex ? "available" : "not available") + "\n";
    if (!blank(f.extras)) out += "\n## User instructions\n" + std::string(trimmed(f.extras)) + "\n";
    return out;
}

std::string compaction_request(const std::vector<MessagePtr>& messages) {
    std::string said;
    for (const MessagePtr& m : messages) {
        if (m->role == Role::user) {
            said += "USER: " + m->text + "\n";
        } else if (m->role == Role::assistant && !m->text.empty()) {
            said += "ASSISTANT: " + m->text + "\n";
        } else if (m->role == Role::assistant) {
            for (const ToolCall& c : m->calls) said += "TOOL " + c.name + " -> " + std::string(name_of(c.status)) + "\n";
        }
    }
    if (utf16_length(said) > kLongestTranscript) said = "[earlier portion omitted]\n" + std::string(last_units(said, kLongestTranscript));
    return "Summarize this Open Mason editing session compactly for context carry-over. Preserve: the user's goals and decisions, the current state of the model/scene, "
           "file/script names touched, unresolved tasks, and any constraints the user stated. Omit pleasantries and tool minutiae. Use terse markdown bullets.\n\n" +
           said;
}

}  // namespace mason::editor::assistant
