#version 330 core
// Blue 0, cyan, green, yellow, red 1.
in float vWeight;
uniform bool u_solid;  // the brush
uniform vec4 u_color;
out vec4 oColor;

vec3 heat(float w) {
    w = clamp(w, 0.0, 1.0);
    vec3 c0 = vec3(0.05, 0.10, 0.85);
    vec3 c1 = vec3(0.05, 0.75, 0.85);
    vec3 c2 = vec3(0.10, 0.85, 0.15);
    vec3 c3 = vec3(0.95, 0.85, 0.10);
    vec3 c4 = vec3(0.90, 0.10, 0.05);
    if (w < 0.25) return mix(c0, c1, w / 0.25);
    if (w < 0.50) return mix(c1, c2, (w - 0.25) / 0.25);
    if (w < 0.75) return mix(c2, c3, (w - 0.50) / 0.25);
    return mix(c3, c4, (w - 0.75) / 0.25);
}

void main() { oColor = u_solid ? u_color : vec4(heat(vWeight), 0.85); }
