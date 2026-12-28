#version 330 core
// Shared by lines, filled faces and round points. Points use the same circular cut-out as picking.
uniform vec4 u_color;
uniform bool u_round;
flat in float v_shown;  // how much of it, 0 to 1

layout (location = 0) out vec4 outColor;

void main() {
    if (u_round) {
        vec2 d = gl_PointCoord - vec2(0.5);
        if (dot(d, d) > 0.25) discard;
    }
    outColor = vec4(u_color.rgb, u_color.a * v_shown);
}
