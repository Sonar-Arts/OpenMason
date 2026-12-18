#version 330 core

// Bloom, one step down the chain (cx_post, OpenMason #127): Jimenez's 13-tap downsample
// ("Next Generation Post Processing in Call of Duty: Advanced Warfare", 2014), or a 4-tap box at
// low quality. The first step (prefilter) reads the HDR scene, decodes it to exposed linear
// light, takes the Karis average (fireflies stop flickering) and keeps only what rises above the
// soft-knee threshold; later steps read the level above.

in vec2 vUv;

out vec4 fragColor;

uniform sampler2D source;
uniform vec2 sourceTexel;   // 1 / the source's size
uniform int prefilter;      // 1: the source is the scene
uniform int wideFilter;     // 1: 13 taps, 0: 4
uniform float exposure;
uniform vec4 threshold;     // x threshold, y threshold - knee, z 2 knee, w 0.25 / knee
uniform float clampValue;   // brightest exposed value a pixel feeds in

#include "/shaders/postfx/tone_curve.glsl"

vec3 fetch(vec2 uv) {
    vec3 c = texture(source, uv).rgb;
    if (prefilter != 0) {
        c = min(pow(max(c, vec3(0.0)), vec3(TONE_WORKING_GAMMA)) * exposure, vec3(clampValue));
    }
    return c;
}

float luma(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

// Weighted mean of the 2x2 boxes `boxes` (centre `wCentre`, the rest `wSide`), Karis-weighted
// on the prefilter step.
vec3 combine(vec3 box[5]) {
    const float weights[5] = float[5](0.5, 0.125, 0.125, 0.125, 0.125);
    vec3 sum = vec3(0.0);
    float total = 0.0;
    for (int i = 0; i < 5; i++) {
        float w = weights[i];
        if (prefilter != 0) w /= 1.0 + luma(box[i]);
        sum += box[i] * w;
        total += w;
    }
    return sum / total;
}

vec3 downsample() {
    vec2 t = sourceTexel;
    if (wideFilter == 0) {
        vec3 a = fetch(vUv + t * vec2(-0.5, -0.5));
        vec3 b = fetch(vUv + t * vec2(0.5, -0.5));
        vec3 c = fetch(vUv + t * vec2(-0.5, 0.5));
        vec3 d = fetch(vUv + t * vec2(0.5, 0.5));
        if (prefilter == 0) return 0.25 * (a + b + c + d);
        float wa = 1.0 / (1.0 + luma(a)), wb = 1.0 / (1.0 + luma(b));
        float wc = 1.0 / (1.0 + luma(c)), wd = 1.0 / (1.0 + luma(d));
        return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
    }
    vec3 A = fetch(vUv + t * vec2(-2.0, -2.0));
    vec3 B = fetch(vUv + t * vec2(0.0, -2.0));
    vec3 C = fetch(vUv + t * vec2(2.0, -2.0));
    vec3 D = fetch(vUv + t * vec2(-1.0, -1.0));
    vec3 E = fetch(vUv + t * vec2(1.0, -1.0));
    vec3 F = fetch(vUv + t * vec2(-2.0, 0.0));
    vec3 G = fetch(vUv);
    vec3 H = fetch(vUv + t * vec2(2.0, 0.0));
    vec3 I = fetch(vUv + t * vec2(-1.0, 1.0));
    vec3 J = fetch(vUv + t * vec2(1.0, 1.0));
    vec3 K = fetch(vUv + t * vec2(-2.0, 2.0));
    vec3 L = fetch(vUv + t * vec2(0.0, 2.0));
    vec3 M = fetch(vUv + t * vec2(2.0, 2.0));
    vec3 boxes[5];
    boxes[0] = (D + E + I + J) * 0.25;
    boxes[1] = (A + B + F + G) * 0.25;
    boxes[2] = (B + C + G + H) * 0.25;
    boxes[3] = (F + G + K + L) * 0.25;
    boxes[4] = (G + H + L + M) * 0.25;
    return combine(boxes);
}

void main() {
    vec3 c = downsample();
    if (prefilter != 0) {
        // Soft knee: a quadratic ease from threshold - knee into the linear part above it.
        float brightness = max(c.r, max(c.g, c.b));
        float soft = clamp(brightness - threshold.y, 0.0, threshold.z);
        soft = threshold.w * soft * soft;
        c *= max(soft, brightness - threshold.x) / max(brightness, 1e-4);
    }
    fragColor = vec4(c, 1.0);
}
