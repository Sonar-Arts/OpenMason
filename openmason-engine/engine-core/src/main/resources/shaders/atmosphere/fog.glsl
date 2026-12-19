// Guarded: a host's GLSL spliced into an engine stage may include this file a second time.
#ifndef MASON_FOG_GLSL
#define MASON_FOG_GLSL
// The engine's fog model (OpenMason #125; native side matm_fog_*, mason/atmosphere.h): everything
// that lies between the eye and a surface, in closed form.
//
//   - HEIGHT FOG in up to two layers, each densest at its base height and thinning exponentially
//     above and below it. The light it scatters toward the eye is the sky's own: the horizon's
//     colour in the direction looked along (masonFogHorizon), so haze and sky meet at the skyline
//     with no seam, the evening's gold fills the air on the sun's side and the Earth's shadow
//     the far side.
//   - a MEDIUM of even density round the eye (rain, snow, dust; the host's weather sets it),
//     at most mfMediumDepth deep, which is also what veils the sky (masonFogSky).
//   - the FAR DISSOLVE of the world into the sky behind it, between two distances.
//
// One call fogs a surface, in any fragment stage:
//
//     color = masonApplyFog(color, fragPos - eye);      // render space, the scene's working colour
//
// The frame's values are ONE std140 uniform block, written once a frame by the native side and
// shared by every program that includes this file: no fog uniforms are set per program. A
// program's block binding is 0 until told otherwise, which is where the buffer lives by default
// (matm_fog_attach moves it).
//
// Colours are mixed as the screen shows them (through the tone curve and back), as the sky is
// painted, unless the host asks for the scene's working space (inside water, say).
//
// A host with a fog of its own (a ground mist from a map) defines MASON_FOG_HOST_LAYER before
// including this file and supplies, anywhere after it:
//     bool masonFogHostActive();                         // false: nothing to add this frame
//     vec3 masonFogHostLayer(vec3 color, vec3 toPoint);  // `color` in the mixing space
// It is laid over the engine's fog, nearest the eye.

#include "/shaders/postfx/tone_curve.glsl"
#include "/shaders/sky/painted_horizon.glsl"

layout(std140) uniform MasonFog {
    vec4 mfEye;         // xyz the eye (render space), w blocks before the layers begin
    vec4 mfDistance;    // x start, y end (<= start: no dissolve), z 1 = spherical, w exposure
    vec4 mfColor;       // rgb the clear horizon colour, a 1 = mix on screen, 0 = in scene space
    vec4 mfLayerA;      // x density, y the eye's height above the layer's base, z falloff above, w below
    vec4 mfLayerB;
    vec4 mfLayerLimit;  // x, y the layers' least transmittance, z 1 = a layer is on, w 1 = a layer or the medium is on
    vec4 mfHazeTint;    // rgb over the sky light the layers scatter
    vec4 mfSun;         // xyz toward the sun, w how far round from it the evening gold reaches
    vec4 mfSunFlat;     // xy the sun's compass direction, z twilight band, w the Earth's shadow's edge height
    vec4 mfSunsetGold;  // rgb gold x strength, a strength
    vec4 mfEarthShadow; // rgb, a the aureole's width
    vec4 mfAureole;     // rgb the sky's glow round the sun
    vec4 mfMedium;      // rgb the medium's light, a its density
    vec4 mfSkyVeil;     // rgb the medium's light over the sky (premultiplied), a its transmittance
    vec4 mfMediumDepth; // x the deepest the medium reaches, y the final pass's tone curve (TONE_MAPPER_*)
    vec4 mfReserved;
};

#ifdef MASON_FOG_HOST_LAYER
bool masonFogHostActive();
vec3 masonFogHostLayer(vec3 color, vec3 toPoint);
#endif

// The eye, render space.
vec3 masonFogEye() {
    return mfEye.xyz;
}

// The final pass's exposure the on-screen mix converts for.
float masonFogExposure() {
    return mfDistance.w;
}

// The gold's scale height toward unit compass direction `flatDir`.
float masonSunsetHeight(vec2 flatDir) {
    return mix(SUNSET_H_AWAY, SUNSET_H_SUN, 0.5 + 0.5 * dot(flatDir, mfSunFlat.xy));
}

