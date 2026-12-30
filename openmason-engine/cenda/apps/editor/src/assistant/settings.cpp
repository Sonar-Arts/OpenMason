#include "assistant/settings.hpp"

#include "assistant/text.hpp"

#include <algorithm>
#include <charconv>

namespace mason::editor::assistant {

namespace {

namespace key {
constexpr std::string_view kEndpoint = "assistant.endpoint", kKey = "assistant.api.key", kTemperature = "assistant.temperature", kRounds = "assistant.max.tool.iterations",
                           kContext = "assistant.context.tokens.override", kExtras = "assistant.prompt.extras", kReading = "assistant.approval.readonly",
                           kChanging = "assistant.approval.mutating", kReplacing = "assistant.approval.requiresauth", kLibalex = "assistant.libalex.enabled",
                           kCompacts = "assistant.context.auto.compact", kWrites = "mcp.write.policy";
}

Consent consent_from(const std::string& text, Consent fallback) {
    const std::string wanted = lower(trimmed(text));
    for (const Consent a : kConsents) {
        if (wanted == lower(name_of(a))) return a;
    }
    return fallback;
}

long long whole(const std::string& text, long long fallback) {
    long long n = 0;
    const char* const end = text.data() + text.size();
    const auto r = std::from_chars(text.data(), end, n);
    return r.ec == std::errc{} && r.ptr == end ? n : fallback;
}

}  // namespace

std::string_view name_of(Consent a) {
    switch (a) {
        case Consent::automatic: return "AUTO";
        case Consent::ask: return "ASK";
        case Consent::deny: break;
    }
    return "DENY";
}

Settings SettingsStore::read() const {
    const std::lock_guard lock(mutex_);
    const Settings d;
    Settings s;
    s.endpoint = file_.text(key::kEndpoint, d.endpoint);
    s.key = file_.text(key::kKey, d.key);
    s.temperature = static_cast<float>(file_.number(key::kTemperature, static_cast<double>(d.temperature)));
    s.tool_rounds = file_.integer(key::kRounds, d.tool_rounds);
    s.context_tokens = whole(file_.text(key::kContext), d.context_tokens);
    s.prompt_extras = file_.text(key::kExtras, d.prompt_extras);
    s.reading = consent_from(file_.text(key::kReading), d.reading);
    s.changing = consent_from(file_.text(key::kChanging), d.changing);
    s.replacing = consent_from(file_.text(key::kReplacing), d.replacing);
    s.compacts = file_.flag(key::kCompacts, d.compacts);
    s.libalex = file_.flag(key::kLibalex, d.libalex);
    s.writes = agent::write_policy(file_.text(key::kWrites), d.writes);
    return s;
}

void SettingsStore::write(const Settings& s) {
    const std::lock_guard lock(mutex_);
    file_.set(key::kEndpoint, s.endpoint);
    file_.set(key::kKey, s.key);
    file_.set_float(key::kTemperature, s.temperature);
    file_.set(key::kRounds, s.tool_rounds);
    file_.set(key::kContext, std::to_string(s.context_tokens));
    file_.set(key::kExtras, s.prompt_extras);
    file_.set(key::kReading, name_of(s.reading));
    file_.set(key::kChanging, name_of(s.changing));
    file_.set(key::kReplacing, name_of(s.replacing));
    file_.set(key::kCompacts, s.compacts);
    file_.set(key::kLibalex, s.libalex);
    file_.set(key::kWrites, agent::name_of(s.writes));
    file_.save();
}

}  // namespace mason::editor::assistant
