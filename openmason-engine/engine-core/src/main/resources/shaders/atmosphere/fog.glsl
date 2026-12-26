// Guarded: a host's GLSL spliced into an engine stage may include this file a second time.
#ifndef MASON_FOG_GLSL
#define MASON_FOG_GLSL
// The engine's fog model (OpenMason #125; native side matm_fog_*, mason/atmosphere.h): everything
// that lies between the eye and a surface.
//
//   - HEIGHT FOG in up to two layers, each densest at its base height and thinning exponentially
//     above and below it. The light it scatters toward the eye is the sky's own: the horizon's
//     colour in the direction looked along (masonFogHorizon), so haze and sky meet at the skyline
//     with no seam, the evening's gold fills the air on the sun's side and the Earth's shadow
//     the far side.
//   - a MEDIUM of even density round the eye (rain, snow, dust; the host's weather sets it),
//     at most mfMediumDepth deep, which is also what veils the sky (masonFogSky).
//   - the FAR DISSOLVE of the world into the sky behind it, between two distances.
//   - GROUND FOG lying where the host's map says (#187), nearest the eye (masonFogGround).
//
// One call fogs a surface, in any fragment stage:
//
//     color = masonApplyFog(color, fragPos - eye);      // render space, the scene's working colour
//
// The frame's values are ONE std140 uniform block, written once a frame by the native side and
// shared by every program that includes this file: no fog uniforms are set per program. A
// program's block binding is 0 until told otherwise, which is where the buffer lives by default
// (matm_fog_attach moves it). A program that fogs surfaces MUST be attached: that also gives the
// ground fog's map its texture unit.
//
// Colours are mixed as the screen shows them (through the tone curve and back), as the sky is
// painted, unless the host asks for the scene's working space (inside water, say). The ground fog
// is always mixed in that space.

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
    vec4 mfGround;      // rgb the ground fog's light, a its extinction (0 = none this frame)
    vec4 mfGroundLow;   // xyz the box it can be in, from the eye: low corner, w the depth it thins out over
    vec4 mfGroundHigh;  // xyz high corner, w the depth it fades over below the ground
    vec4 mfGroundMap;   // xy the eye on the map, z the same per block, w the eye above the map's base
    vec4 mfGroundEye;   // x how thick it is at the eye, y the least blocks of it seen from its thick,
                        // z the distance it is gone at, w cells per block
};

uniform sampler2D masonFogMap; // r coverage, g the ground above the map's base; repeating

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

// The medium over the sky: every sky ray crosses its whole depth. Blend (ONE, SRC_ALPHA). The ground fog
// lies over it (masonFogGround).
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

// ---- Ground fog (native mirror: src/atmosphere/fog_ground.cpp) ----

const int GROUND_STEPS = 10;          // map samples along a ray at most, beside the one it starts with
const float GROUND_OPAQUE = 6.0;      // optical depth the march stops at: e^-6 lets 0.25 % through
const float GROUND_FULL_REACH = 0.75; // of the reach: from here on the layer thins out
// A surface less of which than this comes through is hidden: a stage may leave it unlit.
const float MASON_FOG_HIDDEN = 0.0025;

// How thick the fog is `above` blocks over the ground, 0..1.
float masonGroundProfile(float above) {
    float u = clamp(above / mfGroundLow.w, 0.0, 1.0);
    float v = clamp(1.0 + above / mfGroundHigh.w, 0.0, 1.0);
    return (1.0 - u * u * (3.0 - 2.0 * u)) * (v * v * (3.0 - 2.0 * v));
}

// Its integral over the height, 0 at the ground.
float masonGroundSum(float above) {
    float u = clamp(above / mfGroundLow.w, 0.0, 1.0);
    float v = clamp(1.0 + above / mfGroundHigh.w, 0.0, 1.0);
    return mfGroundLow.w * u * (1.0 - u * u * (1.0 - 0.5 * u)) + mfGroundHigh.w * (v * v * v * (1.0 - 0.5 * v) - 0.5);
}

