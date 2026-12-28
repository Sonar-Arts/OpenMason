#version 330 core
uniform isamplerBuffer u_triangles;  // face, then the edge on each side
uniform int u_firstTriangle;
uniform int u_scene;

layout (location = 0) out uvec2 picked;  // number + 1, scene

void main() {
    picked = uvec2(texelFetch(u_triangles, u_firstTriangle + gl_PrimitiveID).r + 1, u_scene);
}
