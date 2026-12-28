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
#define MAX_FAR_POINT_LIGHTS 1008
// The far lights' lookup grid (mason/lights.h, MLT_FAR_GRID_*): powers of two, wrapped.
#define FAR_LIGHT_GRID_X 16
#define FAR_LIGHT_GRID_Y 4
#define FAR_LIGHT_GRID_Z 16
#define FAR_LIGHT_CELL_ROWS 256
#define FAR_LIGHT_INDEX_ROWS 252

layout(std140) uniform MasonLights {
    ivec4 u_pointLightHeader;                     // x near count, y far count, z point shadows on, w bounce on
    vec4 u_pointLightLook;                        // x soft cap, y night ambient, z day ambient, w far grid cells per block
    vec4 u_pointLightPos[MAX_POINT_LIGHTS];       // xyz render position, w radius
    vec4 u_pointLightColor[MAX_POINT_LIGHTS];     // rgb color * peak * intensity, w shadow slot
    vec4 u_farLightPos[MAX_FAR_POINT_LIGHTS];     // xyz render position, w radius
    vec4 u_farLightColor[MAX_FAR_POINT_LIGHTS];   // rgb color * peak * intensity
    uvec4 u_farLightCells[FAR_LIGHT_CELL_ROWS];   // per grid cell: (first << 16) | count in u_farLightIndex
    uvec4 u_farLightIndex[FAR_LIGHT_INDEX_ROWS];  // far light indices grouped by cell
};

#define u_pointLightCount u_pointLightHeader.x
#define u_farLightCount u_pointLightHeader.y
#define u_pointShadowsEnabled u_pointLightHeader.z
#define u_pointIndirectEnabled u_pointLightHeader.w

#endif
