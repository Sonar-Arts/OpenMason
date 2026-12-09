#version 330 core
// @volume-defines

// The volumetrics pass's march (Cenda cx_volume_*, OpenMason #112): each pixel's view ray is
// stepped through the medium's slab, front to back. What the medium is, and how a lit sample
// looks, is the host's module (volume_common.glsl); the march owns the stepping and reads each
// sample's light from the light volume instead of marching toward the light.
//
//  - Steps grow with distance, stride through clear air, shorten inside dense medium so no
//    step crosses more than a set optical depth, and are stretched to fit a ray that grazes
//    the slab into the step budget.
//  - The first step is dithered per pixel and frame; volume_temporal.frag averages the grain.
//  - Interleaved, a frame marches one pixel of every 2x2 block of the buffer, in rotation, and
//    volume_temporal.frag keeps the other three from the reprojected history.
//  - Quality falls with distance (VOL_QUALITY_*), the boundaries dithered so no ring shows.
//  - Near the eye two extra samples, a short way toward the light and straight up, keep the
//    fine self-shadowing (lit rims, creases) the light volume's texels are too coarse for.
//
// Output (the buffer's resolution, or the interleaved share of it): rgb = light, premultiplied; a = how much of the scene behind
// survives. Composite with blend (ONE, SRC_ALPHA). Second output: how far along the ray the
// medium a pixel shows sits (VOL_NO_MEDIUM / VOL_OCCLUDED where none), which the temporal pass
// reprojects it by and hosts sort translucent surfaces against.

#include "/shaders/volume/volume_common.glsl"

in vec2 vUv;
layout(location = 0) out vec4 fragColor;
layout(location = 1) out float volDistance;

uniform sampler2D uVolSceneDepth;   // full resolution
uniform mat4 uVolInvViewProj;       // render space
uniform vec3 uVolCamPos;            // render space
uniform int uVolFrame;
uniform int uVolDivisor;            // full-resolution texels per buffer pixel, per axis
// Interleaving: this target holds one pixel of every x-by-x block of the buffer, the one at
// offset yz this frame (x = 1: the target is the buffer).
uniform ivec3 uVolInterleave;
uniform vec2 uVolBufferSize;
uniform vec2 uVolLod;               // ray distances where VOL_QUALITY_MEDIUM and _LOW begin
uniform vec4 uVolStep;              // shortest step, longest, growth per block of distance, clear-air stride
uniform vec4 uVolMarch;             // most optical depth per step, transmittance that ends a ray,
                                    // VOL_QUALITY_LOW stride, the extra light sample's reach (0 = none)
uniform vec3 uVolLodShape;          // pixel width from which quality is at least MEDIUM, share the
                                    // boundaries are dithered by, transmittance below which the
                                    // extra light sample drops to VOL_QUALITY_LIGHT
uniform vec2 uVolLocal;             // blocks of the column overhead the extra sky samples read
                                    // (0 = none); the lowest quality that still takes the extra samples
uniform int uVolMaxSteps;

const int VOL_STEP_LIMIT = 512;
const float VOL_NO_MEDIUM = -1.0;
// Where scene geometry ends the ray before it reaches any medium: not sky, so the temporal
// pass keeps it out of its history clamp.
const float VOL_OCCLUDED = -2.0;

// @volume-module

