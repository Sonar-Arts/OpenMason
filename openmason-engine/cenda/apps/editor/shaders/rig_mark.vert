#version 330 core
// Bones and sockets (view/rig_marks.hpp): flat shapes in the space of the model.
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aColor;
uniform mat4 u_mvp;
flat out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = u_mvp * vec4(aPos, 1.0);
}
