// The messages of a chat, one under the other: who said it, the text, what the model thought, the tools it called with what they gave. The Java
// editor's ChatMessageRenderer.
#pragma once

#include "app/assistant/prose.hpp"

namespace mason::editor {

class ChatMessages {
public:
    ChatMessages() = default;
    ~ChatMessages() { forget_pictures(); }
    ChatMessages(const ChatMessages&) = delete;
    ChatMessages& operator=(const ChatMessages&) = delete;

    void draw(const std::vector<assistant::MessagePtr>& messages);
    void forget_pictures();  // of tools

private:
    struct Picture {
        unsigned texture = 0;  // 0: it cannot be read
        float width = 0, height = 0;
    };
    void draw_message(const assistant::Message& m, std::size_t place);
    void draw_call(const assistant::Message& m, std::size_t at, std::size_t place);
    void draw_picture(const std::string& id, const std::string& png);
    void draw_text(const assistant::Message& m);

    ChatProse prose_;
    std::map<std::string, Picture> pictures_;
};

// A colour on its way from one of the style's to another, without its transparency.
ImVec4 between(ImGuiCol from, ImVec4 to, float t);

}  // namespace mason::editor
