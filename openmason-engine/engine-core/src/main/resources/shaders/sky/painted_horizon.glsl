// Guarded: the sky shader and the fog (which fades the world into that sky) both include it.
#ifndef PAINTED_HORIZON_GLSL
#define PAINTED_HORIZON_GLSL
// The shapes of the hand-painted evening sky: the one copy sky.frag draws the sky with and
// /shaders/atmosphere/fog.glsl fades distant land into. The engine's native sky and fog models
// mirror them (cenda src/atmosphere/atmosphere_internal.hpp; ctest `atmosphere` reads this file).

// Soft edge of the sunset gold, in units of the distance round the sky from the sun.
const float SUNSET_SOFTNESS = 0.3;
// Scale heights (sine of elevation) of the gold opposite the sun and toward it.
const float SUNSET_H_AWAY = 0.06;
const float SUNSET_H_SUN = 0.35;
// The gold's hue at the horizon and at its scale height.
const vec3 SUNSET_GOLD_LOW = vec3(1.0, 0.42, 0.18);
const vec3 SUNSET_GOLD_HIGH = vec3(1.0, 0.80, 0.48);
// The aureole: the glow the haze scatters round the sun. Its tint over sunlight's hue, its strength,
// and its width (1 - cos of the angle from the sun) with a clear day's aerosol: haze scatters
// forward in a lobe that widens with how much of it there is, so it scales with the aerosol.
const vec3 AUREOLE_TINT = vec3(1.0, 0.8, 0.5);
const float AUREOLE_STRENGTH = 0.4;
const float AUREOLE_WIDTH = 0.25;
// How far (sun y) below the sea's edge the sun takes to fade out once it reaches it.
const float SUN_SINK = 0.12;

#endif // PAINTED_HORIZON_GLSL
