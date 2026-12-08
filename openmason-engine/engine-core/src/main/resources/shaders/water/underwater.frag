#version 330 core
// The underwater pass (OpenMason #124; Cenda cx_underwater_*): the finished scene, seen through
// the water between each pixel and the eye. One full-screen pass from the scene's depth:
//
//   - Extinction: light from the scene dies per channel along the eye ray (red within a few
//     blocks, blue carries), so distance drains colour toward blue before it hides anything.
//   - In-scatter: daylight falls off with depth below the surface, and every stretch of the ray
//     scatters some of it toward the eye. Integrated in closed form along the ray, so the water
//     is bright looking up, dark looking down, darker the deeper the eye is, and builds up
//     gradually with distance. (cx_underwater_fog is the same integral on the host.)
//   - Caustics on whatever lies under the surface, and shafts of sunlight through it.
//
// The ray is water only as far as the surface: what is seen through Snell's window is air. A
// pixel nothing was drawn to is water to the end of sight. Colour: the scene's working space
// in and out, linear light in between.
//
// Host hook (UnderwaterShaderSource splices a host's GLSL over the marker line below; a hook
// is replaced by defining its macro next to the function):
//   UNDERWATER_HOST_SUN_VISIBILITY  float underwaterSunVisibility(vec3 pos)
//       0..1: the key light reaching `pos` (render space) in the water - whatever stands
//       between it and the sun (terrain in a shadow map, clouds). Shafts and caustics only
//       appear where it does.

in vec2 vUv;

uniform mat4 uProjection;
uniform mat4 uInvProjection;
uniform mat4 uView;
uniform vec3 uCameraPos;      // render space
uniform vec3 uRenderOrigin;   // the render origin modulo uPatternPeriod
uniform float uPatternPeriod;
uniform float uSurfaceY;      // the water surface above the eye, render space
uniform float uTime;
uniform vec3 uSunDirection;
uniform vec3 uSunColor;
uniform float uAmbientLight;
uniform sampler2D uSceneDepth;
uniform sampler2D uSceneColor;
uniform vec3 uExtinction;
uniform vec3 uScatterColor;
uniform float uDepthFalloff;
uniform float uMinLight;
uniform vec3 uCaustics;       // strength, scale, depth
uniform vec3 uShafts;         // strength, distance, scale
uniform int uShaftSteps;
uniform float uDistortion;

out vec4 fragColor;

#include "/shaders/postfx/tone_curve.glsl"
#include "/shaders/water/water_common.glsl"

// @underwater-host-hooks

#ifndef UNDERWATER_HOST_SUN_VISIBILITY
float underwaterSunVisibility(vec3 pos) {
    return 1.0;
}
#endif

// Water to the end of sight, for pixels nothing was drawn to.
const float FAR = 4096.0;

// integral of exp(-a s) ds over [0, d], per channel; d where a is 0.
vec3 decayIntegral(vec3 a, float d) {
    vec3 x = a * d;
    vec3 safe = mix(a, vec3(1.0), lessThan(abs(x), vec3(1e-4)));
    return mix((1.0 - exp(-x)) / safe, vec3(d), lessThan(abs(x), vec3(1e-4)));
}

// Daylight left at `depth` blocks under the surface.
float lightAt(float depth) {
    return uMinLight + (1.0 - uMinLight) * exp(-uDepthFalloff * max(depth, 0.0));
}

