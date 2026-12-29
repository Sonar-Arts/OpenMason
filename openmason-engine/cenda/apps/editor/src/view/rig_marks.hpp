// Draws the shapes of view/rig_shapes.hpp over everything, as if the model were glass.
#pragma once

#include "view/rig_shapes.hpp"

#include <span>

namespace mason::editor {

class RigMarks {
public:
    RigMarks();  // GL; throws std::runtime_error when a shader does not build
    ~RigMarks();
    RigMarks(const RigMarks&) = delete;
    RigMarks& operator=(const RigMarks&) = delete;

    // Leaves the depth test on.
    void draw(const Mat4& model_view_projection, std::span<const RigCorner> corners);

private:
    unsigned program_ = 0, array_ = 0, buffer_ = 0;
};

}  // namespace mason::editor
