#version 330 core
// Lines a block apart on dark ground, fading into the background (the Java editor's PreviewGround).
uniform vec3 u_background;
in vec2 v_xz;
out vec4 o;
void main() {
    vec2 g = abs(fract(v_xz) - 0.5);
    float line = step(0.47, max(g.x, g.y));
    float fade = clamp(1.0 - length(v_xz) / 20.0, 0.0, 1.0);
    vec3 base = vec3(0.16, 0.18, 0.15);
    o = vec4(mix(u_background, base * (1.0 + 0.35 * line), fade), 1.0);
}