vec3 volWorldAt(vec2 uv, float depth) {
    vec4 p = uVolInvViewProj * vec4(vec3(uv, depth) * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

// Interleaved gradient noise, shifted by the golden ratio every frame, so each pixel's offsets
// fill [0, 1) evenly over the frames the temporal pass averages.
float volDitherAt(vec2 frag) {
    float ign = fract(52.9829189 * fract(dot(frag, vec2(0.06711056, 0.00583715))));
    return fract(ign + 0.61803399 * float(uVolFrame & 63));
}

// Farthest scene depth over the full-resolution texels under pixel `px`: a pixel straddling a
// silhouette then marches the sky behind it, and the depth-aware composite keeps that medium
// off the nearer surface. volume_composite.frag rebuilds it the same way.
float volSceneDepthFarthest(ivec2 px) {
    ivec2 last = textureSize(uVolSceneDepth, 0) - 1;
    ivec2 p = px * uVolDivisor;
    float depth = 0.0;
    for (int y = 0; y < uVolDivisor; y++) {
        for (int x = 0; x < uVolDivisor; x++) {
            depth = max(depth, texelFetch(uVolSceneDepth, min(p + ivec2(x, y), last), 0).r);
        }
    }
    return depth;
}

int volQuality(float t, float footprint, float dither) {
    float k = 1.0 + uVolLodShape.y * (2.0 * dither - 1.0);
    int level = t >= uVolLod.y * k ? VOL_QUALITY_LOW : (t >= uVolLod.x * k ? VOL_QUALITY_MEDIUM : VOL_QUALITY_FULL);
    return max(level, footprint > uVolLodShape.x * (0.75 + 0.5 * dither) ? VOL_QUALITY_MEDIUM : VOL_QUALITY_FULL);
}

float volStepAt(float t) {
    return clamp(t * uVolStep.z, uVolStep.x, uVolStep.y);
}

// Steps volStepAt takes from t0 to t1 (no clear-air striding): the shortest up close, then
// growing geometrically, then the longest.
float volStepsNeeded(float t0, float t1) {
    float near = uVolStep.x / uVolStep.z, far = uVolStep.y / uVolStep.z;
    float n = max(min(t1, near) - t0, 0.0) / uVolStep.x;
    float g0 = max(t0, near), g1 = min(t1, far);
    if (g1 > g0) n += log(g1 / g0) / uVolStep.z;
    n += max(t1 - max(t0, far), 0.0) / uVolStep.y;
    return n;
}

void main() {
    // The buffer pixel this fragment marches.
    ivec2 pixel = min(ivec2(gl_FragCoord.xy) * uVolInterleave.x + uVolInterleave.yz, ivec2(uVolBufferSize) - 1);
    vec2 uv = (vec2(pixel) + 0.5) / uVolBufferSize;
    vec3 ro = uVolCamPos;
    vec3 rd = normalize(volWorldAt(uv, 1.0) - ro);
    // Taken here, in uniform control flow, where derivatives are defined; neighbouring
    // fragments are uVolInterleave.x buffer pixels apart.
    float pixelAngle = max(length(dFdx(rd)), length(dFdy(rd))) / float(uVolInterleave.x);

    float depth = volSceneDepthFarthest(pixel);
    // The fade is measured across the ground, so the medium ends over the same ground whatever
    // the ray's slope.
    float across = length(rd.xz);
    float tReach = across > 1e-5 ? uVolFade.y / across : 1e9;
    float tScene = depth < 1.0 ? length(volWorldAt(uv, depth) - ro) : 1e9;
    float tLimit = min(tReach, tScene);

    // Clip to the slab.
    float tNear = 0.0, tFar = tReach;
    bool slab = true;
    if (abs(rd.y) < 1e-5) {
        if (ro.y < uVolLightSlab.x || ro.y > uVolLightSlab.y) slab = false;
    } else {
        float ta = (uVolLightSlab.x - ro.y) / rd.y;
        float tb = (uVolLightSlab.y - ro.y) / rd.y;
        tNear = max(tNear, min(ta, tb));
        tFar = min(tFar, max(ta, tb));
    }
    if (tNear >= tFar) slab = false;
    if (tLimit <= tNear) slab = false;
    tFar = min(tFar, tLimit);

    float entry = volEntry(ro.y, rd.y);
    bool occluded = entry < VOL_NO_ENTRY && tScene <= entry;

    float rayDither = volDitherAt(vec2(pixel) + 0.5);
    gVolDither = rayDither;
    VolRay ray = VolRay(ro, rd, across, pixelAngle, rayDither, tScene, tLimit, entry);
    VolHostRay host = volRayBegin(ray);
    VolGathered g = VolGathered(1.0, vec3(0.0), 0.0, 0.0);

    volBefore(ray, host, g);
    if (g.transmittance < uVolMarch.y) slab = false;

    // A ray whose crossing needs more steps than the budget has them all stretched to fit, so
    // it never stops short of the far medium.
    int maxSteps = min(uVolMaxSteps, VOL_STEP_LIMIT);
    float scale = slab ? max(1.0, volStepsNeeded(tNear, tFar) / float(max(maxSteps - 8, 1))) : 1.0;
    float t = tNear + scale * volStepAt(tNear) * rayDither;
    float localStep = uVolMarch.w;
    // Extra distance the last clear-air stride took beyond a plain step.
    float overshoot = 0.0;
    for (int i = 0; slab && i < maxSteps && t < tFar; i++) {
        float footprint = t * pixelAngle;
        int quality = volQuality(t, footprint, rayDither);
        float ds = scale * volStepAt(t) * (quality == VOL_QUALITY_LOW ? uVolMarch.z : 1.0);
        vec3 p = ro + rd * t;
        VolSite site = volSite(p);
        bool covered;
        VolSample s = volSample(site, p, footprint, quality, covered);
        // A stride out of clear air landed in the medium: back up to a plain step past the
        // clear sample, or how deep a pixel enters depends on its dither and the grain shows
        // through as light.
        if (covered && overshoot > 0.0) {
            t -= overshoot;
            overshoot = 0.0;
            continue;
        }
        if (s.extinction > 0.0) {
            ds = min(ds, max(uVolMarch.x / s.extinction, uVolStep.x * 0.25));
            // The sample's light: the light volume, plus (near the eye) the medium right next
            // to the sample, read at the pixel's own detail: one step toward light 0 and one
            // straight up. The volume's texels are blocks across; these two keep the lit rims
            // and the creases of a shaded underside that are finer than that.
            bool local = quality <= int(uVolLocal.y);
            vec3 lightDepth;
            if (local && quality == VOL_QUALITY_FULL && localStep > 0.0) {
                vec3 q = p + uVolLightDir[0] * (0.5 * localStep);
                VolSite near = volSite(q);
                bool nearCovered;
                float shadow = volSample(near, q, max(footprint, localStep),
                        g.transmittance > uVolLodShape.z ? VOL_QUALITY_FULL : VOL_QUALITY_LIGHT, nearCovered).shadow;
                lightDepth = volLightDepth(p + uVolLightDir[0] * localStep);
                lightDepth.r += shadow * localStep;
            } else {
                lightDepth = volLightDepth(p);
            }
            if (local && uVolLocal.x > 0.0) {
                // What hides the sky is close by, so here the volume's coarse sky channel gives
                // way to the column itself: its near third and the rest at full quality, one
                // sample for both at medium. The column overhead is the sample's own, so its
                // site is reused.
                float reach = uVolLocal.x;
                bool aboveCovered;
                VolSite above = site;
                if (quality == VOL_QUALITY_FULL) {
                    float near = volSample(above, p + vec3(0.0, reach / 3.0, 0.0), footprint, VOL_QUALITY_LIGHT,
                            aboveCovered).sky;
                    above = site;
                    float far = volSample(above, p + vec3(0.0, reach, 0.0), footprint, VOL_QUALITY_LIGHT,
                            aboveCovered).sky;
                    lightDepth.g = (near + 2.0 * far) * (reach / 3.0);
                } else {
                    lightDepth.g = volSample(above, p + vec3(0.0, reach * (7.0 / 9.0), 0.0), footprint,
                            VOL_QUALITY_LIGHT, aboveCovered).sky * reach;
                }
            }
            vec3 lit = volShade(ray, host, site, s, p, t, lightDepth, quality);
            // The medium thins out toward the fade distance instead of ending in a wall.
            float fade = 1.0 - smoothstep(uVolFade.x, uVolFade.y, t * across);
            volGather(g, lit, 1.0 - exp(-s.extinction * fade * min(ds, tFar - t)), t);
            if (g.transmittance < uVolMarch.y) break;
        }
        overshoot = covered ? 0.0 : ds * (uVolStep.w - 1.0);
        t += ds + overshoot;
    }

    volAfter(ray, host, g);

    if (g.transmittance >= 1.0) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        volDistance = occluded ? VOL_OCCLUDED : VOL_NO_MEDIUM;
        return;
    }
    volFinish(ray, host, g);
    // A ray that ended because nothing more could show through it is opaque: the share it
    // stopped at is not light that gets through. Left in, a source hundreds of times brighter
    // than the sky behind the medium (the sun's disc) stayed visible through the thickest of it.
    float through = max(g.transmittance - uVolMarch.y, 0.0) / (1.0 - uVolMarch.y);
    fragColor = vec4(g.light, through);
    volDistance = g.opacitySum > 1e-4 ? g.distanceSum / g.opacitySum : VOL_NO_MEDIUM;
}
