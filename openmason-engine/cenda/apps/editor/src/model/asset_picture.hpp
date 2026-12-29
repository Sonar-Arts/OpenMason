// The small pictures of files in the project browser, pixel for pixel the Java editor's (ThumbnailGL, ModelThumbnailRenderer,
// OMTThumbnailRenderer).
#pragma once

#include "omformat/image.hpp"

#include <string_view>

namespace mason::editor {

// What stands for a model: the picture on its face 0, else its first one, else the first layer of its own texture. Empty when it
// has none. Throws when the file cannot be read.
cenda::omformat::RgbaImage model_picture(std::string_view omo);
// The visible layers of a texture over each other, whatever their opacity.
cenda::omformat::RgbaImage texture_picture(std::string_view omt);
// Stretched to a square, over a checker so that what is empty looks empty, in a thin frame.
cenda::omformat::RgbaImage framed_picture(const cenda::omformat::RgbaImage& image, int size);

}  // namespace mason::editor