// How golden the sky is in unit direction `dir`, 0..1 x the gold's strength: round the sky the
// gold reaches mfSun.w from the sun, and up the sky it falls off as exp(-y / H).
float masonSunsetWeight(vec3 dir) {
    if (mfSunsetGold.a <= 0.0) return 0.0;
    vec2 flatDir = dir.xz / max(length(dir.xz), 1e-4);
    float fromSun = 0.5 - 0.5 * dot(dir.xz, mfSunFlat.xy);
    float around = 1.0 - smoothstep(mfSun.w - SUNSET_SOFTNESS, mfSun.w + SUNSET_SOFTNESS, fromSun);
    return mfSunsetGold.a * around * exp(-max(dir.y, 0.0) / masonSunsetHeight(flatDir));
}

// The sky's colour at the horizon behind a point at eye + toPoint: `clear` (the horizon away from
// any sunset) with the evening gold toward the sun, the Earth's shadow opposite it once the sun
// is down, and the sun's aureole, each as sky.frag draws it.
vec3 masonFogHorizonFrom(vec3 clear, vec3 toPoint) {
    vec3 dir = toPoint / max(length(toPoint), 1e-4);
    vec2 flatDir = toPoint.xz / max(length(toPoint.xz), 1e-4);
    vec3 fog = clear;
    float strength = mfSunsetGold.a;
    if (strength > 0.0) {
        // Round the sky the gold reaches mfSun.w from the sun; up the sky it falls off as
        // exp(-y / H), so the zenith stays blue.
        float fromSun = 0.5 - 0.5 * dot(dir.xz, mfSunFlat.xy);
        float around = 1.0 - smoothstep(mfSun.w - SUNSET_SOFTNESS, mfSun.w + SUNSET_SOFTNESS, fromSun);
        float h = masonSunsetHeight(flatDir);
        float up = max(dir.y, 0.0);
        float weight = strength * around * exp(-up / h);
        if (weight > 0.0) {
            // Deep orange on the horizon (and over the land below it), paling with height; the
            // host's gold carries its weather's tint over the whole grade.
            vec3 tint = mfSunsetGold.rgb / max(strength * SUNSET_GOLD_LOW, vec3(1e-4));
            fog = mix(fog, mix(SUNSET_GOLD_LOW, SUNSET_GOLD_HIGH, clamp(up / h, 0.0, 1.0)) * tint, weight);
        }
    }
    if (mfSunFlat.z > 0.0) {
        // Distant land lies on the horizon, under the shadow's edge wherever it has risen.
        float opposite = max(-dot(flatDir, mfSunFlat.xy), 0.0);
        float inShadow = smoothstep(-0.06, 0.06, mfSunFlat.w * opposite) * smoothstep(0.0, 0.3, opposite);
        fog = mix(fog, mfEarthShadow.rgb, inShadow * mfSunFlat.z * 0.85);
    }
    // The glow round the sun, along the level ray to the point.
    float sunDot = dot(flatDir, mfSun.xz);
    return fog + mfAureole.rgb * exp(-pow(max(1.0 - sunDot, 0.0) / mfEarthShadow.a, 1.5));
}

vec3 masonFogHorizon(vec3 toPoint) {
    return masonFogHorizonFrom(mfColor.rgb, toPoint);
}

// The medium between the eye and a point `dist` away: rgb = the light it adds (premultiplied),
// a = how much of what is behind arrives.
vec4 masonFogMedium(float dist) {
    if (mfMedium.a <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);
    float t = exp(-mfMedium.a * min(dist, mfMediumDepth.x));
    return vec4(mfMedium.rgb * (1.0 - t), t);
}

// The medium over the sky: every sky ray crosses its whole depth. Blend (ONE, SRC_ALPHA).
vec4 masonFogSky() {
    return mfSkyVeil;
}

// How far the far dissolve has taken a point at eye + toPoint, 0..1.
float masonFogFar(vec3 toPoint) {
    if (mfDistance.y <= mfDistance.x) return 0.0;
    float d = mfDistance.z > 0.5 ? length(toPoint) : length(toPoint.xz);
    return smoothstep(mfDistance.x, mfDistance.y, d);
}

// The antiderivative of a layer's density profile over the height y above its base (density 1
// there): exp(-kAbove y) above it, exp(kBelow y) below.
float masonFogProfile(float y, vec2 k) {
    return y >= 0.0 ? (1.0 - exp(-k.x * y)) / k.x : (exp(k.y * y) - 1.0) / k.y;
}

