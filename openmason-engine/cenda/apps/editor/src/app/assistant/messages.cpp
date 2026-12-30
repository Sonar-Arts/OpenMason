#include "app/assistant/messages.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "assistant/text.hpp"
#include "omformat/image.hpp"
#include "view/gl.hpp"

#include <algorithm>
#include <span>

namespace mason::editor {

using namespace assistant;

namespace {

constexpr std::size_t kLongestThought = 8'000, kLongestArguments = 2'000, kLongestResult = 4'000;

void dim(const char* text) { ImGui::TextDisabled("%s", text); }

void wrapped(const std::string& text) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text.c_str(), text.c_str() + text.size());
    ImGui::PopTextWrapPos();
}

void wrapped(const std::string& text, ImVec4 color) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    wrapped(text);
    ImGui::PopStyleColor();
}

void gap(bool first) {
    if (first) return ImGui::Spacing();
    ImGui::Dummy({0, points(6)});
    ImVec4 line = ImGui::GetStyleColorVec4(ImGuiCol_Separator);
    line.w *= 0.5f;
    ImGui::PushStyleColor(ImGuiCol_Separator, line);
    ImGui::Separator();
    ImGui::PopStyleColor();
    ImGui::Dummy({0, points(2)});
}

// Something long that is folded at first.
void folded(const char* title, const std::string& text, std::size_t place) {
    if (!ImGui::TreeNodeEx((std::string(title) + "##" + std::to_string(place)).c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) return;
    wrapped(ascii(clipped(text, kLongestThought)), ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TreePop();
}

// Code, to be copied.
void draw_code(const std::string& code, const std::string& id) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
    const auto lines = static_cast<float>(std::ranges::count(code, '\n') + 1);
    ImGui::BeginChild(("##code" + id).c_str(), {0, points(std::min(260.f, 24 + 17 * lines))}, ImGuiChildFlags_Borders);
    ImGui::TextUnformatted(ascii(code).c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (ImGui::SmallButton(("Copy##code" + id).c_str())) ImGui::SetClipboardText(code.c_str());
}

struct Mark {
    const char* text;
    ImVec4 color;
};
Mark mark_of(CallStatus s) {
    switch (s) {
        case CallStatus::ok: return {"[ok]", tone(Tone::success)};
        case CallStatus::error: return {"[err]", tone(Tone::error)};
        case CallStatus::denied: return {"[denied]", tone(Tone::warning)};
        case CallStatus::running: return {"[run]", ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive)};
        case CallStatus::awaiting_approval: return {"[?]", tone(Tone::warning)};
        case CallStatus::pending: break;
    }
    return {"[..]", ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)};
}

}  // namespace

ImVec4 between(ImGuiCol from, ImVec4 to, float t) {
    const ImVec4 c = ImGui::GetStyleColorVec4(from);
    return {c.x + (to.x - c.x) * t, c.y + (to.y - c.y) * t, c.z + (to.z - c.z) * t, 1};
}

void ChatMessages::draw(const std::vector<MessagePtr>& messages) {
    prose_.begin_frame();
    for (std::size_t i = 0; i < messages.size(); ++i) draw_message(*messages[i], i);
    prose_.end_frame();
}

// place: in the conversation. What is unfolded there stays so, also for another conversation, as in the Java editor.
void ChatMessages::draw_message(const Message& m, std::size_t place) {
    const bool first = place == 0;
    const float indent = points(10);
    switch (m.role) {
        case Role::tool: return;  // its result is with the call
        case Role::system:
            gap(first);
            folded("Compacted summary", m.text, place);
            return;
        case Role::user:
            gap(first);
            ImGui::TextColored(between(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_Text), 0.3f), "You");
            ImGui::Indent(indent);
            draw_text(m);
            ImGui::Unindent(indent);
            return;
        case Role::assistant: break;
    }
    if (!m.text.empty() || !m.reasoning.empty() || !m.calls.empty()) {
        gap(first);
        ImGui::TextUnformatted("Assistant");
        ImGui::Indent(indent);
        if (!m.reasoning.empty()) folded("Thinking", m.reasoning, place);
        if (!m.text.empty()) draw_text(m);
        for (std::size_t i = 0; i < m.calls.size(); ++i) draw_call(m, i, place);
        ImGui::Unindent(indent);
    }
    if (m.notice) wrapped(ascii(*m.notice), tone(Tone::warning));
}

void ChatMessages::draw_text(const Message& m) {
    const std::string id = std::to_string(m.id) + "_";
    if (prose_.works()) {
        prose_.draw(m, std::max(60.f, ImGui::GetContentRegionAvail().x / ChatProse::scale() - 4), [&](const Block& code, int i) { draw_code(code.body, id + std::to_string(i)); });
        return;
    }
    int i = 0;
    for (const Block& b : parse_markdown(m.text)) {
        if (b.kind == Block::Kind::code) {
            draw_code(b.body, id + std::to_string(i++));
            continue;
        }
        std::string line(static_cast<std::size_t>(b.kind == Block::Kind::bullet ? b.level * 2 : 0), ' ');
        if (!b.marker.empty()) line += b.marker + " ";
        for (const Span& s : b.spans) line += s.text;
        wrapped(ascii(line));
    }
}

void ChatMessages::draw_call(const Message& m, std::size_t at, std::size_t place) {
    const ToolCall& call = m.calls[at];
    const std::string id = std::to_string(m.id) + "_" + std::to_string(at);
    const Mark mark = mark_of(call.status);
    ImGui::PushStyleColor(ImGuiCol_Text, mark.color);
    const bool open = ImGui::TreeNodeEx((std::string(mark.text) + " " + ascii(call.name) + "##call" + std::to_string(place) + "_" + std::to_string(at)).c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
    ImGui::PopStyleColor();
    if (!open) return;
    dim("args:");
    ImGui::SameLine();
    wrapped(ascii(clipped(call.arguments, kLongestArguments)));
    if (call.result) {
        dim("result:");
        wrapped(ascii(clipped(*call.result, kLongestResult)));
        if (ImGui::SmallButton(("Copy result##" + id).c_str())) ImGui::SetClipboardText(call.result->c_str());
    }
    if (call.png) draw_picture(id, *call.png);
    ImGui::TreePop();
}

void ChatMessages::draw_picture(const std::string& id, const std::string& png) {
    const auto [at, fresh] = pictures_.try_emplace(id);
    Picture& p = at->second;
    cenda::omformat::RgbaImage image;
    if (fresh && cenda::omformat::decode_image(std::as_bytes(std::span<const char>(png.data(), png.size())), image)) {
        glGenTextures(1, &p.texture);
        glBindTexture(GL_TEXTURE_2D, p.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        p.width = static_cast<float>(image.width), p.height = static_cast<float>(image.height);
    }
    if (p.texture == 0) return dim("[image could not be decoded]");
    const float scale = std::min(1.f, std::max(points(64), ImGui::GetContentRegionAvail().x - points(8)) / p.width);
    ImGui::Image(static_cast<ImTextureID>(p.texture), {p.width * scale, p.height * scale});
}

void ChatMessages::forget_pictures() {
    for (auto& [id, p] : pictures_) glDeleteTextures(1, &p.texture);
    pictures_.clear();
}

}  // namespace mason::editor
