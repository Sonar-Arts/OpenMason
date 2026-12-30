// The little markdown models write in a chat: paragraphs, headings, lists, fenced code, **bold** and `code`. Everything else stays as it is written.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace mason::editor::assistant {

struct Span {
    std::string text;
    bool bold = false, code = false;
    friend bool operator==(const Span&, const Span&) = default;
};

struct Block {
    enum class Kind { paragraph, heading, bullet, code };
    Kind kind = Kind::paragraph;
    std::vector<Span> spans = {};
    int level = 0;            // of a heading: 1 to 3; of a bullet: how far it is indented, 0 to 3
    std::string marker = {};  // of a bullet: "•" or "3."
    std::string body = {}, language = {};  // of code
    friend bool operator==(const Block&, const Block&) = default;
};

std::vector<Block> parse_markdown(std::string_view text);

}  // namespace mason::editor::assistant