void main() {
    // A slow wobble of the image, as water of uneven density bends it.
    vec2 uv = vUv;
    if (uDistortion > 0.0) {
        vec2 w = vec2(sin(vUv.y * 21.0 + uTime * 1.3) + sin(vUv.y * 9.0 - uTime * 0.7),
                      sin(vUv.x * 17.0 + uTime * 1.1) + sin(vUv.x * 7.0 + uTime * 0.5));
        uv = clamp(vUv + w * (uDistortion * 0.5), vec2(0.001), vec2(0.999));
    }
    float depthSample = texture(uSceneDepth, uv).r;
    vec3 scene = toLinear(texture(uSceneColor, uv).rgb);

    // The eye ray, in render space.
    vec4 far4 = uInvProjection * vec4(vec3(uv, 1.0) * 2.0 - 1.0, 1.0);
    vec3 dir = normalize(transpose(mat3(uView)) * (far4.xyz / far4.w));
    bool drawn = depthSample < 1.0;
    float dist = FAR;
    if (drawn) {
        vec4 p = uInvProjection * vec4(vec3(uv, depthSample) * 2.0 - 1.0, 1.0);
        dist = length(p.xyz / p.w);
    }
    float eyeDepth = max(uSurfaceY - uCameraPos.y, 0.0);
    // The ray is water only as far as the surface.
    float water = dist;
    if (dir.y > 1e-5) water = min(water, eyeDepth / dir.y);

    vec3 L = normalize(uSunDirection);
    vec3 sunLight = uAmbientLight * uSunColor;
    // The light on the water, as the surface's body colour is lit (water_surface.frag).
    vec3 bodyLight = vec3(uAmbientLight * 0.55) + sunLight * (0.6 * max(L.y, 0.0));

    // Caustics on what lies under the surface, followed back up the sun's direction.
    if (uCaustics.x > 0.0 && drawn && L.y > 0.02) {
        vec3 pos = uCameraPos + dir * dist;
        float below = uSurfaceY - pos.y;
        if (below > 0.0 && water >= dist - 1e-3) {
            vec2 at = pos.xz + uRenderOrigin.xz + L.xz * (below / max(L.y, 0.25));
            float reach = smoothstep(0.0, 0.5, below) * exp(-below * 3.0 / max(uCaustics.z, 0.1));
            float light = dot(sunLight, vec3(0.2126, 0.7152, 0.0722)) * L.y;
            // Pulled a little toward the eye, off the surface the light falls on.
            light *= underwaterSunVisibility(pos - dir * 0.05);
            scene *= 1.0 + caustics(at, uCaustics.y, uTime) * uCaustics.x * reach * light * 4.0;
        }
    }

    // Extinction along the water, and the daylight the water scatters toward the eye: light at
    // depth z is uMinLight + (1 - uMinLight) exp(-k z), with z = eyeDepth - dir.y s along the ray.
    vec3 transmit = exp(-uExtinction * water);
    vec3 lit = uMinLight * decayIntegral(uExtinction, water)
            + (1.0 - uMinLight) * exp(-uDepthFalloff * eyeDepth)
              * decayIntegral(uExtinction - vec3(uDepthFalloff * dir.y), water);
    vec3 inscatter = toLinear(uScatterColor * bodyLight) * uExtinction * lit;

    // Shafts of sunlight: where the rippled surface lets the sun through in bundles, seen as
    // the water they light along the ray. Strongest looking toward the sun.
    vec3 shafts = vec3(0.0);
    if (uShafts.x > 0.0 && uShaftSteps > 0 && L.y > 0.05) {
        float reach = min(water, uShafts.y);
        float steps = float(uShaftSteps);
        float jitter = pixelNoise(gl_FragCoord.xy);
        float sum = 0.0;
        float extinction = dot(uExtinction, vec3(1.0 / 3.0));
        for (int i = 0; i < 32; i++) {
            if (i >= uShaftSteps) break;
            float s = reach * (float(i) + jitter) / steps;
            vec3 p = uCameraPos + dir * s;
            float z = uSurfaceY - p.y;
            if (z <= 0.0) break;
            vec2 at = p.xz + uRenderOrigin.xz + L.xz * (z / max(L.y, 0.25));
            float beam = smoothstep(0.25, 1.1, caustics(at, uShafts.z, uTime * 0.6));
            if (beam <= 0.0) continue;
            // Only where the sun reaches this stretch of water: no shafts in a mountain's shadow.
            sum += beam * exp(-extinction * s) * lightAt(z) * exp(-z * 0.08) * underwaterSunVisibility(p);
        }
        float toward = max(dot(dir, L), 0.0);
        float phase = 0.25 + 0.75 * toward * toward * toward;
        shafts = toLinear(sunLight) * toLinear(uScatterColor * 2.2 + vec3(0.15))
                * (uShafts.x * phase * sum / steps * min(reach, 24.0) * 0.25);
    }

    fragColor = vec4(toWorking(scene * transmit + inscatter + shafts), 1.0);
}
