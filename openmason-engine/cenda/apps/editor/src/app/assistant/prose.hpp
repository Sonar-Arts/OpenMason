// The words of a chat, painted by Skia: markdown with every glyph there is, wrapped, bold and `code` in it. The Java editor's look. Fenced code is
// no part of it: that stays ImGui's, to be copied.
#pragma once

#include "assistant/chat.hpp"
#include "assistant/markdown.hpp"
#include "view/ui_surface.hpp"

#include <imgui.h>

#include <map>
#include <memory>
#include <vector>

namespace mason::editor {

class ChatProse {
public:
    // Whether text can be painted here; without that ImGui writes it.
    bool works();

    static float scale();  // of what it paints: the density, where ImGui rounds the size of its letters

    void begin_frame();
    // The message's text at the cursor, `width` wide at the standard size, and what `code` does for every fenced block in it.
    void draw(const assistant::Message& m, float width, const std::function<void(const assistant::Block& code, int index)>& code);
    void end_frame();  // forgets the messages that were not drawn

private:
    struct Line;    // a paragraph and its place
    struct Piece;   // paragraphs one under the other, or a block of code
    struct Layout;  // of a message
    struct Look {   // colours it was laid out in
        ImU32 text = 0, accent = 0, surface = 0;
        friend bool operator==(const Look&, const Look&) = default;
    };
    Layout& layout(const assistant::Message& m, float width);
    Line paragraph(const std::vector<assistant::Span>& spans, float size, bool bold, float indent, float gap, float width, const Look& look);
    void draw_piece(Piece& piece, const assistant::Message& m, float width, const std::string& id);
    static Look look();

    std::shared_ptr<const uidoc::PaintObject> fonts_;
    bool broken_ = false;
    std::map<std::uint64_t, std::shared_ptr<Layout>> layouts_;  // by the message's id
};

}  // namespace mason::editor
