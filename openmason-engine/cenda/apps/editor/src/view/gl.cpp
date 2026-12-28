#define GLAD_GL_IMPLEMENTATION
#include "view/gl.hpp"

#include "cenda/render.h"

#include <stdexcept>
#include <string>

namespace mason::editor {

void load_gl() {
    if (gladLoadGL(glfwGetProcAddress) < GLAD_MAKE_VERSION(3, 3)) throw std::runtime_error("the graphics driver has no OpenGL 3.3");
    if (cx_gl_load(&glfwGetProcAddress) != CX_OK) throw std::runtime_error(std::string("OpenGL: ") + cx_last_error());
}

}  // namespace mason::editor
