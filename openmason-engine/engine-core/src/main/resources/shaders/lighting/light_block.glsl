// The engine's dynamic point lights (OpenMason #131): ONE std140 uniform block for every program
// that lights with them, packed and uploaded once a frame by the native side (mason/lights.h,
// mlt_lights_publish; Java MasonLights.Block). Nothing here is set per program except the two
// samplers (mlt_lights_attach binds the block and assigns their units).
//
// Near lights are the shadowed, bounce-lit set (slot = index); far lights are the unshadowed tier
// past them (far_lights.glsl). Positions are RENDER space (world - render origin).
#ifndef MASON_LIGHT_BLOCK_GLSL
#define MASON_LIGHT_BLOCK_GLSL

#define MAX_POINT_LIGHTS 16
#define MAX_FAR_POINT_LIGHTS 64

layout(std140) uniform MasonLights {
    ivec4 u_pointLightHeader;                     // x near count, y far count, z point shadows on, w bounce on
    vec4 u_pointLightLook;                        // x soft cap, y night ambient, z day ambient, w 0
    vec4 u_pointLightPos[MAX_POINT_LIGHTS];       // xyz render position, w radius
    vec4 u_pointLightColor[MAX_POINT_LIGHTS];     // rgb color * peak * intensity, w shadow slot
    vec4 u_farLightPos[MAX_FAR_POINT_LIGHTS];     // xyz render position, w radius
    vec4 u_farLightColor[MAX_FAR_POINT_LIGHTS];   // rgb color * peak * intensity
};

#define u_pointLightCount u_pointLightHeader.x
#define u_farLightCount u_pointLightHeader.y
#define u_pointShadowsEnabled u_pointLightHeader.z
#define u_pointIndirectEnabled u_pointLightHeader.w

#endif
