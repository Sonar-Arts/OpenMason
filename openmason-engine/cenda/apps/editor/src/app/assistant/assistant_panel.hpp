// The assistant's panel: whether its server is there, how full the context is, the conversation, the question it may have, and where one writes to it.
// The Java editor's AssistantPaneImGui.
#pragma once

#include "app/assistant/messages.hpp"
#include "assistant/assistant.hpp"

namespace mason::editor {

class AssistantPanel {
public:
    explicit AssistantPanel(assistant::Assistant& assistant) : assistant_(assistant) {}
    // Begins and ends its window. shown: its cross takes it away.
    void draw(const char* window, bool& shown);

private:
    void draw_header(const assistant::Chat& chat);
    void draw_context(const assistant::Chat& chat);
    void draw_conversation(const assistant::Chat& chat, float height);
    void draw_question();
    void draw_input(float height);
    float input_height() const;
    void enter(const std::string& text);  // a command, or words for the model

    assistant::Assistant& assistant_;
    ChatMessages messages_;
    std::string input_;
    bool always_ = false;
    double asked_ = -1000;             // when the server was asked last
    std::weak_ptr<assistant::Chat> seen_;
    std::uint64_t seen_revision_ = 0;
    bool follows_ = true;              // the end of the conversation, until somebody scrolls up
    int sent_ = 0;                     // a new field each time: ImGui keeps what is typed into the one that is used
    bool focus_ = false;
};

}  // namespace mason::editor
