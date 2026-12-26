#version 330 core
layout (location = 0) in vec3 aPos;
#include "/shaders/model/skin.glsl"

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

void main() {
    gl_Position = projection * view * model * skinPosition(morphPosition(aPos));
}
