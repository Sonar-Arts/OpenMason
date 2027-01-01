#version 330 core

// Takes the occluded share of the captured ambient light out of the scene (cx_post, OpenMason
// #127). Drawn into the scene colour with blending ONE, ONE and FUNC_REVERSE_SUBTRACT, so the
// output is what is subtracted. The half-resolution occlusion comes up through a joint bilateral
// upsample (the 4 nearest half-resolution texels, weighted by how near their view distance is to
// this pixel's). A pixel whose ambient tag does not match its depth (a later draw covered it
// without writing location 1) or holds none is left alone, and so is one with nothing occluded: the scene
// colour has 5-6 bits of mantissa, so subtracting even a rounding error takes a whole visible step off it
// (the weights are the same along a pixel row of level ground: it drew lines that followed the camera).

in vec2 vUv;

out vec4 fragColor;

uniform sampler2D aoTexture;       // half resolution: r visibility, g view distance
uniform sampler2D ambientTexture;  // rgb the ambient share of the colour, a the tag (view distance)
uniform float strength;
uniform float power;
uniform float tagTolerance;

#include "/shaders/postfx/ao_common.glsl"

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 ambient = texelFetch(ambientTexture, p, 0);
    float distance = aoViewDepth(p);
    if (ambient.a <= 0.0 || abs(ambient.a - distance) > tagTolerance * distance) discard;

    ivec2 halfSize = textureSize(aoTexture, 0);
    vec2 h = (vec2(p) + 0.5) * 0.5 - 0.5;
    ivec2 base = ivec2(floor(h));
    vec2 f = h - vec2(base);
    float occluded = 0.0;
    float total = 0.0;
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 2; x++) {
            vec2 tap = texelFetch(aoTexture, clamp(base + ivec2(x, y), ivec2(0), halfSize - 1), 0).rg;
            float bilinear = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
            float w = (bilinear + 1e-4) / (1e-3 + abs(tap.g - distance) / max(distance, 1e-3));
            occluded += (1.0 - tap.r) * w;
            total += w;
        }
    }
    if (occluded <= 0.0) discard;
    float visibility = pow(clamp(1.0 - occluded / max(total, 1e-6), 0.0, 1.0), power);
    fragColor = vec4(ambient.rgb * strength * (1.0 - visibility), 0.0);
}
