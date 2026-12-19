#version 330 core

// TAA resolve (cx_post, CX_AA_TAA). The host draws each frame with its projection jittered by a
// sub-pixel offset (cx_post_jitter: Halton 2, 3); this pass blends the new frame into the history
// of the frames before it, so every pixel converges on the average over the sub-pixel positions:
// supersampled edges, thin geometry and cutout foliage.
//
// Per pixel, in the scene's working space (display-referred gamma 2.2, unclamped HDR):
//  - the current colour at the pixel's unjittered centre (the jittered frame read bilinearly at
//    the jitter's offset);
//  - its 3x3 neighbourhood's mean and spread in YCoCg (variance clipping, Salvi 2016);
//  - the history at where the pixel was last frame: the nearest depth of the 3x3 (so edges move
//    with the nearer surface), unjittered, through the host's reprojection matrix; read with a
//    Catmull-Rom filter (quality >= 1) or bilinearly;
//  - the history clipped toward the neighbourhood's box (Playdead's clip, INSIDE 2016), which is
//    what keeps a moving object, a disocclusion or a lighting change from ghosting;
//  - the two blended by `feedback` with Karis' luma weights, so a bright sample cannot flicker.
// Nearer than `nearDistance` (a first-person layer drawn over the world: it moves with the camera)
// a pixel is screen-locked: its history is read where it was on screen, and it takes no part in
// the world pixels' nearest-depth search. No history (first frame, a reset, off screen): the
// current colour.

in vec2 vUv;

out vec4 fragColor;

uniform sampler2D sceneColor;   // unit 0: this frame, jittered
uniform sampler2D history;      // unit 1: the last resolve (same size)
uniform sampler2D sceneDepth;   // unit 2: this frame's depth
uniform vec2 texel;             // 1 / the size
uniform vec2 jitterNdc;         // this frame's jitter (what translated the projection)
uniform mat4 reprojection;      // unjittered NDC now -> clip space last frame
uniform float feedback;         // history share of a still pixel
uniform int historyValid;       // 0: no history this frame
uniform int catmullRom;         // 1: sharper history filter
uniform vec2 depthParams;       // (P[10], P[14]) of the unjittered projection
uniform float nearDistance;     // view distance below which a pixel is screen-locked (0: none)

vec3 toYCoCg(vec3 c) {
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25)));
}

vec3 fromYCoCg(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float viewDistance(float depth) {
    return depthParams.y / (depth * 2.0 - 1.0 + depthParams.x);
}

bool screenLocked(float depth) {
    return nearDistance > 0.0 && depth < 1.0 && viewDistance(depth) < nearDistance;
}

float luma(vec3 c) {
    return dot(max(c, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

// Bicubic Catmull-Rom from 5 bilinear taps (the 9-tap form without its corners), renormalised.
vec3 historyCatmullRom(vec2 uv) {
    vec2 size = 1.0 / texel;
    vec2 samplePos = uv * size;
    vec2 tex1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - tex1;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 tex12 = (tex1 + w2 / w12) * texel;
    vec2 tex0 = (tex1 - 1.0) * texel;
    vec2 tex3 = (tex1 + 2.0) * texel;
    vec3 sum = textureLod(history, vec2(tex12.x, tex0.y), 0.0).rgb * (w12.x * w0.y)
             + textureLod(history, vec2(tex0.x, tex12.y), 0.0).rgb * (w0.x * w12.y)
             + textureLod(history, tex12, 0.0).rgb * (w12.x * w12.y)
             + textureLod(history, vec2(tex3.x, tex12.y), 0.0).rgb * (w3.x * w12.y)
             + textureLod(history, vec2(tex12.x, tex3.y), 0.0).rgb * (w12.x * w3.y);
    float weight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / weight, vec3(0.0));
}

vec3 clipToBox(vec3 boxMin, vec3 boxMax, vec3 q) {
    vec3 centre = 0.5 * (boxMax + boxMin);
    vec3 extent = 0.5 * (boxMax - boxMin) + 1e-5;
    vec3 v = q - centre;
    vec3 unit = abs(v / extent);
    float m = max(unit.x, max(unit.y, unit.z));
    return m > 1.0 ? centre + v / m : q;
}

void main() {
    ivec2 size = textureSize(sceneColor, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 jitterUv = 0.5 * jitterNdc;

    vec3 m1 = vec3(0.0);
    vec3 m2 = vec3(0.0);
    float nearest = 1.0;
    ivec2 nearestPixel = pixel;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            ivec2 at = clamp(pixel + ivec2(dx, dy), ivec2(0), size - 1);
            vec3 c = toYCoCg(max(texelFetch(sceneColor, at, 0).rgb, vec3(0.0)));
            m1 += c;
            m2 += c * c;
            float d = texelFetch(sceneDepth, at, 0).r;
            if (d < nearest && !screenLocked(d)) {
                nearest = d;
                nearestPixel = at;
            }
        }
    }
    vec3 current = max(textureLod(sceneColor, vUv + jitterUv, 0.0).rgb, vec3(0.0));

    bool useHistory = historyValid != 0;
    bool locked = screenLocked(texelFetch(sceneDepth, pixel, 0).r);
    vec2 historyUv = vUv;
    if (useHistory && !locked) {
        vec2 nearestUv = (vec2(nearestPixel) + 0.5) * texel - jitterUv;
        vec4 previous = reprojection * vec4(nearestUv * 2.0 - 1.0, nearest * 2.0 - 1.0, 1.0);
        if (previous.w <= 0.0) {
            useHistory = false;
        } else {
            historyUv = vUv + (previous.xy / previous.w * 0.5 + 0.5 - nearestUv);
            useHistory = all(greaterThanEqual(historyUv, vec2(0.0))) && all(lessThanEqual(historyUv, vec2(1.0)));
        }
    }

    vec3 result = current;
    if (useHistory) {
        vec3 previousColour = catmullRom != 0 ? historyCatmullRom(historyUv)
                                              : max(textureLod(history, historyUv, 0.0).rgb, vec3(0.0));
        vec3 mean = m1 / 9.0;
        vec3 sigma = sqrt(max(m2 / 9.0 - mean * mean, vec3(0.0)));
        const float spread = 1.25;
        vec3 clipped = fromYCoCg(clipToBox(mean - spread * sigma, mean + spread * sigma, toYCoCg(previousColour)));
        clipped = max(clipped, vec3(0.0));
        float wCurrent = (1.0 - feedback) / (1.0 + luma(current));
        float wHistory = feedback / (1.0 + luma(clipped));
        result = (current * wCurrent + clipped * wHistory) / max(wCurrent + wHistory, 1e-6);
    }
    if (any(isnan(result)) || any(isinf(result))) result = current;
    fragColor = vec4(result, 1.0);
}
