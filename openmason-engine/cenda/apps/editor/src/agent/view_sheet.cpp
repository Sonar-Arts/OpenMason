#include "agent/view_sheet.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace mason::editor::agent {

namespace {

constexpr int kWide = 5, kHigh = 7;  // of a letter; one more is free behind it
constexpr unsigned char kFrame[3]{64, 64, 64}, kBlack[3]{0, 0, 0}, kYellow[3]{255, 255, 0};

struct Letter {
    char of;
    std::array<std::uint8_t, kHigh> rows;  // the highest of five bits is at the left
};
constexpr Letter kLetters[] = {
    {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},      {'2', {14, 17, 1, 2, 4, 8, 31}},  {'3', {31, 2, 4, 2, 1, 17, 14}},
    {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 30, 1, 1, 17, 14}},   {'6', {6, 8, 16, 30, 17, 17, 14}}, {'7', {31, 1, 2, 4, 8, 8, 8}},
    {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 2, 12}},   {'.', {0, 0, 0, 0, 0, 12, 12}},   {'-', {0, 0, 0, 31, 0, 0, 0}},
    {'f', {6, 9, 8, 28, 8, 8, 8}},       {'s', {0, 0, 14, 16, 14, 1, 30}},
};

}  // namespace

void ViewSheet::put(int x, int y, const unsigned char (&color)[3]) {
    if (x < 0 || y < 0 || x >= sheet_.width || y >= sheet_.height) return;
    std::copy_n(color, 3, sheet_.pixels.begin() + (static_cast<std::ptrdiff_t>(y) * sheet_.width + x) * 4);
}

void ViewSheet::write(int x, int y, int scale, std::string_view text, const unsigned char (&color)[3]) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto letter = std::ranges::find(kLetters, text[i], &Letter::of);
        if (letter == std::end(kLetters)) continue;
        const int left = x + static_cast<int>(i) * (kWide + 1) * scale;
        for (int v = 0; v < kHigh * scale; ++v) {
            for (int u = 0; u < kWide * scale; ++u) {
                if (letter->rows[static_cast<std::size_t>(v / scale)] >> (kWide - 1 - u / scale) & 1) put(left + u, y + v, color);
            }
        }
    }
}

void ViewSheet::add(const Image& picture, std::string_view text) {
    const int w = picture.width, h = picture.height;
    if (count_ == 0) {
        sheet_.width = w * columns_;
        sheet_.height = h * ((pictures_ + columns_ - 1) / columns_);
        sheet_.pixels.assign(static_cast<std::size_t>(sheet_.width) * static_cast<std::size_t>(sheet_.height) * 4, 0);
        for (std::size_t i = 3; i < sheet_.pixels.size(); i += 4) sheet_.pixels[i] = 255;
    }
    const int x = count_ % columns_ * w, y = count_ / columns_ * h;
    ++count_;
    for (int row = 0; row < h; ++row) {
        std::copy_n(picture.pixels.begin() + static_cast<std::ptrdiff_t>(row) * w * 4, w * 4,
                    sheet_.pixels.begin() + (static_cast<std::ptrdiff_t>(y + row) * sheet_.width + x) * 4);
    }
    for (int i = 0; i < w; ++i) put(x + i, y, kFrame), put(x + i, y + h - 1, kFrame);
    for (int i = 0; i < h; ++i) put(x, y + i, kFrame), put(x + w - 1, y + i, kFrame);
    const int scale = std::max(1, (std::max(12, h / 14) + 5) / 10);  // of a letter as high as in the Java editor
    write(x + 9, y + 9, scale, text, kBlack);
    write(x + 8, y + 8, scale, text, kYellow);
}

}  // namespace mason::editor::agent
