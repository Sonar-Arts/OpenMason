#version 330 core
// Water surface, fragment stage (OpenMason #124): a single-layer water surface shaded OPAQUE
// from copies of the scene behind it, inside the water pass (Cenda cx_water_*).
//
// What is seen THROUGH the water: the scene's colour, bent by the ripples (screen-space
// refraction), dimmed per channel by how much water the eye ray crosses (Beer-Lambert: red dies
// first), lit by the caustics the surface focuses on the bed, plus the light the water body
// scatters back. What the water MIRRORS: the scene marched in screen space (terrain, clouds, the
// sun and moon as drawn), falling back to the sky where the ray leaves the screen, plus the
// sun's microfacet glitter. Fresnel decides the share of each. Seen from inside, the surface is
// Snell's window: the world above inside the critical angle, a mirror of the depths outside it.
//
// Colour: the scene buffer holds the host shaders' working colour (display-referred, gamma
// TONE_WORKING_GAMMA, unclamped). The optics here mix light, so they run in linear light and
// the result is encoded back before the host's hooks, which work in the working space.
//
// Host hooks: a host splices GLSL in at the marker line below (WaterShaderSource) and replaces
// any of the four defaults by defining its macro:
//   WATER_HOST_SKY             vec3 waterSky(vec3 dir)             the sky a ray leaving the screen sees
//   WATER_HOST_SUN_VISIBILITY  float waterSunVisibility(vec3 pos)  0..1: the key light reaching `pos`
//   WATER_HOST_LOCAL_LIGHT     vec3 waterLocalLight(vec3 color, vec3 albedo, vec3 pos, vec3 normal)
//   WATER_HOST_FOG             vec3 waterFog(vec3 color, vec3 pos) everything between the eye and `pos`
// Positions are render space. The hooks may read every uniform declared above the marker.

in vec3 vWorldPos;   // render space
in vec3 vViewPos;    // eye space
in vec3 vNormal;     // the face's geometric normal (axis-aligned for voxel water)
in float vFalling;   // 1 on a falling sheet
flat in float vWaterDepth; // blocks of water under the face: thickness where the scene behind is sky
flat in float vFlow;       // 0 = still; 1..8 = a river running in octant 0..7

uniform mat4 uProjection;
uniform mat4 uView;
uniform mat4 uInvProjection;
uniform vec4 uViewport;       // x, y, width, height
uniform vec3 uCameraPos;      // render space
// The render origin modulo uPatternPeriod: the procedural patterns are world-space functions,
// and vWorldPos is render space. They repeat every uPatternPeriod blocks (their lattices are
// snapped to it), so they stay float-exact at any int64 coordinate.
uniform vec3 uRenderOrigin;
uniform float uPatternPeriod;
uniform float uTime;
uniform bool uWavesEnabled;
uniform bool uUnderwater;
uniform float uWaveFadeEnd;
uniform int uWaveCount;
uniform vec4 uWave[8];        // xy = direction * wavenumber, z = amplitude, w = speed
uniform float uWavePhase[8];
uniform vec3 uSunDirection;   // toward the key light: the sun, or the moon at night
uniform vec3 uSunColor;       // its colour x strength
uniform float uAmbientLight;
uniform vec3 uSkyHorizon;
uniform vec3 uSkyZenith;
uniform vec3 uFogColor;
uniform float uFogStart;
uniform float uFogEnd;
uniform bool uFogSpherical;
uniform vec3 uUnderwaterColor;
uniform sampler2D uSceneDepth;
uniform sampler2D uSceneColor;
// 1 = solid; below 1 a screen-door dissolve, for LOD meshes fading in and out.
uniform float uLodFade;
// The depth stage: only coverage matters.
uniform bool uDepthOnly;

uniform vec3 uAbsorption;
uniform vec3 uScatterColor;
uniform float uScatterDensity;
uniform float uScatterSun;
uniform float uF0;
uniform float uEta;           // 1 / index of refraction
uniform vec2 uRoughness;      // near, far
uniform float uSunSpecular;
uniform float uRefractionStrength;
uniform float uReflectionStrength;
uniform int uSsrSteps;
uniform float uSsrDistance;
uniform vec4 uDetail;         // scale, strength, speed, fade distance
uniform vec3 uFoamColor;
uniform vec2 uFoam;           // depth, strength
uniform vec3 uCaustics;       // strength, scale, depth

out vec4 fragColor;

#include "/shaders/postfx/tone_curve.glsl"
#include "/shaders/water/water_common.glsl"

// @water-host-hooks

