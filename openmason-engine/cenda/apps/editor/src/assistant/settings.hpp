// What somebody set for the assistant and for agents: ~/.openmason/assistant.properties, shared with the Java editor. It holds a key, so it stays
// out of every project. Read on the threads of tools, too.
#pragma once

#include "agent/file_writer.hpp"
#include "core/preferences.hpp"

#include <array>
#include <mutex>

namespace mason::editor::assistant {

// Whether a tool runs at once, after a question, or never.
enum class Consent { automatic, ask, deny };
inline constexpr std::array kConsents{Consent::automatic, Consent::ask, Consent::deny};
std::string_view name_of(Consent a);  // "AUTO"

struct Settings {
    std::string endpoint = "http://localhost:8001/v1", key = "local-dev-key";
    float temperature = 0.7f;
    int tool_rounds = 25;           // of one turn
    long long context_tokens = 0;   // 0: what is known of the model
    std::string prompt_extras;
    Consent reading = Consent::automatic, changing = Consent::automatic, replacing = Consent::ask;
    bool compacts = true;           // by itself, before the context is full
    bool libalex = true;
    agent::WritePolicy writes = agent::WritePolicy::ask_risky;
};

class SettingsStore {
public:
    explicit SettingsStore(fs::path file) : file_(std::move(file)) {}
    Settings read() const;
    void write(const Settings& s);

private:
    mutable std::mutex mutex_;
    Preferences file_;
};

}  // namespace mason::editor::assistant
