// OpenGL 3.3 for what the editor draws itself: the loader GLFW ships (glad, header only). The engine's passes load their own.
#pragma once

#include <glad/gl.h>
// glad first: GLFW then brings no GL header of its own.
#include <GLFW/glfw3.h>

namespace mason::editor {

// With a context current: the editor's functions and the engine's. Throws std::runtime_error when the driver lacks any.
void load_gl();

}  // namespace mason::editor