#ifndef WATER_HOST_SKY
vec3 waterSky(vec3 dir) {
    return mix(uSkyHorizon, uSkyZenith, smoothstep(0.0, 0.6, dir.y));
}
#endif

#ifndef WATER_HOST_SUN_VISIBILITY
float waterSunVisibility(vec3 pos) {
    return 1.0;
}
#endif

#ifndef WATER_HOST_LOCAL_LIGHT
vec3 waterLocalLight(vec3 color, vec3 albedo, vec3 pos, vec3 normal) {
    return color;
}
#endif

#ifndef WATER_HOST_FOG
vec3 waterFog(vec3 color, vec3 pos) {
    if (uFogEnd <= uFogStart) return color;
    float d = uFogSpherical ? length(pos - uCameraPos) : length(pos.xz - uCameraPos.xz);
    return mix(color, uFogColor, smoothstep(uFogStart, uFogEnd, d));
}
#endif

const float PI = 3.14159265;
// How fast a river's ripples travel, relative to the ambient drift.
const float RIVER_DRIFT = 4.0;

// 4x4 Bayer thresholds for the LOD dissolve.
const float LOD_BAYER[16] = float[16](
     0.0,  8.0,  2.0, 10.0,
    12.0,  4.0, 14.0,  6.0,
     3.0, 11.0,  1.0,  9.0,
    15.0,  7.0, 13.0,  5.0);

// Three drifting octaves of ripples over the world-space plane `p` (blocks): x = height in
// [0, 1], yz = slope (d height / d block). `detail` 1 = all octaves, 0 = the broad one alone:
// the fine ones alias into shimmer far away.
vec3 ripples(vec2 p, vec2 drift, float detail) {
    float s0 = snapped(uDetail.x);
    float s1 = snapped(uDetail.x * 2.3);
    float s2 = snapped(uDetail.x * 5.1);
    vec3 n0 = noised(p * s0 + drift);
    vec3 n1 = noised(p * s1 - drift.yx * 1.7 + vec2(17.7, 9.2));
    vec3 n2 = noised(p * s2 + drift * 2.9 + vec2(3.1, -2.4));
    float w1 = 0.30 * smoothstep(0.25, 0.60, detail);
    float w2 = 0.15 * smoothstep(0.55, 0.90, detail);
    float height = n0.x * 0.55 + n1.x * w1 + n2.x * w2;
    vec2 slope = n0.yz * (0.55 * s0) + n1.yz * (w1 * s1) + n2.yz * (w2 * s2);
    return vec3(height, slope);
}

// Eye-space z (negative in front of the eye) of a depth-buffer value.
float viewZ(float depth) {
    return -uProjection[3][2] / (depth * 2.0 - 1.0 + uProjection[2][2]);
}

