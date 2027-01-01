#version 330 core

// Temporal accumulation of the volumetrics march (volume_march.frag) into the buffer the
// composite draws. The march dithers its first step differently every frame; blending each
// frame into the reprojected history averages that grain away.
//
// Interleaved, the march visited one pixel of every 2x2 block this frame. That pixel blends as
// ever; the other three keep their history, moved to where they are now and held inside what
// this frame's samples around them allow, and where there is no history (a cut, an uncovered
// edge) they take those samples' average until their own turn comes.
//
// With a quarter of the samples a pixel's own average is noisier, so what a marched one adds is first held inside its
// neighbours' range and drawn halfway to their average: an edge that one ray in ten hits otherwise leaves specks that
// outlast many frames.
//
// Reprojection is camera-relative, so a render-origin rebase between frames changes nothing: a
// pixel's point is its ray at the distance the march found its medium at, moved into last
// frame's camera by the world-space camera delta. History is clamped to the current
// neighbourhood, so what reprojects wrongly (parallax, drift, disocclusion) cannot ghost.
//
// A pixel only mixes with pixels whose rays ran about as far before the scene ended them, in
// this frame's samples and in the history (which records that distance). A ray that stops on a
// hillside holds none of the medium behind it: taken into the sky pixels beside it, by the
// average, the clamp or the history filter, it drew a clear outline around foreground geometry.
// Comparing with the medium's entry alone misses that whenever the eye is inside the slab, where
// the medium starts at the eye and no surface is in front of it.

uniform vec4 uVolLightSlab;         // bottom, top (render space), 1 / (top - bottom), curve
const float VOL_NO_ENTRY = 1e6;
// @volume-entry

#include "/shaders/volume/volume_reach.glsl"

in vec2 vUv;
layout(location = 0) out vec4 fragColor;
// r = distance to the medium this pixel shows (VOL_NO_MEDIUM / VOL_OCCLUDED where none),
// g = how far its ray sees (volSeen), 0 where the scene hid every layer.
layout(location = 1) out vec2 fragAux;

uniform sampler2D uVolCurrent;          // this frame's march: rgb light, a transmittance
uniform sampler2D uVolDistance;         // this frame's march: distance to the medium, < 0 = none
uniform sampler2D uVolHistory;          // last frame's result
uniform sampler2D uVolHistoryAux;       // last frame's fragAux
uniform sampler2D uVolSceneDepth;       // full resolution
uniform bool uVolHistoryValid;
uniform int uVolDivisor;                // full-resolution texels per buffer pixel, per axis
uniform ivec3 uVolInterleave;           // block size; the offset the march visited this frame
uniform mat4 uVolInvViewProjRel;        // to render space, from the eye, this frame
uniform vec3 uVolCamPos;                // render space, this frame
uniform mat4 uVolPrevViewProjRel;       // last frame's projection * view rotation (camera at origin)
uniform vec3 uVolCamDelta;              // camera world position now minus last frame's
uniform vec2 uVolTemporal;              // share of a marched pixel that is history; distance a ray
                                        // with no medium is reprojected at

const float VOL_NO_MEDIUM = -1.0;
const float VOL_OCCLUDED = -2.0;
// Two rays ran equally far when their lengths differ by less than this share of the shorter.
// Loose enough for the ground seen at a slant, far tighter than a ridge against the sky.
const float VOL_SAME_REACH = 0.25;

bool volSameReach(float a, float b) {
    return abs(a - b) < VOL_SAME_REACH * min(a, b);
}

bool volOccluded(float d) {
    return d <= VOL_OCCLUDED + 0.5;
}

