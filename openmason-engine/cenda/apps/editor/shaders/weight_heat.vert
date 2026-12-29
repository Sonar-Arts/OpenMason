#version 330 core
// The weights of one joint over the model (view/weight_heat.hpp).
layout (location = 0) in vec3 aPos;
layout (location = 1) in float aWeight;
uniform mat4 u_mvp;
out float vWeight;
void main() {
    vWeight = aWeight;
    gl_Position = u_mvp * vec4(aPos, 1.0);
}