// Eye-space position of a scene sample.
vec3 sceneViewPos(vec2 uv, float depth) {
    vec4 p = uInvProjection * vec4(vec3(uv, depth) * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

// 1 well inside the screen, 0 on its border.
float screenEdge(vec2 uv) {
    vec2 d = min(uv, 1.0 - uv);
    return smoothstep(0.0, 0.08, min(d.x, d.y));
}

// The scene mirrored along `dirView` from `originView` (eye space): rgb = linear light, a =
// how much of it is known (0 = nothing found, use the sky). The march steps in eye space with
// growing strides (fine near the surface, far reach), refines the first crossing by bisection,
// and when the ray leaves the scene without hitting anything looks up where it ends on screen:
// if that is sky, it is the sky as drawn (clouds, sun, moon and stars with it).
vec4 reflectScene(vec3 originView, vec3 dirView, float jitter) {
    if (uSsrSteps <= 0) return vec4(0.0);
    float steps = float(uSsrSteps);
    float tPrev = 0.0;
    for (int i = 0; i < 64; i++) {
        if (i >= uSsrSteps) break;
        float f = (float(i) + jitter) / steps;
        float t = uSsrDistance * f * f + 0.05;
        vec3 q = originView + dirView * t;
        if (q.z > -0.05) break;
        vec4 clip = uProjection * vec4(q, 1.0);
        vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return vec4(0.0);
        float depth = texture(uSceneDepth, uv).r;
        if (depth < 1.0) {
            float behind = viewZ(depth) - q.z; // > 0: the ray point is behind the scene here
            // A crossing only if the ray is not far behind: beyond that it passed behind
            // something of unknown thickness, not through its front.
            float tolerance = max((t - tPrev) * 1.5, 0.75);
            if (behind > 0.0 && behind < tolerance) {
                float lo = tPrev;
                float hi = t;
                for (int k = 0; k < 5; k++) {
                    float mid = 0.5 * (lo + hi);
                    vec3 m = originView + dirView * mid;
                    vec4 mc = uProjection * vec4(m, 1.0);
                    vec2 muv = mc.xy / mc.w * 0.5 + 0.5;
                    float md = texture(uSceneDepth, muv).r;
                    if (md < 1.0 && viewZ(md) - m.z > 0.0) hi = mid; else lo = mid;
                }
                vec3 h = originView + dirView * hi;
                vec4 hc = uProjection * vec4(h, 1.0);
                vec2 huv = hc.xy / hc.w * 0.5 + 0.5;
                float fade = screenEdge(huv) * (1.0 - smoothstep(0.75, 1.0, f));
                return vec4(toLinear(texture(uSceneColor, huv).rgb), fade);
            }
        }
        tPrev = t;
    }
    // Nothing hit within reach: where does the ray end on screen?
    vec4 farClip = uProjection * vec4(dirView, 0.0);
    if (farClip.w <= 0.0) return vec4(0.0);
    vec2 uv = farClip.xy / farClip.w * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return vec4(0.0);
    if (texture(uSceneDepth, uv).r < 1.0) return vec4(0.0);
    return vec4(toLinear(texture(uSceneColor, uv).rgb), screenEdge(uv));
}

void main() {
    // LOD dissolve: a screen-door discard, the same in both stages so their coverage matches.
    if (uLodFade < 1.0) {
        int di = (int(gl_FragCoord.y) & 3) * 4 + (int(gl_FragCoord.x) & 3);
        if (uLodFade < (LOD_BAYER[di] + 0.5) / 16.0) discard;
    }
    if (uDepthOnly) {
        fragColor = vec4(0.0);
        return;
    }

    float t = uWavesEnabled ? uTime : 0.0;
    bool horizontal = abs(vNormal.y) > 0.5;
    vec3 toEye = uCameraPos - vWorldPos;
    float dist = length(toEye);
    vec3 V = toEye / max(dist, 1e-4);
    // Seen from outside the water: the face's normal points out of the water, so it faces the
    // eye. Decided from the geometry, not from the triangle's winding, which mesh formats and
    // mirrored views do not agree on.
    bool outside = dot(vNormal, V) > 0.0;
    vec3 geoN = outside ? vNormal : -vNormal;
    // World-anchored pattern coordinates (see uRenderOrigin).
    vec3 absPos = vWorldPos + uRenderOrigin;
    // Fine ripples alias into shimmer far away and at grazing angles: fade them out.
    float detail = clamp(1.0 - dist / max(uDetail.w, 1.0), 0.0, 1.0);

    // ---- The surface's shape: the waves' own slope plus drifting ripples -------------------
    vec3 N;
    float rippleHeight;
    if (horizontal) {
        vec2 slope = vec2(0.0);
        if (uWavesEnabled) {
            float waveFade = 1.0;
            if (uWaveFadeEnd > 0.0) {
                waveFade = 1.0 - smoothstep(uWaveFadeEnd * 0.6, uWaveFadeEnd,
                        length(vWorldPos.xz - uCameraPos.xz));
            }
            for (int i = 0; i < uWaveCount && i < 8; i++) {
                slope += uWave[i].z * cos(dot(vWorldPos.xz, uWave[i].xy) + uWavePhase[i] + t * uWave[i].w)
                        * uWave[i].xy;
            }
            slope *= waveFade;
        }
        // Ripples drift with the wind; a river's run downstream instead, and faster, so a
        // reach does not read like the sea it joins.
        vec2 drift = vec2(0.8, 0.6) * (t * uDetail.z);
        if (vFlow > 0.5) {
            float a = (vFlow - 1.0) * 0.78539816; // octant -> radians
            drift = -vec2(cos(a), sin(a)) * (t * uDetail.z * RIVER_DRIFT);
        }
        vec3 r = ripples(absPos.xz, drift, detail);
        rippleHeight = r.x;
        slope += r.yz * uDetail.y * (0.25 + 0.75 * detail);
        N = normalize(vec3(-slope.x, 1.0, -slope.y));
        if (vNormal.y < 0.0) N.y = -N.y;
    } else {
        // Sides: face coordinates (along the face, world height), scrolling downward; fast and
        // stretched into rivulets on a falling sheet.
        vec3 tangent = abs(vNormal.x) > 0.5 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
        float u = dot(absPos, tangent);
        float fall = vFalling > 0.5 ? 6.0 : 1.0;
        vec2 p = vFalling > 0.5 ? vec2(u * 2.4, absPos.y * 0.55) : vec2(u, absPos.y);
        vec3 r = ripples(p * 1.5, vec2(0.0, t * uDetail.z * 6.0 * fall), detail);
        rippleHeight = r.x;
        vec2 slope = r.yz * uDetail.y * 1.5 * (0.25 + 0.75 * detail);
        N = normalize(vNormal - tangent * slope.x - vec3(0.0, 1.0, 0.0) * slope.y);
    }
    // From inside, the mirror of the depths swims less than the ripples would have it: the eye
    // reads a calmer underside.
    if (!outside) N = -normalize(mix(vNormal, N, 0.55));
    // A ripple steep enough to face away from the eye is one the eye cannot see: bend it back.
    float facing = dot(N, V);
    if (facing < 0.04) N = normalize(N + V * (0.04 - facing));
    float NdotV = clamp(dot(N, V), 0.0, 1.0);

    // ---- The scene behind this pixel ------------------------------------------------------
    vec2 uv = (gl_FragCoord.xy - uViewport.xy) / uViewport.zw;
    float sceneDepth = texture(uSceneDepth, uv).r;
    bool sky = sceneDepth >= 1.0;
    float sceneDist = sky ? 1.0e6 : length(sceneViewPos(uv, sceneDepth));
    // Water crossed along the eye ray. Where the scene behind is sky (a falling sheet off a
    // cliff, water seen side-on against the horizon) the ray leaves the water somewhere the
    // depth copy cannot see: estimate from the column under the face.
    float thickness = sky
            ? (horizontal ? vWaterDepth / max(abs(V.y), 0.02) : vWaterDepth)
            : max(sceneDist - dist, 0.0);

    // Refraction: the ripples' slope, seen in eye space, shifts where the scene is read. Less
    // through a thin film (nothing to bend through) and with distance (the same angle spans
    // fewer pixels). A shifted sample that lands on something in FRONT of the water is not
    // behind it: keep the straight one.
    vec3 bend = mat3(uView) * (N - geoN);
    vec2 shift = bend.xy * uRefractionStrength * clamp(thickness, 0.0, 1.0) * (8.0 / (8.0 + dist))
            * vec2(uViewport.w / uViewport.z, 1.0);
    vec2 refractUv = clamp(uv + shift, vec2(0.001), vec2(0.999));
    float refractDepth = texture(uSceneDepth, refractUv).r;
    vec3 refractView = sceneViewPos(refractUv, refractDepth);
    if (refractDepth < 1.0 && length(refractView) < dist) {
        refractUv = uv;
        refractDepth = sceneDepth;
        refractView = sceneViewPos(uv, sceneDepth);
    } else if (refractDepth < 1.0) {
        thickness = max(length(refractView) - dist, 0.0);
    }
    vec3 behind = toLinear(texture(uSceneColor, refractUv).rgb);

    vec3 L = normalize(uSunDirection);
    float sunVisibility = waterSunVisibility(vWorldPos);
    // The key light on the water, in the working space, as the host's other shaders light.
    vec3 sunLight = uAmbientLight * sunVisibility * uSunColor;
    vec3 sunLinear = toLinear(sunLight);
    vec3 bodyLight = vec3(uAmbientLight * 0.55) + sunLight * (0.6 * max(L.y, 0.0));

    vec3 color;
    if (outside) {
        // ---- Through the water ------------------------------------------------------------
        // Caustics on what lies under the surface: where the sun's rays, bent by the ripples
        // above a point of the bed, bunch together. Followed back up the sun's direction so
        // the network shifts with depth.
        if (uCaustics.x > 0.0 && refractDepth < 1.0 && L.y > 0.02) {
            vec3 scenePos = transpose(mat3(uView)) * (refractView - uView[3].xyz);
            float below = vWorldPos.y - scenePos.y;
            if (below > 0.0) {
                vec2 at = scenePos.xz + uRenderOrigin.xz + L.xz * (below / max(L.y, 0.25));
                float reach = smoothstep(0.0, 0.4, below) * exp(-below * 3.0 / max(uCaustics.z, 0.1))
                        * (1.0 - smoothstep(48.0, 96.0, dist));
                float light = dot(sunLight, vec3(0.2126, 0.7152, 0.0722)) * L.y;
                behind *= 1.0 + caustics(at, uCaustics.y, t) * uCaustics.x * reach * light * 4.0;
            }
        }
        vec3 transmit = exp(-uAbsorption * thickness);
        float body = 1.0 - exp(-uScatterDensity * thickness);
        // Sunlight scattered forward through the crest of a ripple, looking toward a low sun.
        float crest = pow(clamp(dot(V, -normalize(L + N * 0.6)), 0.0, 1.0), 3.0)
                * smoothstep(0.35, 0.75, rippleHeight);
        vec3 scatter = toLinear(uScatterColor * bodyLight)
                + toLinear(uScatterColor * vec3(0.85, 1.25, 1.1)) * sunLinear * (uScatterSun * crest);
        // A falling sheet is aerated: it reads as water however thin.
        body = max(body, vFalling * 0.45);
        vec3 through = behind * transmit * (1.0 - body) + scatter * body;

        // ---- Mirrored by the water --------------------------------------------------------
        vec3 R = reflect(-V, N);
        // A reflection ray cannot dive under the surface it left.
        float under = dot(R, geoN);
        if (under < 0.02) R = normalize(R + geoN * (0.02 - under));
        vec3 mirrored = toLinear(waterSky(R));
        vec4 found = reflectScene(vViewPos, mat3(uView) * R, pixelNoise(gl_FragCoord.xy));
        mirrored = mix(mirrored, found.rgb, found.a);
        float fresnel = uF0 + (1.0 - uF0) * pow(1.0 - NdotV, 5.0);
        // The mirror fades in over the first hand of water, so a shoreline has no hard rim.
        float film = smoothstep(0.0, 0.12, thickness);
        float mirror = fresnel * uReflectionStrength * film;

        // The sun's glitter: a GGX lobe, rougher far away where the ripples are below a pixel.
        float rough = mix(uRoughness.y, uRoughness.x, detail);
        float a2 = rough * rough * rough * rough;
        vec3 H = normalize(L + V);
        float NdotH = clamp(dot(N, H), 0.0, 1.0);
        float d = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
        float lobe = a2 / (PI * d * d);
        float fresnelH = uF0 + (1.0 - uF0) * pow(1.0 - clamp(dot(H, V), 0.0, 1.0), 5.0);
        vec3 glitter = sunLinear * min(lobe * fresnelH * 0.25, uSunSpecular) * film
                * step(0.0, dot(geoN, L));

        vec3 lit = mix(through, mirrored, mirror) + glitter;

        // Foam: on water too thin to be clear of the shore, broken up by the ripples, and the
        // white rivulets of a falling sheet.
        float foam = 0.0;
        if (uFoam.y > 0.0) {
            float shore = sky ? 0.0 : 1.0 - smoothstep(0.0, max(uFoam.x, 1e-3), thickness);
            float lace = smoothstep(0.35, 0.75, rippleHeight + shore * 0.45);
            foam = shore * lace * uFoam.y * (0.3 + 0.7 * detail);
            foam = max(foam, smoothstep(0.58, 0.85, rippleHeight) * vFalling * 0.6);
        }
        lit = mix(lit, toLinear(uFoamColor * (bodyLight + vec3(0.25))), clamp(foam, 0.0, 1.0));
        color = toWorking(lit);
    } else {
        // ---- From inside: Snell's window --------------------------------------------------
        // The eye ray leaves the water bent away from the normal; past the critical angle it
        // cannot leave at all and the surface is a mirror of the depths.
        float ior = 1.0 / uEta;
        float cosIn = NdotV;
        float k = 1.0 - ior * ior * (1.0 - cosIn * cosIn);
        // The window's rim is soft: ripples far smaller than a pixel smear the critical angle.
        float window = smoothstep(0.0, 0.30, k);
        vec3 outDir = refract(-V, N, ior);
        vec3 above = sky && k > 0.0 ? toLinear(waterSky(normalize(outDir))) : behind;
        float cosOut = sqrt(max(k, 0.0));
        float fresnel = uF0 + (1.0 - uF0) * pow(1.0 - cosOut, 5.0);
        vec3 R = reflect(-V, N);
        vec3 depths = toLinear(uUnderwaterColor);
        vec4 found = reflectScene(vViewPos, mat3(uView) * R, pixelNoise(gl_FragCoord.xy));
        depths = mix(depths, found.rgb, found.a * 0.8);
        float through = window * (1.0 - fresnel);
        // A falling sheet seen from inside stays a sheet of water, not a window.
        through *= 1.0 - vFalling * 0.5;
        color = toWorking(mix(depths, above, through));
    }

    color = waterLocalLight(color, uScatterColor, vWorldPos, N);
    color = waterFog(color, vWorldPos);
    fragColor = vec4(color, 1.0);
}
