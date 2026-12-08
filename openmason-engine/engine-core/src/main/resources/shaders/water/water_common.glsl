// Shared by the water surface (water_surface.frag) and the underwater pass (underwater.frag):
// the working-space conversions, the lattice noise and the caustic network. The including stage
// declares `uniform float uPatternPeriod` and includes /shaders/postfx/tone_curve.glsl first.
#ifndef WATER_COMMON_GLSL
#define WATER_COMMON_GLSL

vec3 toLinear(vec3 working) {
    return pow(max(working, vec3(0.0)), vec3(TONE_WORKING_GAMMA));
}

vec3 toWorking(vec3 linear) {
    return pow(max(linear, vec3(0.0)), vec3(1.0 / TONE_WORKING_GAMMA));
}

// Dave Hoskins' sine-free hash: the same on every driver.
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Value noise with its analytic gradient: x = value in [0, 1], yz = d/dp.
vec3 noised(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = hash12(i);
    float b = hash12(i + vec2(1.0, 0.0));
    float c = hash12(i + vec2(0.0, 1.0));
    float d = hash12(i + vec2(1.0, 1.0));
    float k1 = b - a;
    float k2 = c - a;
    float k4 = a - b - c + d;
    return vec3(a + k1 * u.x + k2 * u.y + k4 * u.x * u.y, du * (vec2(k1, k2) + k4 * u.yx));
}

// A lattice frequency snapped so a whole number of cells fits the pattern period: the
// pattern then joins itself where uRenderOrigin wraps.
float snapped(float cellsPerBlock) {
    return max(round(cellsPerBlock * uPatternPeriod), 1.0) / uPatternPeriod;
}

// The network of light a rippled surface focuses on what lies under it: two drifting lattices
// of ridges, multiplied so only their crossings are bright. `p` in blocks (world-anchored),
// `scale` cells per block. 0..~2.
float caustics(vec2 p, float scale, float t) {
    float s = snapped(scale);
    vec3 a = noised(p * s + vec2(t * 0.11, t * 0.07));
    vec3 b = noised(p * s * 1.7 + a.yz * 0.35 - vec2(t * 0.09, t * 0.13));
    float ridgeA = 1.0 - abs(a.x * 2.0 - 1.0);
    float ridgeB = 1.0 - abs(b.x * 2.0 - 1.0);
    return pow(ridgeA * ridgeB, 3.0) * 2.2;
}

// Interleaved gradient noise (Jimenez 2014): a per-pixel offset that turns a march's steps
// into grain instead of bands.
float pixelNoise(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

#endif // WATER_COMMON_GLSL
