#version 330 core
// @volume-defines

// The volumetrics pass's march (Cenda cx_volume_*, OpenMason #112): each pixel's view ray is
// stepped through the medium's slab, front to back. What the medium is, and how a lit sample
// looks, is the host's module (volume_common.glsl); the march owns the stepping and reads each
// sample's light from the light volume instead of marching toward the light.
//
//  - Steps grow with distance, stride through clear air, shorten inside dense medium so no
//    step crosses more than a set optical depth (the more, the less still shows there), and are
//    stretched to fit a ray that grazes the slab into the step budget. Where the module says how far the air is empty
//    (VOL_MODULE_CLEAR), the march jumps that far instead of stepping.
//  - The first step is dithered per pixel and frame; volume_temporal.frag averages the grain.
//  - Interleaved, a frame marches one pixel of every 2x2 block of the buffer, in rotation, and
//    volume_temporal.frag keeps the other three from the reprojected history.
//  - Quality falls with distance (VOL_QUALITY_*), the boundaries dithered step by step so no ring shows.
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
uniform mat4 uVolInvViewProjRel;    // to render space, from the eye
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
// Steps inside the medium grow as less shows through what is before them, up to 1 / this times.
const float VOL_DEEPEST_SHARE = 0.35;
// ...and are this share of their length where most still shows through: what is seen of a medium is its surface, whose
// thin edges a full step hits or misses by its dither. Only as far as the step budget allows.
const float VOL_SURFACE_STEP = 0.5;
const float VOL_NO_MEDIUM = -1.0;
// Where scene geometry ends the ray before it reaches any medium: not sky, so the temporal
// pass keeps it out of its history clamp.
const float VOL_OCCLUDED = -2.0;

// @volume-module

