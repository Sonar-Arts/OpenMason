#version 330 core

// The occlusion's depth-aware blur (cx_post, OpenMason #127), one axis at a time at half
// resolution: a 9-tap Gaussian whose taps lose weight as their view distance departs from the
// centre's, so occlusion does not bleed across silhouettes.

in vec2 vUv;

out vec4 fragColor;

uniform sampler2D source;  // r visibility, g view distance
uniform ivec2 axis;        // (1, 0) or (0, 1)
uniform float sharpness;   // how fast a depth difference (relative) drops a tap

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(source, 0);
    vec2 centre = texelFetch(source, p, 0).rg;
    const float weights[5] = float[5](0.2270270270, 0.1945945946, 0.1216216216, 0.0540540541, 0.0162162162);
    float sum = centre.r * weights[0];
    float total = weights[0];
    for (int i = 1; i < 5; i++) {
        for (int s = -1; s <= 1; s += 2) {
            vec2 tap = texelFetch(source, clamp(p + axis * i * s, ivec2(0), size - 1), 0).rg;
            float w = weights[i] * exp(-abs(tap.g - centre.g) / max(centre.g, 1e-3) * sharpness);
            sum += tap.r * w;
            total += w;
        }
    }
    fragColor = vec4(sum / total, centre.g, 0.0, 1.0);
}
