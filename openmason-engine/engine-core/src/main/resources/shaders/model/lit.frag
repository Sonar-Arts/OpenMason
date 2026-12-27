#version 330 core
//@HOST_DEFINES
// A lit model, in a game as in the editor. The key light (sun, moon, a lamp) with its cascaded shadows, the frame's point
// lights, its fog. A host shades on top of it: its GLSL is spliced in at the marker below, and may define
//   MODEL_HOST_FINISH      vec4 modelFinish(vec3 lit, vec4 albedo, vec3 worldPos): the final colour, fog included
// It may read the uniforms and call the functions of this file.
out vec4 FragColor;

in vec2 TexCoord;
in vec3 FragWorldPos;
in float ViewDepth;
flat in vec2 vLight;            // sky light, own glow

uniform sampler2D u_albedo;
uniform bool u_useTexture;
uniform float u_transition;     // how far one sprite has turned into another; below 0: a plain texture
uniform vec4 u_materialColor;   // multiplies the texture (white = none), or is the colour
uniform vec3 u_cameraPos;
uniform bool u_fog;
uniform float u_ambientLight;
uniform vec3 u_keyDirection;    // toward the key light
uniform vec4 u_partLook;        // the host's, for each part
// Dyes: 0 none, 1 the whole material by tint 0, 2 by the RGBA dye mask.
uniform int u_dyeMode;
uniform sampler2D u_dyeMask;
uniform vec3 u_dyeTints[4];

#include "/shaders/model/shading_normal.glsl"
#include "/shaders/shadow/csm_uniforms.glsl"
#include "/shaders/shadow/csm_functions.glsl"
#include "/shaders/lighting/point_lights.glsl"
#include "/shaders/atmosphere/fog.glsl"

vec3 modelFog(vec3 color, vec3 worldPos) {
    return u_fog ? masonApplyFog(color, worldPos - u_cameraPos) : color;
}

// The texel of a sprite transition (cenda/sprite_mesh.h): three pictures, one below the other.
vec4 transitionTexel(vec2 uv) {
    ivec2 size = textureSize(u_albedo, 0) / ivec2(1, 3);
    ivec2 at = clamp(ivec2(floor(uv * vec2(size))), ivec2(0), size - 1);
    vec4 from = texelFetch(u_albedo, at, 0);
    vec4 to = texelFetch(u_albedo, at + ivec2(0, size.y), 0);
    vec4 timing = texelFetch(u_albedo, at + ivec2(0, 2 * size.y), 0) * (255.0 / 65535.0);
    float turned = clamp((u_transition - (timing.r * 256.0 + timing.g)) / (timing.b * 256.0 + timing.a), 0.0, 1.0);
    turned *= turned * (3.0 - 2.0 * turned);
    if (from.a == 0.0) return turned >= 0.5 ? to : vec4(0.0);
    if (to.a == 0.0) return turned >= 0.5 ? vec4(0.0) : from;
    return mix(from, to, turned);
}

//@HOST

#ifndef MODEL_HOST_FINISH
vec4 modelFinish(vec3 lit, vec4 albedo, vec3 worldPos) {
    return vec4(modelFog(lit, worldPos), albedo.a);
}
#endif

void main() {
    vec4 albedo = u_materialColor;
    if (u_useTexture) albedo *= u_transition < 0.0 ? texture(u_albedo, TexCoord) : transitionTexel(TexCoord);
    if (u_dyeMode != 0) {
        vec4 m = u_dyeMode == 2 ? texture(u_dyeMask, TexCoord) : vec4(1.0, 0.0, 0.0, 0.0);
        albedo.rgb *= vec3(1.0) + m.r * (u_dyeTints[0] - 1.0) + m.g * (u_dyeTints[1] - 1.0)
                + m.b * (u_dyeTints[2] - 1.0) + m.a * (u_dyeTints[3] - 1.0);
    }
    if (albedo.a < 0.01) discard;

    // Smooth corners: the interpolated corner normal; flat ones: the drawn triangle's own. Toward the viewer.
    vec3 normal = modelShadingNormal(vNormal, vSmooth, FragWorldPos);
    float diff = max(dot(normal, normalize(u_keyDirection)), 0.0);
    float shadowFactor = csmShadowFactor(FragWorldPos, normal, ViewDepth);

    // Ambient and key light, then the sky light at the model, so that it darkens in caves.
    float brightness = u_ambientLight * (0.5 + 0.55 * diff * shadowFactor);
    brightness *= mix(0.3, 1.0, vLight.x);
    vec3 lit = albedo.rgb * min(brightness, 1.0);
    // Point lights and the model's own glow fill it up toward the frame's ceiling, never past it.
    vec3 extra = pointLightContribution(FragWorldPos, normal, pointLightWeight(u_ambientLight, vLight.x, shadowFactor))
            + vec3(vLight.y);
    // Without a light block (its context is gone, or it was never made) there is no ceiling but the albedo.
    lit = POINT_LIGHT_MAX > 0.0 ? applyPointLight(lit, albedo.rgb, extra)
            : min(lit + albedo.rgb * extra, max(lit, albedo.rgb));

    FragColor = modelFinish(lit, albedo, FragWorldPos);
}
