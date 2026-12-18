// Guarded: a host's GLSL spliced into an engine stage may include this file a second time.
#ifndef TONE_CURVE_GLSL
#define TONE_CURVE_GLSL
// The final pass's tone curve (tonemap.frag) and its inverse, shared so that colours
// authored as what the screen should show (the sky's palette, the fog that fades into it)
// can be written as the scene values the tone map turns back into exactly those colours.
//
// The scene buffer holds the scene shaders' working colour: display-referred, gamma
// TONE_WORKING_GAMMA, unclamped. The final pass decodes it to linear light, multiplies by
// the exposure and applies Krzysztof Narkowicz's fit of ACES ("ACES Filmic Tone Mapping
// Curve", 2016), per channel, then encodes it again.

const float TONE_WORKING_GAMMA = 2.2;
// The brightest display value converted exactly: the curve only approaches 1, so a
// display white would need an unbounded scene value.
const float TONE_MAX_DISPLAY = 0.995;

// The fitted ACES curve, per channel, in linear light.
vec3 acesFitted(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// Its inverse on [0, 1): the root of (2.51 - 2.43y)x^2 + (0.03 - 0.59y)x - 0.14y = 0.
vec3 acesFittedInverse(vec3 y) {
    vec3 a = 2.51 - 2.43 * y;
    vec3 b = 0.03 - 0.59 * y;
    vec3 c = -0.14 * y;
    return (-b + sqrt(b * b - 4.0 * a * c)) / (2.0 * a);
}

// What the final pass shows for scene colour `scene` (working gamma) at `exposure`,
// before its night grade and dither: [0, 1].
vec3 sceneToDisplay(vec3 scene, float exposure) {
    vec3 linear = pow(max(scene, vec3(0.0)), vec3(TONE_WORKING_GAMMA));
    return pow(acesFitted(linear * exposure), vec3(1.0 / TONE_WORKING_GAMMA));
}

// The scene colour (working gamma) the final pass shows as `display` at `exposure`,
// before its night grade: the inverse of sceneToDisplay, exact up to TONE_MAX_DISPLAY.
vec3 displayToScene(vec3 display, float exposure) {
    vec3 linear = pow(clamp(display, 0.0, TONE_MAX_DISPLAY), vec3(TONE_WORKING_GAMMA));
    return pow(acesFittedInverse(linear) / exposure, vec3(1.0 / TONE_WORKING_GAMMA));
}

// ---- Selectable curves (OpenMason #127) ----------------------------------------------------
// The post stack (cx_post) can draw through AgX instead of ACES. The 2-argument functions above
// stay ACES: a host that selects AgX and converts colours authored for the screen passes the
// curve to the 3-argument forms below (TONE_MAPPER_*, cx_post_settings.tonemapper).

const int TONE_MAPPER_ACES = 0;
const int TONE_MAPPER_AGX = 1;

// Troy Sobotka's AgX for Rec.709, as Benjamin Wrensch's real-time fit has it: the inset matrix
// (into AgX's working primaries), a log2 encoding between AGX_MIN_EV and AGX_MAX_EV stops round
// mid grey, a 6th-order contrast curve, and the inset's inverse back out. Its output is
// display-encoded (gamma 2.2); agxDisplayLinear returns it as the display's linear light, as
// acesFitted does.
const mat3 AGX_INSET = mat3(
    0.842479062253094, 0.0423282422610123, 0.0423756549057051,
    0.0784335999999992, 0.878468636469772, 0.0784336,
    0.0792237451477643, 0.0791661274605434, 0.879142973793104);
const mat3 AGX_OUTSET = mat3(
    1.19687900512017, -0.0528968517574562, -0.0529716355144438,
    -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
    -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
const float AGX_MIN_EV = -12.47393;
const float AGX_MAX_EV = 4.026069;

// The contrast curve on [0, 1]; increasing there, so it has an inverse.
vec3 agxContrast(vec3 x) {
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x
            - 0.00232;
}

vec3 agxContrastSlope(vec3 x) {
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return 93.0 * x4 * x - 200.7 * x4 + 127.84 * x2 * x - 20.604 * x2 + 0.8596 * x + 0.1191;
}

// Its inverse: bisection to a bracket, then Newton steps inside it.
vec3 agxContrastInverse(vec3 y) {
    vec3 lo = vec3(0.0);
    vec3 hi = vec3(1.0);
    for (int i = 0; i < 8; i++) {
        vec3 mid = 0.5 * (lo + hi);
        bvec3 below = lessThan(agxContrast(mid), y);
        lo = mix(lo, mid, vec3(below));
        hi = mix(mid, hi, vec3(below));
    }
    vec3 x = 0.5 * (lo + hi);
    for (int i = 0; i < 3; i++) {
        x = clamp(x - (agxContrast(x) - y) / max(agxContrastSlope(x), vec3(1e-4)), lo, hi);
    }
    return x;
}

// Linear scene light (exposed) to the display's linear light, [0, 1].
vec3 agxDisplayLinear(vec3 x) {
    vec3 v = AGX_INSET * max(x, vec3(0.0));
    v = clamp(log2(max(v, vec3(1e-10))), AGX_MIN_EV, AGX_MAX_EV);
    v = (v - AGX_MIN_EV) / (AGX_MAX_EV - AGX_MIN_EV);
    v = AGX_OUTSET * agxContrast(v);
    return pow(clamp(v, 0.0, 1.0), vec3(TONE_WORKING_GAMMA));
}

// Its inverse on what it can show (the log window is clamped, so light outside it comes back
// at the window's edge).
vec3 agxDisplayLinearInverse(vec3 y) {
    vec3 v = AGX_INSET * pow(clamp(y, 0.0, TONE_MAX_DISPLAY), vec3(1.0 / TONE_WORKING_GAMMA));
    v = agxContrastInverse(clamp(v, agxContrast(vec3(0.0)), agxContrast(vec3(1.0))));
    v = exp2(v * (AGX_MAX_EV - AGX_MIN_EV) + AGX_MIN_EV);
    return max(AGX_OUTSET * v, vec3(0.0));
}

// The curve `mapper` names, linear light to the display's linear light.
vec3 toneCurve(vec3 x, int mapper) {
    return mapper == TONE_MAPPER_AGX ? agxDisplayLinear(x) : acesFitted(x);
}

vec3 toneCurveInverse(vec3 y, int mapper) {
    return mapper == TONE_MAPPER_AGX ? agxDisplayLinearInverse(y) : acesFittedInverse(y);
}

vec3 sceneToDisplay(vec3 scene, float exposure, int mapper) {
    vec3 linear = pow(max(scene, vec3(0.0)), vec3(TONE_WORKING_GAMMA));
    return pow(toneCurve(linear * exposure, mapper), vec3(1.0 / TONE_WORKING_GAMMA));
}

vec3 displayToScene(vec3 display, float exposure, int mapper) {
    vec3 linear = pow(clamp(display, 0.0, TONE_MAX_DISPLAY), vec3(TONE_WORKING_GAMMA));
    return pow(toneCurveInverse(linear, mapper) / exposure, vec3(1.0 / TONE_WORKING_GAMMA));
}

#endif // TONE_CURVE_GLSL
