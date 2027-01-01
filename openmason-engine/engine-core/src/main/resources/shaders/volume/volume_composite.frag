#version 330 core

// Lays the volumetrics pass's reduced-resolution buffer over the scene. Blend (ONE, SRC_ALPHA):
// scene * transmittance + premultiplied light.
//
// The upsample is depth-aware. A full-resolution pixel whose scene surface is nearer than the
// first medium gets none at all; any other takes a tent of its 3x3 buffer texels, each weighted
// by how close what it sees is to what this pixel does (volSeen). A plain filter spread medium-free
// texels off a silhouette onto the sky beside it, which drew a clear rim around every edge.

uniform vec4 uVolLightSlab;         // bottom, top (render space), 1 / (top - bottom), curve
const float VOL_NO_ENTRY = 1e6;
// @volume-entry

#include "/shaders/volume/volume_reach.glsl"

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uVolBuffer;
uniform sampler2D uVolSceneDepth;   // full resolution
uniform mat4 uVolInvViewProjRel;    // to render space, from the eye
uniform vec3 uVolCamPos;            // render space
uniform int uVolDivisor;
uniform vec2 uVolComposite;         // relative distance difference at which a texel's weight falls
                                    // to 1/e; dither strength (1 = one 8-bit step, 0 = none)

// From the eye to the point seen at uv and depth. Never through its place in the world: high up or far out, that rounds off
// more than a pixel's height of the ray, and the medium showed level lines.
vec3 volRayTo(vec2 uv, float depth) {
    vec4 p = uVolInvViewProjRel * vec4(vec3(uv, depth) * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

// How far the ray at uv sees with the scene at `depth` (volSeen).
float volSeenAt(vec2 uv, float depth) {
    vec3 ray = volRayTo(uv, depth);
    float d = length(ray);
    return volSeen(depth >= 1.0 ? VOL_SKY_DISTANCE : d, length(ray.xz) / d);
}

// The depth volume_march.frag stopped buffer texel `px` at.
float volMarchedDepth(ivec2 px) {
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

// Dave Hoskins' sine-free hash: uniform on [0, 1), no visible pattern.
float volHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main() {
    vec2 fullSize = vec2(textureSize(uVolSceneDepth, 0));
    float depth = texelFetch(uVolSceneDepth, ivec2(vUv * fullSize), 0).r;
    float d = volSeenAt(vUv, depth);
    vec3 rd = normalize(volRayTo(vUv, 1.0));
    // In front of every medium: the scene shows unchanged.
    if (depth < 1.0 && volHides(length(volRayTo(vUv, depth)), length(rd.xz), volEntry(uVolCamPos.y, rd.y))) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    ivec2 bufferSize = textureSize(uVolBuffer, 0);
    vec2 pos = vUv * vec2(bufferSize);
    ivec2 centre = ivec2(pos);
    vec4 sum = vec4(0.0);
    float weight = 0.0;
    vec4 nearest = vec4(0.0, 0.0, 0.0, 1.0);
    float nearestDiff = 1e30;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            ivec2 px = clamp(centre + ivec2(x, y), ivec2(0), bufferSize - 1);
            vec2 texelUv = (vec2(px) + 0.5) / vec2(bufferSize);
            vec2 off = abs(vec2(px) + 0.5 - pos);
            float tent = max(0.0, 1.25 - off.x) * max(0.0, 1.25 - off.y);
            float diff = abs(volSeenAt(texelUv, volMarchedDepth(px)) - d) / max(d, 1.0);
            vec4 c = texelFetch(uVolBuffer, px, 0);
            float w = tent * exp(-diff / uVolComposite.x);
            sum += c * w;
            weight += w;
            if (diff < nearestDiff) { nearestDiff = diff; nearest = c; }
        }
    }
    // No texel marched to this pixel's depth (a sliver thinner than a buffer texel): the
    // closest match is still better than none.
    fragColor = weight > 1e-4 ? sum / weight : nearest;
    // A dark gradient over a dithered sky bands in 8 bits: triangular noise on the medium's share.
    float tpdf = (volHash(gl_FragCoord.xy) + volHash(gl_FragCoord.xy + vec2(57.31, 113.97)) - 1.0) / 255.0;
    fragColor.rgb += uVolComposite.y * tpdf * (1.0 - fragColor.a);
}
