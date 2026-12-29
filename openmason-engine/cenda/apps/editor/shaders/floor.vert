#version 330 core
// The floor of the previews: 40 x 40 blocks. floor.frag has the rest.
uniform mat4 u_viewProj;
uniform float u_height;
out vec2 v_xz;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 40.0 - 20.0;
    v_xz = c;
    gl_Position = u_viewProj * vec4(c.x, u_height, c.y, 1.0);
}
