#include "app/assistant/assistant_page.hpp"

#include "app/cards.hpp"
#include "app/preference_rows.hpp"
#include "app/ui.hpp"
#include "assistant/libalex.hpp"
#include "assistant/llm.hpp"
#include "assistant/text.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <limits>

namespace mason::editor {

using namespace assistant;

namespace {

constexpr std::array<const char*, 3> kApprovalNames{"Auto-approve", "Ask", "Deny"};  // of kConsents

void about(const char* text) {
    ImGui::TextWrapped("%s", text);
    ImGui::Spacing();
}

void choose(const char* label, Consent& value) {
    int at = static_cast<int>(value);
    if (rows::combo(label, "", kApprovalNames, at)) value = kConsents[static_cast<std::size_t>(at)];
}

std::string test(const Settings& s) {
    try {
        const auto models = Server(s.endpoint, s.key).models();
        return models.empty() ? "reachable, no models served" : "OK - serving " + models.front();
    } catch (const std::exception& e) {
        return std::string("failed: ") + e.what();
    }
}

}  // namespace

void AssistantPage::set(const Settings& s) {
    s_ = s;
    context_ = static_cast<int>(std::min<long long>(std::numeric_limits<int>::max(), s.context_tokens));
    tested_.clear();
}

void AssistantPage::read() {
    set(store_.read());
    sure_ = s_.replacing == Consent::automatic;
    has_libalex_ = find_libalex(home_).has_value();
}

void AssistantPage::apply() {
    if (s_.replacing == Consent::automatic && !sure_) s_.replacing = Consent::ask;
    Settings s = s_;
    s.endpoint = trimmed(s.endpoint);
    s.tool_rounds = std::max(1, s.tool_rounds);
    s.context_tokens = std::max(0, context_);
    store_.write(s);
}

void AssistantPage::draw() {
    draw_server();
    rows::section("Behavior");
    rows::slider("Temperature", "", s_.temperature, 0, 1.5f, "%.2f");
    rows::whole_slider("Max tool iterations", "", s_.tool_rounds, 1, 100);
    rows::whole("Context override (tokens)", "0 = use the model's known context window", context_, 4096);
    rows::checkbox("Auto-compact context",
                   "When a chat passes ~75% of the context window, fold older messages into a model-written summary automatically. /compact in the chat does it on demand.", s_.compacts);
    draw_approvals();

    rows::section("Agent File Writes");
    about("When a model (this assistant or an external MCP client) saves or exports a file, the in-app Save Sheet asks you to pick the target. Writes outside the project, game "
          "resources and exports folders are always refused.");
    std::array<const char*, agent::kWritePolicies.size()> policies{};
    std::ranges::transform(agent::kWritePolicies, policies.begin(), [](agent::WritePolicy p) { return agent::label_of(p).data(); });
    int policy = static_cast<int>(s_.writes);
    if (rows::combo("Ask policy",
                    "Ask for every write / ask only for overwrites and game resources (default) / ask only for game resources (overwrite:true replaces silently).", policies, policy)) {
        s_.writes = agent::kWritePolicies[static_cast<std::size_t>(policy)];
    }

    rows::section("Knowledge");
    ImGui::BeginDisabled(!has_libalex_);
    rows::checkbox(has_libalex_ ? "Enable libalex knowledge_search" : "Enable libalex knowledge_search (not detected)",
                   has_libalex_ ? "Takes effect on next launch (tool registration is startup-time)"
                                : "No libalex launch config found (~/.pi/agent/libalex.json or ~/.claude.json mcpServers.libalex)",
                   s_.libalex);
    ImGui::EndDisabled();

    rows::section("System Prompt Extras");
    ImGui::TextWrapped("Appended verbatim to the assistant's system prompt.");
    ImGui::InputTextMultiline("##assistantExtras", &s_.prompt_extras, {-1, points(90)});

    if (PreferencesWindow::reset_button()) {
        set({});
        sure_ = false;
    }
}

void AssistantPage::draw_server() {
    rows::section("Local LLM Server");
    about("OpenAI-compatible endpoint (vLLM, SGLang). The served model is discovered automatically - only one model runs per port. Applied on OK/Apply.");
    rows::text("Endpoint", "", s_.endpoint);
    rows::text("API key", "", s_.key, ImGuiInputTextFlags_Password);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + points(rows::kLabels));
    if (ImGui::Button("Test connection") && !test_.valid()) {
        tested_ = "probing...";
        test_ = std::async(std::launch::async, test, s_);
    }
    if (test_.valid() && test_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) tested_ = ascii(test_.get());
    if (tested_.empty()) return;
    ImGui::SameLine();
    const bool good = tested_.starts_with("OK"), bad = tested_.starts_with("failed");
    ImGui::PushStyleColor(ImGuiCol_Text, good ? tone(Tone::success) : bad ? tone(Tone::error) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(tested_.c_str());
    ImGui::PopStyleColor();
}

void AssistantPage::draw_approvals() {
    rows::section("Tool Approval");
    about("What the assistant may do without asking. Unknown tools count as 'Mutating'. 'Requires authorization' covers actions that replace your working model (e.g. asset_open).");
    choose("Read-only tools", s_.reading);
    choose("Mutating tools", s_.changing);
    choose("Requires authorization", s_.replacing);
    if (s_.replacing != Consent::automatic || sure_) return;
    toned_text(Tone::warning, "Auto-approving authorization-level actions lets the assistant replace your open model without asking.");
    ImGui::Checkbox("I understand - allow auto-approve##assistantAuthConfirm", &sure_);
}

}  // namespace mason::editor