// Optical depth of one layer along a ray that starts y0 above the eye, climbs dy and is len long:
// the exact integral of the profile along it (a level ray takes the density at its height).
float masonFogLayerDepth(vec4 layer, float y0, float dy, float len) {
    if (layer.x <= 0.0) return 0.0;
    float ya = layer.y + y0;
    float yb = ya + dy;
    float mid = 0.5 * (ya + yb);
    float mean = abs(dy) > 0.01
            ? (masonFogProfile(yb, layer.zw) - masonFogProfile(ya, layer.zw)) / dy
            : exp(mid >= 0.0 ? -layer.z * mid : layer.w * mid);
    return layer.x * len * mean;
}

// How much of a surface at eye + toPoint (`dist` away) shows through the height layers.
float masonFogLayers(vec3 toPoint, float dist) {
    float start = mfEye.w;
    if (mfLayerLimit.z < 0.5 || dist <= start) return 1.0;
    float skip = start / dist;
    float y0 = toPoint.y * skip;
    float dy = toPoint.y - y0;
    float len = dist - start;
    return max(exp(-masonFogLayerDepth(mfLayerA, y0, dy, len)), mfLayerLimit.x)
            * max(exp(-masonFogLayerDepth(mfLayerB, y0, dy, len)), mfLayerLimit.y);
}

// False when nothing of the fog reaches a surface at eye + toPoint: the caller's colour stands,
// and the tone curve's round trip is not paid for.
bool masonFogTouches(vec3 toPoint) {
#ifdef MASON_FOG_HOST_LAYER
    if (masonFogHostActive()) return true;
#endif
    float d2 = dot(toPoint, toPoint);
    if (mfMedium.a > 0.0) return true;
    if (mfLayerLimit.z > 0.5 && d2 > mfEye.w * mfEye.w) return true;
    if (mfDistance.y <= mfDistance.x) return false;
    float far2 = mfDistance.z > 0.5 ? d2 : dot(toPoint.xz, toPoint.xz);
    return far2 > mfDistance.x * mfDistance.x;
}

// The engine's fog over `color`, a colour ALREADY in the mixing space (masonFogToMix).
vec3 masonFogMix(vec3 color, vec3 toPoint) {
    float dist = length(toPoint);
    float far = masonFogFar(toPoint);
    float tLayers = masonFogLayers(toPoint, dist);
    float tMedium = mfMedium.a > 0.0 ? exp(-mfMedium.a * min(dist, mfMediumDepth.x)) : 1.0;
    float aLayers = 1.0 - tLayers;
    float aMedium = 1.0 - tMedium;
    if (far <= 0.0 && aLayers + aMedium <= 0.0) return color;
    vec3 horizon = masonFogHorizon(toPoint);
    if (aLayers + aMedium > 0.0) {
        // Two media along one ray: their light in proportion to what each hides.
        vec3 air = (mfMedium.rgb * aMedium + horizon * mfHazeTint.rgb * aLayers) / (aLayers + aMedium);
        float t = tLayers * tMedium;
        color = color * t + air * (1.0 - t);
    }
    if (far > 0.0) {
        // Into the sky behind it, veiled as the sky beside it is.
        color = mix(color, horizon * mfSkyVeil.a + mfSkyVeil.rgb, far);
    }
    return color;
}

// The scene's working colour to the space the fog mixes in, and back.
int masonFogToneMapper() {
    return int(mfMediumDepth.y + 0.5);
}

vec3 masonFogToMix(vec3 scene) {
    return mfColor.a > 0.5 ? sceneToDisplay(scene, mfDistance.w, masonFogToneMapper()) : scene;
}

vec3 masonFogFromMix(vec3 mixed) {
    return mfColor.a > 0.5 ? displayToScene(mixed, mfDistance.w, masonFogToneMapper()) : mixed;
}

// A colour painted as the screen should show it (the sky's palette) as a scene colour.
vec3 masonFogPaintToScene(vec3 display) {
    return displayToScene(display, mfDistance.w, masonFogToneMapper());
}

// Fogs the scene colour of a surface at eye + toPoint (render space).
vec3 masonApplyFog(vec3 scene, vec3 toPoint) {
    if (!masonFogTouches(toPoint)) return scene;
    vec3 color = masonFogMix(masonFogToMix(scene), toPoint);
#ifdef MASON_FOG_HOST_LAYER
    color = masonFogHostLayer(color, toPoint);
#endif
    return masonFogFromMix(color);
}

#endif // MASON_FOG_GLSL
