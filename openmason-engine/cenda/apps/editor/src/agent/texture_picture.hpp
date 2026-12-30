// A texture as a picture for somebody who looks at it through a model of vision: a few pixels become large squares, what is transparent lies on a
// checkerboard of half their size, and a grid with rulers says where each of them is. As the Java editor draws it, pixel for pixel.
#pragma once

#include "agent/tool.hpp"
#include "paint/pixels.hpp"

namespace mason::editor::agent {

struct CanvasPicture {
    enum class Behind { checker, nothing, color };
    int size = 1024;  // of the longer side, about: 64 to 2048, and small textures get 40 a pixel where that fits
    bool grid = false;
    Behind behind = Behind::checker;
    paint::Color color = paint::kBlack;

    // max_size, grid, background. Throws Refusal.
    static CanvasPicture of(const Value& args);
    paint::Pixels draw(const paint::Pixels& texture) const;
    std::string png(const paint::Pixels& texture) const;
};

}  // namespace mason::editor::agent
