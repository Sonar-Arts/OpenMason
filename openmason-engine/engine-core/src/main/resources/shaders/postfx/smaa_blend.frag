#version 330 core
// SMAA 1x, pass 3 of 3: each pixel blended with its neighbours by the weights, into the host's
// framebuffer. Opaque output (the display image's alpha is not the frame's).

uniform vec4 rtMetrics;
#define SMAA_RT_METRICS rtMetrics
#define SMAA_GLSL_3
#define SMAA_INCLUDE_VS 0
#include "/shaders/postfx/smaa/SMAA.hlsl"

uniform sampler2D colorTex;
uniform sampler2D blendTex;

in vec2 vUv;
in vec4 vOffset;

out vec4 fragColor;

void main() {
    fragColor = vec4(SMAANeighborhoodBlendingPS(vUv, vOffset, colorTex, blendTex).rgb, 1.0);
}