// The coverage at eye + dir * t, and how far that point is over the ground.
vec2 masonGroundAt(vec3 dir, float t, float level) {
    vec2 cell = textureLod(masonFogMap, mfGroundMap.xy + dir.xz * (t * mfGroundMap.z), 0.0).rg;
    float reach = 1.0 - smoothstep(GROUND_FULL_REACH * mfGroundEye.z, mfGroundEye.z, t * level);
    return vec2(cell.r * reach, mfGroundMap.w + dir.y * t - cell.g);
}

// The ground fog between the eye and a point `dist` away along unit `dir`: rgb = the light it adds
// (premultiplied), a = how much of what is behind arrives. For the sky, any large distance.
//
// The ray is clipped to the box the fog can be in, then walked from map sample to map sample, a cell apart
// or, on a long ray, ever further from each other. Between two samples the ground is a slope, over which the
// profile's integral is exact, so a few samples do and there is nothing to dither away. Standing in the fog
// the eye also sees some blocks of it in every direction: the layer alone is a few blocks deep straight up,
// and the sky overhead stayed clear from inside it. The ray takes whichever is deeper, not both.
vec4 masonFogGround(vec3 dir, float dist) {
    if (mfGround.a <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);
    float depth = mfGroundEye.x * min(dist, mfGroundEye.y);
    // A zero component becomes a tiny one of its sign: an eye outside that slab misses, one inside spans it.
    vec3 inverse = 1.0 / ((vec3(greaterThanEqual(dir, vec3(0.0))) * 2.0 - 1.0) * max(abs(dir), vec3(1e-6)));
    vec3 a = mfGroundLow.xyz * inverse;
    vec3 b = mfGroundHigh.xyz * inverse;
    vec3 near = min(a, b);
    vec3 far = max(a, b);
    float level = length(dir.xz);
    float t0 = max(0.0, max(near.x, max(near.y, near.z)));
    float t1 = min(min(dist, mfGroundEye.z / max(level, 1e-6)), min(far.x, min(far.y, far.z)));
    if (t1 > t0) {
        float span = t1 - t0;
        int steps = clamp(int(ceil(span * level * mfGroundEye.w)), 1, GROUND_STEPS);
        vec2 last = masonGroundAt(dir, t0, level);
        float lastSum = masonGroundSum(last.y);
        float lastT = t0;
        float layer = 0.0;
        for (int i = 1; i <= steps; i++) {
            float u = float(i) / float(steps);
            float t = t0 + span * 0.5 * u * (1.0 + u);
            vec2 at = masonGroundAt(dir, t, level);
            float sum = masonGroundSum(at.y);
            float climb = at.y - last.y;
            float mean = abs(climb) > 0.05 ? (sum - lastSum) / climb : masonGroundProfile(0.5 * (at.y + last.y));
            layer += 0.5 * (at.x + last.x) * mean * (t - lastT);
            if (layer * mfGround.a > GROUND_OPAQUE) break;
            last = at;
            lastSum = sum;
            lastT = t;
        }
        depth = max(depth, layer);
    }
    float t = exp(-mfGround.a * depth);
    return vec4(mfGround.rgb * (1.0 - t), t);
}

// ... between the eye and eye + toPoint.
vec4 masonFogGroundTo(vec3 toPoint) {
    float dist = length(toPoint);
    return masonFogGround(toPoint / max(dist, 1e-4), dist);
}

// ---- All of it ----

// Everything but the ground fog over the scene colour of a surface at eye + toPoint (render space).
vec3 masonApplyAir(vec3 scene, vec3 toPoint) {
    return masonFogTouches(toPoint) ? masonFogFromMix(masonFogMix(masonFogToMix(scene), toPoint)) : scene;
}

// Fogs the scene colour of a surface at eye + toPoint, behind `ground` (masonFogGroundTo): for a stage that
// fogs two colours, or asks first whether the surface shows at all.
vec3 masonApplyFogBehind(vec4 ground, vec3 scene, vec3 toPoint) {
    if (ground.a < MASON_FOG_HIDDEN) return ground.rgb;
    return masonApplyAir(scene, toPoint) * ground.a + ground.rgb;
}

// Fogs the scene colour of a surface at eye + toPoint (render space).
vec3 masonApplyFog(vec3 scene, vec3 toPoint) {
    return masonApplyFogBehind(masonFogGroundTo(toPoint), scene, toPoint);
}

#endif // MASON_FOG_GLSL
