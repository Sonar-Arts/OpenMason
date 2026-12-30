#include "assistant/markdown.hpp"

#include "assistant/text.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace mason::editor::assistant {

namespace {

constexpr std::string_view kFence = "```";

std::vector<std::string_view> split(std::string_view text, std::string_view at) {
    std::vector<std::string_view> out;
    for (std::size_t end; (end = text.find(at)) != std::string_view::npos; text.remove_prefix(end + at.size())) out.push_back(text.substr(0, end));
    out.push_back(text);
    return out;
}

std::vector<Span> spans_of(std::string_view text) {
    std::vector<Span> out;
    std::string plain;
    const auto flush = [&] {
        if (!plain.empty()) out.push_back({std::exchange(plain, {})});
    };
    for (std::size_t i = 0; i < text.size();) {
        // A mark without its partner is only a letter.
        const auto marked = [&](std::string_view mark, bool bold) {
            if (!text.substr(i).starts_with(mark)) return false;
            const std::size_t from = i + mark.size(), end = text.find(mark, from);
            if (end == std::string_view::npos || end == from) return false;
            flush();
            out.push_back({std::string(text.substr(from, end - from)), bold, !bold});
            i = end + mark.size();
            return true;
        };
        if (!marked("**", true) && !marked("`", false)) plain += text[i++];
    }
    flush();
    return out;
}

int heading_level(std::string_view line) {
    const std::size_t n = std::min(line.find_first_not_of('#'), line.size());
    return n >= 1 && n <= 3 && n < line.size() && line[n] == ' ' ? static_cast<int>(n) : 0;
}

// The marker and what comes after it.
std::optional<std::pair<std::string, std::string_view>> bullet(std::string_view line) {
    if (line.size() > 2 && line[1] == ' ' && (line[0] == '-' || line[0] == '*' || line[0] == '+')) return std::pair(std::string("•"), trimmed(line.substr(2)));
    const std::size_t dot = line.find(". ");
    if (dot == std::string_view::npos || dot < 1 || dot > 3) return std::nullopt;
    if (!std::ranges::all_of(line.substr(0, dot), [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
    return std::pair(std::string(line.substr(0, dot + 1)), trimmed(line.substr(dot + 2)));
}

void add_prose(std::string_view prose, std::vector<Block>& out) {
    std::string paragraph;
    const auto flush = [&] {
        if (!paragraph.empty()) out.push_back({.kind = Block::Kind::paragraph, .spans = spans_of(paragraph)});
        paragraph.clear();
    };
    for (const std::string_view raw : split(prose, "\n")) {
        const std::string_view line = trimmed_right(raw), text = trimmed_left(line);
        if (text.empty()) {
            flush();
        } else if (const int level = heading_level(text)) {
            flush();
            out.push_back({.kind = Block::Kind::heading, .spans = spans_of(trimmed(text.substr(static_cast<std::size_t>(level)))), .level = level});
        } else if (const auto b = bullet(text)) {
            flush();
            out.push_back({.kind = Block::Kind::bullet, .spans = spans_of(b->second), .level = static_cast<int>(std::min<std::size_t>(3, (line.size() - text.size()) / 2)), .marker = b->first});
        } else {
            if (!paragraph.empty()) paragraph += '\n';
            paragraph += text;
        }
    }
    flush();
}

Block code_block(std::string_view segment) {
    Block out{.kind = Block::Kind::code};
    if (const std::size_t end = segment.find('\n'); end != std::string_view::npos) {
        const std::string_view first = trimmed(segment.substr(0, end));
        if (!first.empty() && !first.contains(' ') && utf16_length(first) <= 16) {
            out.language = first;
            segment.remove_prefix(end + 1);
        }
    }
    out.body = segment.substr(0, segment.find_last_not_of("\r\n") + 1);
    return out;
}

}  // namespace

std::vector<Block> parse_markdown(std::string_view text) {
    std::vector<Block> out;
    if (blank(text)) return out;
    const auto parts = split(text, kFence);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i % 2 == 1) out.push_back(code_block(parts[i]));
        else add_prose(parts[i], out);
    }
    return out;
}

}  // namespace mason::editor::assistant
