// Text that goes between C++ and Java. Here it is UTF-8; Java counts, cuts and hashes it in UTF-16 units, and what it makes of broken UTF-8 is a
// rule of its own.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace mason::host {

// String.length() of well formed UTF-8: a character over U+FFFF counts as two.
inline int32_t utf16_units(std::string_view utf8) {
    int32_t units = 0;
    for (const char c : utf8) {
        const auto b = static_cast<unsigned char>(c);
        if ((b & 0xC0) != 0x80) units += b >= 0xF0 ? 2 : 1;
    }
    return units;
}

namespace detail {

inline bool utf8_follows(int b) { return (b & 0xC0) == 0x80; }

// The second byte of four cannot be one.
inline bool utf8_no_second_of_four(int b1, int b2) {
    return (b1 == 0xF0 && (b2 < 0x90 || b2 > 0xBF)) || (b1 == 0xF4 && (b2 & 0xF0) != 0x80) || !utf8_follows(b2);
}

struct Utf8Piece {
    size_t bytes;
    bool good;
};

// The character at the start of `n` > 0 bytes, or how many of them Java replaces by one U+FFFD.
inline Utf8Piece utf8_piece(const unsigned char* s, size_t n) {
    const int b = s[0];
    if (b < 0x80) return {1, true};
    if (b >= 0xC2 && b <= 0xDF) return n > 1 && utf8_follows(s[1]) ? Utf8Piece{2, true} : Utf8Piece{1, false};
    if (b >= 0xE0 && b <= 0xEF) {
        if (n > 1 && ((b == 0xE0 && (s[1] & 0xE0) == 0x80) || !utf8_follows(s[1]))) return {1, false};
        if (n < 3) return {n, false};
        if (!utf8_follows(s[2])) return {2, false};
        return {3, b != 0xED || s[1] < 0xA0};  // half of a pair is no character, and goes as a whole
    }
    if (b >= 0xF0 && b <= 0xF4) {
        if (n > 1 && utf8_no_second_of_four(b, s[1])) return {1, false};
        if (n < 3) return {n, false};
        if (!utf8_follows(s[2])) return {2, false};
        if (n < 4 || !utf8_follows(s[3])) return {3, false};
        return {4, true};
    }
    return {1, false};
}

}  // namespace detail

// new String(bytes, UTF_8): broken sequences become U+FFFD, as many of them as Java makes.
inline std::string repaired_utf8(std::string_view bytes) {
    const auto* s = reinterpret_cast<const unsigned char*>(bytes.data());
    const size_t n = bytes.size();
    std::string out;
    out.reserve(n);
    size_t good_from = 0;
    for (size_t i = 0; i < n;) {
        const detail::Utf8Piece piece = detail::utf8_piece(s + i, n - i);
        if (!piece.good) {
            out.append(bytes, good_from, i - good_from);
            out += "\xEF\xBF\xBD";
            good_from = i + piece.bytes;
        }
        i += piece.bytes;
    }
    out.append(bytes, good_from, n - good_from);
    return out;
}

// The units themselves. Broken UTF-8 is repaired first.
inline std::u16string to_utf16(std::string_view utf8) {
    std::u16string out;
    out.reserve(utf8.size());
    const auto* s = reinterpret_cast<const unsigned char*>(utf8.data());
    for (size_t i = 0; i < utf8.size();) {
        const detail::Utf8Piece piece = detail::utf8_piece(s + i, utf8.size() - i);
        uint32_t point = 0xFFFD;
        if (piece.good) {
            point = piece.bytes == 1 ? s[i] : s[i] & (0xFFu >> (piece.bytes + 1));
            for (size_t k = 1; k < piece.bytes; k++) point = point << 6 | (s[i + k] & 0x3Fu);
        }
        if (point >= 0x10000) {
            out += static_cast<char16_t>(0xD7C0u + (point >> 10));
            out += static_cast<char16_t>(0xDC00u + (point & 0x3FFu));
        } else {
            out += static_cast<char16_t>(point);
        }
        i += piece.bytes;
    }
    return out;
}

// String.getBytes(UTF_8): half a pair becomes '?'.
inline std::string from_utf16(std::u16string_view units) {
    std::string out;
    out.reserve(units.size());
    for (size_t i = 0; i < units.size(); i++) {
        uint32_t point = units[i];
        if (point >= 0xD800 && point < 0xE000) {
            const bool pair = point < 0xDC00 && i + 1 < units.size() && units[i + 1] >= 0xDC00 && units[i + 1] < 0xE000;
            if (!pair) {
                out += '?';
                continue;
            }
            point = 0x10000 + ((point - 0xD800) << 10) + (static_cast<uint32_t>(units[++i]) - 0xDC00);
        }
        if (point < 0x80) {
            out += static_cast<char>(point);
        } else if (point < 0x800) {
            out += static_cast<char>(0xC0 | point >> 6);
            out += static_cast<char>(0x80 | (point & 0x3F));
        } else if (point < 0x10000) {
            out += static_cast<char>(0xE0 | point >> 12);
            out += static_cast<char>(0x80 | (point >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (point & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | point >> 18);
            out += static_cast<char>(0x80 | (point >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (point >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (point & 0x3F));
        }
    }
    return out;
}

// The first `most` units of a text, as String.substring cuts it: half a pair that stays behind goes out as '?'.
inline std::string first_units(std::string utf8, int32_t most) {
    if (utf16_units(utf8) <= most) return utf8;
    return from_utf16(std::u16string_view(to_utf16(utf8)).substr(0, static_cast<size_t>(most)));
}

}  // namespace mason::host
