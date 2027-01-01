// Guarded: shared by ao.frag, ao_blur.frag and ao_apply.frag.
#ifndef AO_COMMON_GLSL
#define AO_COMMON_GLSL
// The scene's depth as view distance, from a perspective projection P (column-major):
// depthParams = (P[2][2], P[3][2]), projInfo = (1 / P[0][0], 1 / P[1][1], P[2][0], P[2][1]).

uniform sampler2D depthTexture;  // the scene's, full resolution
uniform ivec2 fullSize;
uniform vec2 depthParams;
uniform vec4 projInfo;

const float AO_SKY_DEPTH = 60000.0;  // what the sky (depth 1) reads as

// The view distance (> 0) at full-resolution texel p.
float aoViewDepth(ivec2 p) {
    float d = texelFetch(depthTexture, clamp(p, ivec2(0), fullSize - 1), 0).r;
    if (d >= 1.0) return AO_SKY_DEPTH;
    return depthParams.y / (d * 2.0 - 1.0 + depthParams.x);
}

// The view-space position (camera at the origin looking down -Z) at texel p; off the screen, that of the nearest
// texel on it (its depth at a place outside would be a surface that isn't there: a dark band along the edge).
vec3 aoViewPosition(ivec2 p) {
    p = clamp(p, ivec2(0), fullSize - 1);
    float d = aoViewDepth(p);
    vec2 ndc = (vec2(p) + 0.5) / vec2(fullSize) * 2.0 - 1.0;
    return vec3(d * (ndc.x + projInfo.z) * projInfo.x, d * (ndc.y + projInfo.w) * projInfo.y, -d);
}

#endif // AO_COMMON_GLSL
