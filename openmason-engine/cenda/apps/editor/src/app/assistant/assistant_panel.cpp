#include "app/assistant/assistant_panel.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "assistant/text.hpp"
#include "core/files.hpp"

#include <imgui_stdlib.h>

#include <algorithm>

namespace mason::editor {

using namespace assistant;

namespace {

constexpr double kProbeSeconds = 15;
constexpr float kButton = 68, kBeside = 76;  // "Send", and what the field leaves for it
constexpr int kMostLines = 6;                // then the field scrolls
constexpr std::size_t kLongestArguments = 220;

std::string doing(const std::vector<MessagePtr>& messages) {
    if (messages.empty()) return "thinking";
    const Message& last = *messages.back();
    if (last.role == Role::tool) return "reading tool result";
    if (last.role != Role::assistant || (!last.reasoning.empty() && last.text.empty())) return "thinking";
    const auto running = std::ranges::find(last.calls, CallStatus::running, &ToolCall::status);
    if (running != last.calls.end()) return "running " + running->name;
    return last.text.empty() ? "thinking" : "responding";
}

}  // namespace

void AssistantPanel::draw(const char* window, bool& shown) {
    if (!shown) return;
    if (const double now = ImGui::GetTime(); now - asked_ > kProbeSeconds) {
        asked_ = now;
        assistant_.probe();
    }
    if (ImGui::Begin(window, &shown)) {
        const auto chat = assistant_.chat();
        if (chat != seen_.lock()) {
            messages_.forget_pictures();
            seen_ = chat;
            seen_revision_ = ~std::uint64_t{0};
        }
        draw_header(*chat);
        ImGui::Separator();
        const float input = input_height();
        draw_conversation(*chat, ImGui::GetContentRegionAvail().y - input - points(8));
        draw_input(input);
    }
    ImGui::End();
}

void AssistantPanel::draw_header(const Chat& chat) {
    const Assistant::Probe probe = assistant_.last_probe();
    if (probe.online) {
        ImGui::TextColored(tone(Tone::success), "*");
        ImGui::SameLine();
        ImGui::TextUnformatted(ascii(probe.model).c_str());
        if (const std::string used = chat.model(); !used.empty() && used != probe.model) {
            ImGui::SameLine();
            ImGui::TextColored(tone(Tone::warning), "(chat used %s - next turn adopts)", ascii(used).c_str());
        }
    } else {
        ImGui::TextColored(tone(Tone::error), "* offline");
        if (ImGui::IsItemHovered() && !probe.error.empty()) ImGui::SetTooltip("%s", ascii(probe.error).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Retry")) assistant_.probe();
    }
    draw_context(chat);
    ImGui::SameLine(std::max(points(200), ImGui::GetContentRegionAvail().x - points(130)));
    if (ImGui::SmallButton("New Chat")) assistant_.begin_new();
    ImGui::SameLine();
    if (ImGui::SmallButton("History")) ImGui::OpenPopup("##chatHistory");
    if (!ImGui::BeginPopup("##chatHistory")) return;
    const std::vector<std::string> saved = assistant_.files().list();
    if (saved.empty()) ImGui::TextDisabled("No saved chats");
    for (const std::string& name : saved) {
        if (ImGui::Selectable(name.c_str())) assistant_.load(name);
    }
    ImGui::EndPopup();
}

void AssistantPanel::draw_context(const Chat& chat) {
    const long long used = chat.prompt_tokens(), limit = assistant_.context_limit();
    if (limit <= 0) return;
    ImGui::SameLine();
    const float full = std::min(1.f, static_cast<float>(used) / static_cast<float>(limit));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, tone(full < 0.6f ? Tone::success : full < 0.85f ? Tone::warning : Tone::error));
    ImGui::ProgressBar(full, {points(110), points(15)}, (grouped(used) + " / " + grouped(limit)).c_str());
    ImGui::PopStyleColor();
    if (!ImGui::IsItemHovered()) return;
    ImGui::SetTooltip("Context: %s of %s tokens used (%.0f%%) - %s left\n/compact folds history into a summary; /clear starts fresh", grouped(used).c_str(), grouped(limit).c_str(),
                      static_cast<double>(full * 100), grouped(std::max(0LL, limit - used)).c_str());
}

void AssistantPanel::draw_conversation(const Chat& chat, float height) {
    ImGui::BeginChild("##assistantMessages", {0, height});
    const std::uint64_t revision = chat.revision();
    const auto messages = chat.messages();
    if (messages.empty()) {
        ImGui::TextDisabled("Ask the local model to inspect or edit the open model.\nIt can call every Open Mason tool. Enter sends; Shift+Enter = newline.");
    }
    messages_.draw(messages);
    draw_question();
    if (assistant_.busy() && !assistant_.question()) {
        const auto dots = static_cast<std::size_t>(ImGui::GetTime() * 2.5) % 4;
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, between(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), 0.4f));
        ImGui::TextUnformatted((ascii(doing(messages)) + std::string(dots, '.')).c_str());
        ImGui::PopStyleColor();
    }
    if (ImGui::GetScrollY() < ImGui::GetScrollMaxY() - points(24)) follows_ = false;
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - points(4)) follows_ = true;
    if (follows_ && revision != seen_revision_) ImGui::SetScrollHereY(1);
    seen_revision_ = revision;
    ImGui::EndChild();
}

