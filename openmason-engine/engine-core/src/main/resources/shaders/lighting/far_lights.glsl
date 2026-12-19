// The far point lights (OpenMason #131): the lights past the shadowed near set in point_lights.glsl
// (beyond the host's local reach or its near budget, e.g. in space that unloaded into a far-terrain
// LOD). Same falloff and diffuse as the near lights; no shadow or bounce term, since neither has a
// map this far out. Include after point_lights.glsl and add the result to the near sum before
// applyPointLight(), so both share one soft cap.
#ifndef MASON_FAR_LIGHTS_GLSL
#define MASON_FAR_LIGHTS_GLSL

#include "/shaders/lighting/light_block.glsl"

vec3 farLightContribution(vec3 worldPos, vec3 normal, float weight) {
    if (weight <= 0.0 || u_farLightCount == 0) return vec3(0.0);
    vec3 sum = vec3(0.0);
    for (int i = 0; i < MAX_FAR_POINT_LIGHTS; i++) {
        if (i >= u_farLightCount) break;
        vec4 light = u_farLightPos[i];
        vec3 toLight = light.xyz - worldPos;
        float distSq = dot(toLight, toLight);
        if (distSq >= light.w * light.w) continue;
        float dist = sqrt(distSq);
        float diffuse = max(dot(normal, toLight / max(dist, 1e-4)), 0.0);
        sum += u_farLightColor[i].rgb * (pointLightFalloff(dist, light.w) * diffuse);
    }
    return sum * weight;
}

#endif
