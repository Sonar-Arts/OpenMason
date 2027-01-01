#include "view/gl_state.hpp"

// Compiled again: libmason_paint does not export it, and the editor is also built where there is none.
#include "../../../../native/paint/src/gl_state.cpp"

namespace mason::editor {

namespace {
gl::State read() {
    static const bool loaded = gl::load(glfwGetProcAddress);  // load_gl() has seen to it that the driver has them
    static_cast<void>(loaded);
    return {};
}
}  // namespace

KeepGlState::KeepGlState() : state_(read()) {}

}  // namespace mason::editor
