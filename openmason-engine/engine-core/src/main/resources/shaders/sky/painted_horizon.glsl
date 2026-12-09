// Guarded: the sky shader and the fog (which fades the world into that sky) both include it.
#ifndef PAINTED_HORIZON_GLSL
#define PAINTED_HORIZON_GLSL
// The shapes of the hand-painted evening sky along the horizon: the one copy sky.frag draws the
// sky with and /shaders/atmosphere/fog.glsl fades distant land into. The engine's native fog model
// mirrors them (cenda src/atmosphere/atmosphere_internal.hpp; ctest `atmosphere` reads this file).

// Soft edge of the sunset gold, in units of the distance round the sky from the sun.
const float SUNSET_SOFTNESS = 0.3;
// Scale heights (sine of elevation) of the gold opposite the sun and toward it.
const float SUNSET_H_AWAY = 0.06;
const float SUNSET_H_SUN = 0.35;
// The gold's hue at the horizon and at its scale height.
const vec3 SUNSET_GOLD_LOW = vec3(1.0, 0.42, 0.18);
const vec3 SUNSET_GOLD_HIGH = vec3(1.0, 0.80, 0.48);

#endif // PAINTED_HORIZON_GLSL
