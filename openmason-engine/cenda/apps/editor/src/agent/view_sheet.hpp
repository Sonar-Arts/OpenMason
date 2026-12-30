// A contact sheet: pictures of one size beside each other, each with a frame around it and a line of text in its corner.
#pragma once

#include "omformat/image.hpp"

#include <string_view>

namespace mason::editor::agent {

class ViewSheet {
public:
    using Image = cenda::omformat::RgbaImage;
    ViewSheet(int pictures, int columns) : pictures_(pictures), columns_(columns) {}

    // The next one. In the text only digits, 'f', 's', '.' and '-' show.
    void add(const Image& picture, std::string_view text);
    Image take() { return std::move(sheet_); }

private:
    void put(int x, int y, const unsigned char (&color)[3]);
    void write(int x, int y, int scale, std::string_view text, const unsigned char (&color)[3]);

    Image sheet_;
    int pictures_, columns_, count_ = 0;
};

}  // namespace mason::editor::agent
