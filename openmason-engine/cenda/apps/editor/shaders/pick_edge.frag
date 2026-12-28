#version 330 core
flat in int gNumber;
uniform int u_scene;

layout (location = 0) out uvec2 picked;

void main() {
    picked = uvec2(gNumber + 1, u_scene);
}
