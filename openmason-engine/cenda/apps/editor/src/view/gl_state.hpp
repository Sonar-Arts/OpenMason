// The GL state around a foreign renderer, read now and put back at the end of the scope. libmason_paint keeps it the same way.
#pragma once

#include "view/gl.hpp"

#include "../../../../native/paint/src/gl_state.hpp"

namespace mason::editor {

class KeepGlState {
public:
    KeepGlState();
    ~KeepGlState() { state_.restore(); }
    KeepGlState(const KeepGlState&) = delete;
    KeepGlState& operator=(const KeepGlState&) = delete;

private:
    const gl::State state_;
};

}  // namespace mason::editor
