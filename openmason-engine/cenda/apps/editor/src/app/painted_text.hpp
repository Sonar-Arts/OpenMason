// Letters that are painted instead of written by ImGui, in the sizes the Java editor's painter counts in. For cards.cpp and asset/strip.cpp.
#pragma once

#include <imgui.h>

#include <limits>
#include <string_view>

namespace mason::editor {

// The height of a line of the editor's font, for letters of size 1. Java's painter counts the letters, ImGui the line.
inline constexpr float kFontHeight = 1.32f;

inline float text_width(ImFont* font, float size, std::string_view text) {
    if (text.empty()) return 0.f;
    return font->CalcTextSizeA(size, std::numeric_limits<float>::max(), 0.f, text.data(), text.data() + text.size()).x;
}

inline float font_height(ImFont* font, float size) { return font->CalcTextSizeA(size, std::numeric_limits<float>::max(), 0.f, "Ag").y; }

// How many bytes the letter there has.
inline std::size_t utf8_next(std::string_view text, std::size_t at) {
    if (at >= text.size()) return 0;
    const auto c = static_cast<unsigned char>(text[at]);
    std::size_t n = 1;
    if ((c & 0xe0) == 0xc0) n = 2;
    else if ((c & 0xf0) == 0xe0) n = 3;
    else if ((c & 0xf8) == 0xf0) n = 4;
    if (at + n > text.size()) return 1;
    for (std::size_t i = 1; i < n; ++i) {
        if ((static_cast<unsigned char>(text[at + i]) & 0xc0) != 0x80) return 1;
    }
    return n;
}

}  // namespace mason::editor
