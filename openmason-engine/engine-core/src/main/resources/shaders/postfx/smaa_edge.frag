#version 330 core
// SMAA 1x, pass 1 of 3: luma edge detection on the tone-mapped display image (left and top edges
// into rg; pixels without an edge are discarded, so the target is cleared first).

uniform vec4 rtMetrics;
#define SMAA_RT_METRICS rtMetrics
#define SMAA_GLSL_3
#define SMAA_INCLUDE_VS 0
#include "/shaders/postfx/smaa/SMAA.hlsl"

uniform sampler2D colorTex;

in vec2 vUv;
in vec4 vOffset[3];

out vec4 fragColor;

void main() {
    fragColor = vec4(SMAALumaEdgeDetectionPS(vUv, vOffset, colorTex), 0.0, 0.0);
}
