#version 330 core
flat in int vVertex;
uniform int u_scene;

layout (location = 0) out uvec2 picked;

void main() {
    vec2 d = gl_PointCoord - vec2(0.5);
    if (dot(d, d) > 0.25) discard;
    picked = uvec2(vVertex + 1, u_scene);
}
