#version 330 core
// SMAA 1x, pass 1 of 3 (cx_post, CX_AA_SMAA): luma edge detection's vertex stage. The post stack
// inserts the quality preset (#define SMAA_PRESET_*) after the version line before compiling.

uniform vec4 rtMetrics;  // (1 / width, 1 / height, width, height)
#define SMAA_RT_METRICS rtMetrics
#define SMAA_GLSL_3
#define SMAA_INCLUDE_PS 0
#include "/shaders/postfx/smaa/SMAA.hlsl"

layout (location = 0) in vec2 aPos;

out vec2 vUv;
out vec4 vOffset[3];

void main() {
    vUv = aPos * 0.5 + 0.5;
    SMAAEdgeDetectionVS(vUv, vOffset);
    gl_Position = vec4(aPos, 0.0, 1.0);
}
