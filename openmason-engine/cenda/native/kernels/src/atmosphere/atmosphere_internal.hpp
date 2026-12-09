// Mason atmosphere (matm_*): what its translation units share. The contract is
// include/mason/atmosphere.h.
#pragma once

#include "mason/atmosphere.h"

#include <string>

namespace mason::atmosphere {

void set_error(const std::string& text);
void clear_error();

// Records `text` and returns MATM_ERR_ARG: `return bad("null settings");`.
int32_t bad(const std::string& text);

// MATM_OK when the settings are inside their ranges; else records why and returns MATM_ERR_ARG.
int32_t check_celestial(const matm_celestial_settings* settings);
int32_t check_fog_settings(const matm_fog_settings* settings);
int32_t check_fog_frame(const matm_fog_frame* frame);

// The shapes of the painted horizon the fog fades into: MIRRORS of the constants in the engine's
// /shaders/sky/painted_horizon.glsl (ctest `atmosphere` reads that file and checks them).
inline constexpr float kSunsetSoftness = 0.3f;
inline constexpr float kSunsetHeightAway = 0.06f;
inline constexpr float kSunsetHeightSun = 0.35f;
inline constexpr float kSunsetGoldLow[3] = {1.0f, 0.42f, 0.18f};
inline constexpr float kSunsetGoldHigh[3] = {1.0f, 0.80f, 0.48f};

// The MasonFog block's rows (vec4 each), as /shaders/atmosphere/fog.glsl declares them.
enum FogRow {
    kRowEye = 0,       // xyz the eye (render space), w the layers' start distance
    kRowDistance,      // x start, y end, z 1 = spherical, w exposure
    kRowColor,         // rgb the clear horizon colour, a 1 = mix on screen
    kRowLayerA,        // x density, y the eye's height above the layer's base, z falloff above, w below
    kRowLayerB,
    kRowLayerLimit,    // x, y the layers' least transmittance, z 1 = a layer is on, w 1 = a layer or the medium is on
    kRowHazeTint,      // rgb
    kRowSun,           // xyz toward the sun, w sunset coverage
    kRowSunFlat,       // xy the sun's compass direction, z twilight band, w Earth-shadow edge height
    kRowSunsetGold,    // rgb gold x strength, a strength
    kRowEarthShadow,   // rgb, a the aureole's width
    kRowAureole,       // rgb
    kRowMedium,        // rgb, a density
    kRowSkyVeil,       // rgb the medium's light over the sky (premultiplied), a its transmittance
    kRowMediumDepth,   // x depth
    kRowReserved,
    kRowCount
};

// Packs the block; the inputs must already have passed the checks.
void pack_fog_block(const matm_fog_settings& settings, const matm_fog_frame& frame, float out[MATM_FOG_BLOCK_FLOATS]);

}  // namespace mason::atmosphere