// From the eye to the point seen at uv and depth. Never through its place in the world: high up or far out, that rounds off
// more than a pixel's height of the ray, and the medium showed level lines.
vec3 volRayTo(vec2 uv, float depth) {
    vec4 p = uVolInvViewProjRel * vec4(vec3(uv, depth) * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

// As volume_march.frag's: the farthest scene depth under buffer pixel `px`.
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

// The ray of buffer pixel `px`: x = how far off the scene ends it (VOL_SKY_DISTANCE for sky), y = blocks of ground it
// covers per block.
vec2 volSceneRay(ivec2 px) {
    float depth = volSceneDepthFarthest(px);
    vec2 uv = (vec2(px) + 0.5) / vec2(textureSize(uVolHistory, 0));
    vec3 ray = volRayTo(uv, depth);
    float d = length(ray);
    return vec2(depth >= 1.0 ? VOL_SKY_DISTANCE : d, length(ray.xz) / d);
}

// How far the ray of buffer pixel `px` sees.
float volReach(ivec2 px) {
    vec2 ray = volSceneRay(px);
    return volSeen(ray.x, ray.y);
}

// Bilinear history at uv over only the texels whose rays ran as far as `reach`; a < 0 when none did.
vec4 volMatchingHistory(vec2 uv, float reach) {
    ivec2 size = textureSize(uVolHistory, 0);
    vec2 pos = uv * vec2(size) - 0.5;
    ivec2 base = ivec2(floor(pos));
    vec2 f = pos - vec2(base);
    vec4 sum = vec4(0.0);
    float weight = 0.0;
    for (int y = 0; y <= 1; y++) {
        for (int x = 0; x <= 1; x++) {
            ivec2 q = clamp(base + ivec2(x, y), ivec2(0), size - 1);
            float w = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y)
                    * (volSameReach(texelFetch(uVolHistoryAux, q, 0).g, reach) ? 1.0 : 0.0);
            sum += texelFetch(uVolHistory, q, 0) * w;
            weight += w;
        }
    }
    return weight > 1e-3 ? sum / weight : vec4(-1.0);
}

// History at uv through a Catmull-Rom filter (five bilinear taps; the four corners of the 4x4
// footprint, a few percent of its weight, are left out and the rest renormalised). A moving
// camera resamples the history every frame, and bilinear resampling blurs a little more each
// time: after the few frames an interleaved pixel waits for its turn, the clouds' creases had
// gone soft. The caller clamps the result to this frame's samples, which also takes the filter's
// overshoot. Only where every texel under it ran as far: at a silhouette the masked
// bilinear read takes over.
vec4 volSharpHistory(vec2 uv) {
    vec2 size = vec2(textureSize(uVolHistory, 0));
    vec2 pos = uv * size;
    vec2 centre = floor(pos - 0.5) + 0.5;
    vec2 f = pos - centre;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 t0 = (centre - 1.0) / size;
    vec2 t3 = (centre + 2.0) / size;
    vec2 t12 = (centre + w2 / w12) / size;
    vec4 sum = textureLod(uVolHistory, vec2(t12.x, t0.y), 0.0) * (w12.x * w0.y)
            + textureLod(uVolHistory, vec2(t0.x, t12.y), 0.0) * (w0.x * w12.y)
            + textureLod(uVolHistory, vec2(t12.x, t12.y), 0.0) * (w12.x * w12.y)
            + textureLod(uVolHistory, vec2(t3.x, t12.y), 0.0) * (w3.x * w12.y)
            + textureLod(uVolHistory, vec2(t12.x, t3.y), 0.0) * (w12.x * w3.y);
    float weight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return sum / weight;
}

// The history a pixel whose ray runs `reach` reprojects to: sharp where the rays all around that
// point ran as far last frame, masked bilinear at a silhouette; a < 0 where none did.
vec4 volHistoryAt(vec2 uv, float reach) {
    ivec2 size = textureSize(uVolHistoryAux, 0);
    ivec2 base = ivec2(floor(uv * vec2(size) - 0.5));
    bool same = true;
    for (int y = -1; y <= 2; y++) {
        for (int x = -1; x <= 2; x++) {
            // The corners carry no weight in volSharpHistory.
            if ((x == -1 || x == 2) && (y == -1 || y == 2)) continue;
            same = same && volSameReach(
                    texelFetch(uVolHistoryAux, clamp(base + ivec2(x, y), ivec2(0), size - 1), 0).g, reach);
        }
    }
    return same ? volSharpHistory(uv) : volMatchingHistory(uv, reach);
}

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    int n = uVolInterleave.x;
    ivec2 marchSize = textureSize(uVolCurrent, 0);
    ivec2 cell = min(px / n, marchSize - 1);
    // Whether the march visited this very pixel this frame.
    bool fresh = n == 1 || px - (px / n) * n == uVolInterleave.yz;

    vec3 rd = normalize(volRayTo(vUv, 1.0));

    vec2 scene = volSceneRay(px);
    float reach = volSeen(scene.x, scene.y);
    vec4 current = vec4(0.0, 0.0, 0.0, 1.0);
    float t = VOL_NO_MEDIUM;
    bool hidden;
    if (fresh) {
        current = texelFetch(uVolCurrent, cell, 0);
        t = texelFetch(uVolDistance, cell, 0).r;
        hidden = volOccluded(t);
    } else {
        // The march's own test, for a pixel it did not visit.
        float entry = volEntry(uVolCamPos.y, rd.y);
        hidden = entry < VOL_NO_ENTRY && volHides(scene.x, scene.y, entry);
    }
    // Hidden behind the scene: nothing to accumulate (the composite ignores it).
    if (hidden) {
        fragColor = current;
        fragAux = vec2(VOL_OCCLUDED, 0.0);
        return;
    }

    // This frame's (noisy) samples around the pixel whose rays ran as far: their bounds, the nearest medium among
    // them (a clear pixel at a cloud's edge may have shown that cloud last frame, so it moves
    // with it), their tent-weighted average, and for a pixel the march skipped the
    // distance of the closest one. `stand` is the sample whose ray came nearest to running as
    // far, for a pixel none of them matches.
    // The bounds leave out the pixel's own sample, until it has been held inside them.
    vec4 lo = vec4(1e30), hi = vec4(-1e30);
    float nearest = 1e30;
    vec4 sum = vec4(0.0);
    float weight = 0.0, closest = 1e30, closestT = VOL_NO_MEDIUM;
    vec4 stand = vec4(0.0, 0.0, 0.0, 1.0);
    float standT = VOL_NO_MEDIUM, standDiff = 1e30;
    ivec2 lastPx = textureSize(uVolHistory, 0) - 1;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            ivec2 q = clamp(cell + ivec2(x, y), ivec2(0), marchSize - 1);
            float d = texelFetch(uVolDistance, q, 0).r;
            if (volOccluded(d)) continue;
            vec4 c = texelFetch(uVolCurrent, q, 0);
            // The buffer pixel the sample was marched for.
            float ran = volReach(min(q * n + uVolInterleave.yz, lastPx));
            if (!volSameReach(ran, reach)) {
                float diff = abs(ran - reach);
                if (diff < standDiff) { standDiff = diff; stand = c; standT = d; }
                continue;
            }
            if (!fresh || q != cell) {
                lo = min(lo, c);
                hi = max(hi, c);
            }
            if (d >= 0.0) nearest = min(nearest, d);
            // Where that sample sits in the buffer.
            vec2 off = abs(vec2(q * n + uVolInterleave.yz - px));
            float w = max(0.0, 1.0 - off.x / float(2 * n)) * max(0.0, 1.0 - off.y / float(2 * n));
            sum += c * w;
            weight += w;
            float apart = off.x + off.y;
            if (apart < closest) { closest = apart; closestT = d; }
        }
    }
    if (fresh) {
        if (n > 1 && lo.a <= hi.a) current = mix(clamp(current, lo, hi), sum / weight, 0.5);
        lo = min(lo, current);
        hi = max(hi, current);
    } else {
        if (weight > 0.0) {
            current = sum / weight;
            t = closestT;
        } else {
            // No sample around it ran as far (a sliver of sky between two trunks): its own
            // history stands unclamped until its turn, or the nearest match where it has none.
            current = stand;
            t = standT;
            lo = vec4(-1e30);
            hi = vec4(1e30);
        }
    }
    fragAux = vec2(t >= 0.0 ? t : VOL_NO_MEDIUM, reach);
    if (!uVolHistoryValid) { fragColor = current; return; }

    if (t < 0.0) t = nearest;
    if (t > 1e29) {
        // No medium anywhere near: the first layer's entry, as good a guess as any.
        float entry = volEntry(uVolCamPos.y, rd.y);
        t = entry > 0.0 ? min(entry, uVolTemporal.y) : uVolTemporal.y;
    }

    vec4 prevClip = uVolPrevViewProjRel * vec4(rd * t + uVolCamDelta, 1.0);
    vec2 prevUv = prevClip.xy / prevClip.w * 0.5 + 0.5;
    if (prevClip.w <= 0.0 || any(lessThan(prevUv, vec2(0.0))) || any(greaterThan(prevUv, vec2(1.0)))) {
        fragColor = current;
        return;
    }
    // The surface this ray ends on, as far as it was from last frame's eye.
    float prevReach = reach < VOL_SKY_DISTANCE ? length(rd * reach + uVolCamDelta) : VOL_SKY_DISTANCE;
    vec4 history = volHistoryAt(prevUv, prevReach);
    // Just uncovered: something nearer ended the rays here last frame, so start afresh.
    if (history.a < 0.0) { fragColor = current; return; }
    history = clamp(history, lo, hi);
    if (fresh) {
        fragColor = mix(current, history, uVolTemporal.x);
    } else {
        fragColor = history;
        // The distance travels with the picture: what this pixel showed last frame.
        vec2 shown = texelFetch(uVolHistoryAux, clamp(ivec2(prevUv * vec2(textureSize(uVolHistoryAux, 0))),
                ivec2(0), textureSize(uVolHistoryAux, 0) - 1), 0).rg;
        if (shown.r >= 0.0 && volSameReach(shown.g, prevReach)) fragAux.x = shown.r;
    }
}