// From the eye to the point seen at uv and depth. Never through its place in the world: high up or far out, that rounds off
// more than a pixel's height of the ray, and the medium showed level lines.
vec3 volRayTo(vec2 uv, float depth) {
    vec4 p = uVolInvViewProjRel * vec4(vec3(uv, depth) * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

// Dave Hoskins' sine-free hash: uniform on [0, 1), no visible pattern.
float volHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Blue noise, shifted by the golden ratio every visit: neighbours get unlike offsets, so the temporal pass's clamp sees
// their whole range, and each pixel's fill [0, 1) evenly over the frames it averages. Laid over the fragments marched
// together, not the buffer's pixels, or interleaving would thin it out.
//
// Not a gradient noise (fract of a plane wave): shifting that by a constant only slides it across the screen, and
// where the camera moved the picture along with it, history averaged the same offsets over and over and the medium
// showed stripes.
float volDither() {
    vec2 at = floor(gl_FragCoord.xy);
    float x = volHash(at) - 0.25 * (volHash(at + vec2(1.0, 0.0)) + volHash(at - vec2(1.0, 0.0))
            + volHash(at + vec2(0.0, 1.0)) + volHash(at - vec2(0.0, 1.0)));
    // The difference's distribution function (a fit), which makes it uniform again.
    float x2 = x * x;
    float even = clamp(0.5 + x * (1.01405 + x2 * (-0.27216 + x2 * (-1.25801 + x2 * 1.07605))), 0.0, 0.999);
    // The pixels of an interleaved block take a quarter each.
    return fract(even + 0.61803399 * float(uVolFrame & 63) + dot(vec2(uVolInterleave.yz), vec2(0.5, 0.25)));
}

// Farthest scene depth over the full-resolution texels under pixel `px`: a pixel straddling a
// silhouette then marches the sky behind it, and the depth-aware composite keeps that medium
// off the nearer surface. volume_composite.frag rebuilds it the same way.
//
// The loops run to the largest divisor and repeat texels below it: with the uniform as their limit, NVIDIA's driver
// compiled the whole march again whenever a host changed the divisor, and the frame stood still for seconds.
const int VOL_DIVISOR_MAX = 4;
float volSceneDepthFarthest(ivec2 px) {
    ivec2 last = textureSize(uVolSceneDepth, 0) - 1;
    ivec2 p = px * uVolDivisor;
    float depth = 0.0;
    for (int y = 0; y < VOL_DIVISOR_MAX; y++) {
        for (int x = 0; x < VOL_DIVISOR_MAX; x++) {
            depth = max(depth, texelFetch(uVolSceneDepth, min(p + min(ivec2(x, y), uVolDivisor - 1), last), 0).r);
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

// The solutions of bend * t * t + slope * t + c = 0, smaller first; false when there are none. bend > 0.
bool volCrossings(float bend, float slope, float c, out vec2 t) {
    float root = slope * slope - 4.0 * bend * c;
    t = vec2(0.0);
    if (root < 0.0) return false;
    // The form that never subtracts nearly equal numbers.
    float q = -0.5 * (slope + (slope < 0.0 ? -sqrt(root) : sqrt(root)));
    float a = q / bend, b = abs(q) > 1e-12 ? c / q : 0.0;
    t = vec2(min(a, b), max(a, b));
    return true;
}

// The stretch of a ray from height y, slope and bend as VolRay's, that holds all it has in the slab, within
// 0 .. tMax; false when it has none. A ray that leaves the sinking slab downward and meets it again farther on
// has the gap in its stretch.
bool volSlabSpan(float y, float slope, float bend, float tMax, out float tNear, out float tFar) {
    tNear = 0.0;
    tFar = tMax;
    if (bend < 1e-10) {
        if (abs(slope) < 1e-5) return y >= uVolLightSlab.x && y <= uVolLightSlab.y;
        float ta = (uVolLightSlab.x - y) / slope, tb = (uVolLightSlab.y - y) / slope;
        tNear = max(tNear, min(ta, tb));
        tFar = min(tFar, max(ta, tb));
        return tNear < tFar;
    }
    vec2 t;
    if (!volCrossings(bend, slope, y - uVolLightSlab.y, t)) return false;   // over it all the way
    tNear = max(tNear, t.x);
    tFar = min(tFar, t.y);
    if (volCrossings(bend, slope, y - uVolLightSlab.x, t)) {
        // Under it between the two.
        if (tNear > t.x && tNear < t.y) tNear = t.y;
        if (tFar > t.x && tFar < t.y) tFar = t.x;
    }
    return tNear < tFar;
}

void main() {
    // The buffer pixel this fragment marches.
    ivec2 pixel = min(ivec2(gl_FragCoord.xy) * uVolInterleave.x + uVolInterleave.yz, ivec2(uVolBufferSize) - 1);
    vec2 uv = (vec2(pixel) + 0.5) / uVolBufferSize;
    vec3 ro = uVolCamPos;
    vec3 rd = normalize(volRayTo(uv, 1.0));
    // Taken here, in uniform control flow, where derivatives are defined; neighbouring
    // fragments are uVolInterleave.x buffer pixels apart.
    float pixelAngle = max(length(dFdx(rd)), length(dFdy(rd))) / float(uVolInterleave.x);

    float depth = volSceneDepthFarthest(pixel);
    // The fade is measured across the ground, so the medium ends over the same ground whatever
    // the ray's slope.
    float across = length(rd.xz);
    float tReach = across > 1e-5 ? uVolFade.y / across : 1e9;
    float tScene = depth < 1.0 ? length(volRayTo(uv, depth)) : 1e9;
    // What lies behind a surface that dissolves into the sky shows for the share of it that is gone.
    float dissolved = depth < 1.0 ? volDissolved(tScene * across) : 0.0;
    float tLimit = dissolved > 0.0 ? tReach : min(tReach, tScene);

    // Clip to the slab.
    float bend = uVolLightSlab.w * across * across;
    float tNear, tFar;
    bool slab = volSlabSpan(ro.y, rd.y, bend, tReach, tNear, tFar);
    if (tLimit <= tNear) slab = false;
    tFar = min(tFar, tLimit);

    float entry = volEntry(ro.y, rd.y);
    bool occluded = entry < VOL_NO_ENTRY && depth < 1.0 && volHides(tScene, across, entry);

    float rayDither = volDither();
    gVolDither = rayDither;
    VolRay ray = VolRay(ro, rd, across, bend, pixelAngle, rayDither, tScene, tLimit, entry);
    VolHostRay host = volRayBegin(ray);
    VolGathered g = VolGathered(1.0, vec3(0.0), 0.0, 0.0);

    volBefore(ray, host, g);
    if (g.transmittance < uVolMarch.y) slab = false;

    // A ray whose crossing needs more steps than the budget has them all stretched to fit, so
    // it never stops short of the far medium.
    int maxSteps = min(uVolMaxSteps, VOL_STEP_LIMIT);
    float budget = float(max(maxSteps - 8, 1));
    float needed = slab ? volStepsNeeded(tNear, tFar) : 0.0;
    float scale = max(1.0, needed / budget);
    // Steps it has over, which go into shortening those at the medium's surface.
    float spare = budget - needed;
    float t = tNear + scale * volStepAt(tNear) * rayDither;
    float localStep = uVolMarch.w;
    // Extra distance the last clear-air stride took beyond a plain step.
    float overshoot = 0.0;
    for (int i = 0; slab && i < maxSteps && t < tFar; i++) {
        float footprint = t * pixelAngle;
        // Drawn anew each step: by one draw for the whole ray, neighbours lay wholly on either side of a boundary, and
        // where the qualities are lit unlike it was drawn in static.
        gVolDither = fract(rayDither + 0.61803399 * float(i));
        int quality = volQuality(t, footprint, gVolDither);
        float ds = scale * volStepAt(t) * (quality == VOL_QUALITY_LOW ? uVolMarch.z : 1.0);
        vec3 p = ro + rd * t;
        p.y += bend * t * t;
#ifdef VOL_MODULE_CLEAR
        float clear = volClear(p, vec3(rd.x, rd.y + 2.0 * bend * t, rd.z), bend);
        if (clear > ds) {
            // Lands a dithered part of a step past the empty stretch, or every ray would sample
            // the medium at the same depths from its edge and the steps would show as bands.
            t += clear + scale * volStepAt(t + clear) * rayDither;
            overshoot = 0.0;
            continue;
        }
#endif
        VolSite site = volSite(p);
        bool covered;
        // Detail finer than the steps is hit or missed by the dither, and shows as grain: it is read no finer than they can
        // tell apart. Only for what they have grown by, so the medium near the eye keeps all it has.
        VolSample s = volSample(site, p, max(footprint, ds - uVolStep.x), quality, covered);
        // A stride out of clear air landed in the medium: back up to a plain step past the
        // clear sample, or how deep a pixel enters depends on its dither and the grain shows
        // through as light.
        if (covered && overshoot > 0.0) {
            t -= overshoot;
            overshoot = 0.0;
            continue;
        }
        if (covered && spare > 0.0) {
            float share = mix(1.0, VOL_SURFACE_STEP, smoothstep(0.3, 0.8, g.transmittance));
            ds *= share;
            spare -= 1.0 - share;
        }
        if (s.extinction > 0.0) {
            // A sample counts for as much as still shows of it: the deeper it lies, the more it may stand for.
            ds = min(ds, max(uVolMarch.x / (s.extinction * max(g.transmittance, VOL_DEEPEST_SHARE)), uVolStep.x * 0.25));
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
            gVolTransmittance = g.transmittance;
            vec3 lit = volShade(ray, host, site, s, p, t, lightDepth, quality);
            // The medium thins out toward the fade distance instead of ending in a wall.
            float fade = 1.0 - smoothstep(uVolFade.x, uVolFade.y, t * across);
            float span = min(ds, tFar - t);
            span -= (1.0 - dissolved) * clamp(t + span - tScene, 0.0, span);
            volGather(g, lit, 1.0 - exp(-s.extinction * fade * span), t);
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
