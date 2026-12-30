// Pictures as tools send them.
#pragma once

#include "agent/tool.hpp"
#include "omformat/image.hpp"

namespace mason::editor::agent {

// At most `longest` pixels on its longer side, each the average of what it covers: as java.awt does it (SCALE_AREA_AVERAGING), to the bit.
cenda::omformat::RgbaImage shrunk(const cenda::omformat::RgbaImage& image, int longest);
Picture picture_of(const cenda::omformat::RgbaImage& image);

}  // namespace mason::editor::agent
