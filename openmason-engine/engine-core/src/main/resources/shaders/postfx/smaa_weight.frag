#version 330 core
// SMAA 1x, pass 2 of 3: for each edge, the pattern it belongs to (searched along it, looked up in
// the search texture) and the coverage of the pixels round it (the area texture), as weights.

uniform vec4 rtMetrics;
#define SMAA_RT_METRICS rtMetrics
#define SMAA_GLSL_3
#define SMAA_INCLUDE_VS 0
#include "/shaders/postfx/smaa/SMAA.hlsl"

uniform sampler2D edgesTex;
uniform sampler2D areaTex;
uniform sampler2D searchTex;

in vec2 vUv;
in vec2 vPixel;
in vec4 vOffset[3];

out vec4 fragColor;

void main() {
    fragColor = SMAABlendingWeightCalculationPS(vUv, vPixel, vOffset, edgesTex, areaTex, searchTex, vec4(0.0));
}
