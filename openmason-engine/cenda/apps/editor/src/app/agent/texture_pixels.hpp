// What is in a texture, back from the graphics card: it waits for whatever still draws into it. The GL state stays as it was.
#pragma once

#include "omformat/image.hpp"

namespace mason::editor {

// `width` x `height` from its (0, 0). upside_down: that is the lowest row of the picture, not its first.
cenda::omformat::RgbaImage pixels_of_texture(unsigned texture, int width, int height, bool upside_down);

}  // namespace mason::editor
