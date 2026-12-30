#include "assistant/text.hpp"

#include <algorithm>
#include <cstdlib>

namespace mason::editor::assistant {

namespace {

constexpr std::string_view kSpace = " \t\n\r\f\v\x1c\x1d\x1e\x1f";

bool continues(char c) { return (static_cast<unsigned char>(c) & 0xc0) == 0x80; }
// How many units the character that begins here is.
std::size_t units_of(char first) { return static_cast<unsigned char>(first) >= 0xf0 ? 2 : 1; }

struct Letter {
    char32_t code;
    std::size_t bytes;
};
Letter letter_at(std::string_view s, std::size_t at) {
    const auto c = static_cast<unsigned char>(s[at]);
    const std::size_t n = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
    if (n == 1) return {c < 0x80 ? char32_t{c} : U'\ufffd', 1};
    if (at + n > s.size()) return {U'\ufffd', 1};
    char32_t code = c & (0xffu >> (n + 1));
    for (std::size_t i = 1; i < n; ++i) {
        if (!continues(s[at + i])) return {U'\ufffd', 1};
        code = code << 6 | (static_cast<unsigned char>(s[at + i]) & 0x3fu);
    }
    return {code, n};
}

const char* typed(char32_t c) {
    switch (c) {
        case 0x2192: return "->";
        case 0x2190: return "<-";
        case 0x2194: return "<->";
        case 0x21d2: return "=>";
        case 0x2013: case 0x2014: case 0x2212: return "-";
        case 0x2018: case 0x2019: return "'";
        case 0x201c: case 0x201d: return "\"";
        case 0x2022: case 0x25cf: case 0x25aa: case 0x25b8: case 0x25b6: return "*";
        case 0x2026: return "...";
        case 0x2713: case 0x2714: return "[ok]";
        case 0x2717: case 0x2718: case 0x2716: return "[x]";
        case 0x00d7: return "x";
        case 0x00b0: return " deg";
        case 0x2248: return "~=";
        case 0x2264: return "<=";
        case 0x2265: return ">=";
        case 0x00b1: return "+/-";
        case 0x00a0: return " ";
        default: return c >= 0x10000 ? "??" : c >= 0x80 && c < 0xa0 ? "" : "?";
    }
}

}  // namespace

std::size_t utf16_length(std::string_view s) {
    std::size_t n = 0;
    for (const char c : s) n += continues(c) ? 0 : units_of(c);
    return n;
}

std::string_view first_units(std::string_view s, std::size_t units) {
    std::size_t at = 0, n = 0;
    while (at < s.size()) {
        n += units_of(s[at]);
        if (n > units) break;
        do ++at;
        while (at < s.size() && continues(s[at]));
    }
    return s.substr(0, at);
}

std::string_view last_units(std::string_view s, std::size_t units) {
    std::size_t from = s.size(), n = 0;
    while (from > 0) {
        std::size_t at = from - 1;
        while (at > 0 && continues(s[at])) --at;
        n += units_of(s[at]);
        if (n > units) break;
        from = at;
    }
    return s.substr(from);
}

std::string_view trimmed_left(std::string_view s) { return s.substr(std::min(s.find_first_not_of(kSpace), s.size())); }
std::string_view trimmed_right(std::string_view s) { return s.substr(0, s.find_last_not_of(kSpace) + 1); }
std::string_view trimmed(std::string_view s) { return trimmed_right(trimmed_left(s)); }
bool blank(std::string_view s) { return trimmed(s).empty(); }

std::string grouped(long long number) {
    std::string s = std::to_string(std::llabs(number));
    for (std::size_t at = s.size(); at > 3;) s.insert(at -= 3, 1, ',');
    return number < 0 ? "-" + s : s;
}

std::string ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t at = 0; at < s.size();) {
        const Letter l = letter_at(s, at);
        at += l.bytes;
        if (l.code < 0x80) out += static_cast<char>(l.code);
        else out += typed(l.code);
    }
    return out;
}

std::string clipped(std::string_view s, std::size_t units) {
    const std::size_t n = utf16_length(s);
    if (n <= units) return std::string(s);
    return std::string(first_units(s, units)) + " …[+" + std::to_string(n - units) + " chars]";
}

}  // namespace mason::editor::assistant
