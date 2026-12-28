// The far point lights (OpenMason #131): the lights past the shadowed near set in point_lights.glsl
// (beyond the host's local reach or its near budget, e.g. in space that unloaded into a far-terrain
// LOD). Same falloff and diffuse as the near lights; no shadow or bounce term, since neither has a
// map this far out. Include after point_lights.glsl and add the result to the near sum before
// applyPointLight(), so both share one soft cap.
#ifndef MASON_FAR_LIGHTS_GLSL
#define MASON_FAR_LIGHTS_GLSL

#include "/shaders/lighting/light_block.glsl"

// Only the lights around the surface are tested: a grid cell is a light's diameter wide, so those
// reaching worldPos are all in the 2 x 2 x 2 cells round it (mason/lights.h describes the grid).
vec3 farLightContribution(vec3 worldPos, vec3 normal, float weight) {
    if (weight <= 0.0 || u_farLightCount == 0) return vec3(0.0);
    vec3 sum = vec3(0.0);
    ivec3 corner = ivec3(floor(worldPos * u_pointLightLook.w - 0.5));
    for (int c = 0; c < 8; c++) {
        ivec3 g = (corner + ivec3(c & 1, (c >> 1) & 1, c >> 2))
                & ivec3(FAR_LIGHT_GRID_X - 1, FAR_LIGHT_GRID_Y - 1, FAR_LIGHT_GRID_Z - 1);
        int cell = g.x + FAR_LIGHT_GRID_X * (g.z + FAR_LIGHT_GRID_Z * g.y);
        uint run = u_farLightCells[cell >> 2][cell & 3];
        int first = int(run >> 16);
        int end = first + int(run & 0xFFFFu);
        for (int k = first; k < end; k++) {
            int i = int(u_farLightIndex[k >> 2][k & 3]);
            vec4 light = u_farLightPos[i];
            vec3 toLight = light.xyz - worldPos;
            float distSq = dot(toLight, toLight);
            if (distSq >= light.w * light.w) continue;
            float dist = sqrt(distSq);
            float diffuse = max(dot(normal, toLight / max(dist, 1e-4)), 0.0);
            sum += u_farLightColor[i].rgb * (pointLightFalloff(dist, light.w) * diffuse);
        }
    }
    return sum * weight;
}

#endif
