#version 330 core
// SMAA 1x, pass 2 of 3: blending weight calculation's vertex stage (preset inserted by cx_post).

uniform vec4 rtMetrics;
#define SMAA_RT_METRICS rtMetrics
#define SMAA_GLSL_3
#define SMAA_INCLUDE_PS 0
#include "/shaders/postfx/smaa/SMAA.hlsl"

layout (location = 0) in vec2 aPos;

out vec2 vUv;
out vec2 vPixel;
out vec4 vOffset[3];

void main() {
    vUv = aPos * 0.5 + 0.5;
    SMAABlendingWeightCalculationVS(vUv, vPixel, vOffset);
    gl_Position = vec4(aPos, 0.0, 1.0);
}