void AssistantPanel::draw_question() {
    const auto question = assistant_.question();
    if (!question) return;
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, between(ImGuiCol_FrameBg, tone(Tone::warning), 0.18f));
    ImGui::BeginChild("##approvalCard", {0, points(118)}, ImGuiChildFlags_Borders);
    ImGui::TextColored(tone(Tone::warning), "Approval needed");
    ImGui::TextWrapped("The assistant wants to run: %s", ascii(question->tool).c_str());
    std::string arguments = question->arguments;
    if (utf16_length(arguments) > kLongestArguments) arguments = std::string(first_units(arguments, kLongestArguments)) + "...";
    ImGui::TextDisabled("%s", ascii(arguments).c_str());
    const bool yes = primary_button("Approve");
    ImGui::SameLine();
    const bool no = ImGui::Button("Deny");
    ImGui::SameLine();
    ImGui::Checkbox("Always allow this session", &always_);
    if (yes || no) {
        assistant_.answer(yes, yes && always_);
        always_ = false;
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// One line when it is empty, and more as its text wraps.
float AssistantPanel::input_height() const {
    const float letter = std::max(points(4), ImGui::CalcTextSize("M").x), width = std::max(points(60), ImGui::GetContentRegionAvail().x - points(kBeside) - points(24));
    const int columns = std::max(8, static_cast<int>(width / letter));
    int lines = 0;
    for (std::size_t from = 0; from <= input_.size();) {
        const std::size_t end = std::min(input_.find('\n', from), input_.size());
        lines += std::max(1, (static_cast<int>(utf16_length(std::string_view(input_).substr(from, end - from))) + columns - 1) / columns);
        from = end + 1;
    }
    return static_cast<float>(std::clamp(lines, 1, kMostLines)) * ImGui::GetTextLineHeight() + points(14);
}

void AssistantPanel::draw_input(float height) {
    if (std::exchange(focus_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextMultiline(("##assistantInput" + std::to_string(sent_)).c_str(), &input_, {ImGui::GetContentRegionAvail().x - points(kBeside), height},
                              ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_WordWrap);
    const bool entered = ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !ImGui::GetIO().KeyShift;
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (assistant_.busy()) {
        if (ImGui::Button("Stop", {points(kButton), height})) assistant_.cancel();
    } else {
        const bool online = assistant_.last_probe().online;
        ImGui::BeginDisabled(!online);
        const bool pressed = ImGui::Button("Send", {points(kButton), height});
        ImGui::EndDisabled();
        if (!online && ImGui::IsItemHovered()) ImGui::SetTooltip("LLM server offline");
        // The field has taken the Enter as a new line before anybody else sees it; what is trimmed has none at its end.
        if (const std::string text(trimmed(input_)); (pressed || entered) && online && !text.empty()) {
            enter(text);
            input_.clear();
            ++sent_;
            focus_ = follows_ = true;
        }
    }
    ImGui::EndGroup();
}

void AssistantPanel::enter(const std::string& text) {
    const std::string command = lower(text);
    if (command == "/clear") assistant_.begin_new();
    else if (command == "/compact") assistant_.compact();
    else if (command == "/help") assistant_.say("commands: /clear (new chat), /compact (summarize history into a fresh context), /help");
    else if (text.starts_with('/')) assistant_.say("unknown command '" + text + "' — /clear, /compact, /help");
    else assistant_.send(text);
}

}  // namespace mason::editor
