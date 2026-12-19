// The engine's dynamic point lights (OpenMason #131): the shading every lit shader shares (terrain,
// water, models, particles). The frame's lights come from the MasonLights block (light_block.glsl),
// picked nearest the camera by the native selection (mason/lights.h). Each light is a tinted
// radiance premultiplied by its flicker intensity; falloff is a smooth quadratic-ish curve that
// reaches exactly zero at the radius, so lights never pop at their edge. Direct diffuse (shadowed
// per light) and obstruction-aware indirect fill are separate.
#ifndef MASON_POINT_LIGHTS_GLSL
#define MASON_POINT_LIGHTS_GLSL

#include "/shaders/lighting/light_block.glsl"
#include "/shaders/shadow/point_shadow.glsl"
#include "/shaders/shadow/indirect_light.glsl"

// How much point light a surface should receive given the time of day and its sky exposure:
// directly sunlit surfaces at full daylight take none, caves and night take all. A sun-shadowed
// surface still receives unblocked light. ambient runs from the block's night level (fully on) to
// its day level.
float pointLightWeight(float ambient, float skyExposure, float sunVisibility) {
    float daylight = clamp((ambient - u_pointLightLook.y) / (u_pointLightLook.z - u_pointLightLook.y), 0.0, 1.0);
    return 1.0 - daylight * clamp(skyExposure, 0.0, 1.0) * clamp(sunVisibility, 0.0, 1.0);
}

// Upper bound on the point light a surface can receive, as a multiple of its albedo (the block's
// soft cap). Several overlapping lights approach this smoothly instead of stacking linearly (which
// bleaches textures to white/yellow).
#define POINT_LIGHT_MAX (u_pointLightLook.x)

// Soft-knee saturation of a summed radiance: linear for small values, asymptotic to
// POINT_LIGHT_MAX. Per channel, so the tint survives saturation.
vec3 pointLightSoftCap(vec3 radiance) {
    return POINT_LIGHT_MAX * (vec3(1.0) - exp(-radiance / POINT_LIGHT_MAX));
}

// Apply the summed, individually shadowed radiance ONCE, using the remaining brightness headroom.
// A hard clamp after adding to ambient flattens nearby overlapping lights to the same value and
// erases their shadow contrast. This approaches the ceiling smoothly; ambient/sun lighting is
// never reduced.
vec3 applyPointLight(vec3 lit, vec3 albedo, vec3 torch) {
    vec3 headroom = max(albedo * POINT_LIGHT_MAX - lit, vec3(0.0));
    return lit + headroom * (pointLightSoftCap(torch) / POINT_LIGHT_MAX);
}

// Distance falloff shared by the shadowed near lights and the far ones (far_lights.glsl), so a
// light does not change shape as it moves between them.
float pointLightFalloff(float dist, float radius) {
    float x = 1.0 - dist / radius;
    float falloff = x * x * (3.0 - 2.0 * x);   // smoothstep(0,1,x)
    return falloff * falloff;                   // tighter core, soft tail
}

vec3 pointLightContribution(vec3 worldPos, vec3 normal, float weight) {
    if (weight <= 0.0 || u_pointLightCount == 0) return vec3(0.0);
    vec3 sum = vec3(0.0);
    for (int i = 0; i < MAX_POINT_LIGHTS; i++) {
        if (i >= u_pointLightCount) break;
        vec4 light = u_pointLightPos[i];
        vec3 toLight = light.xyz - worldPos;
        float distSq = dot(toLight, toLight);
        if (distSq >= light.w * light.w) continue;
        float dist = sqrt(distSq);
        vec3 l = toLight / max(dist, 1e-4);
        float diffuse = max(dot(normal, l), 0.0);
        float falloff = pointLightFalloff(dist, light.w);
        int slot = int(u_pointLightColor[i].w);
        float visibility = diffuse > 0.0 ? pointShadowVisibility(worldPos, normal, light.xyz, light.w, slot) : 0.0;
        float indirect = pointIndirectLight(worldPos, normal, light.xyz, slot)
                * smoothstep(0.0, 2.0, light.w - dist);
        // Occlusion removes only THIS source's contribution. Multiplying shadow factors together
        // would incorrectly darken other lights and ambient. Reflected light has its own
        // obstruction-aware path; the direct shadow must not erase it when the light itself is
        // hidden around a corner.
        sum += u_pointLightColor[i].rgb * (falloff * diffuse * visibility + indirect);
    }
    return sum * weight;
}

#endif
