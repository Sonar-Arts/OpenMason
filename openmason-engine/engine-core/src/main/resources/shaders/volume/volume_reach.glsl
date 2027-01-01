// How far a view ray of the volumetrics pass sees. Shared by its march, temporal and composite stages: where they
// disagreed about a surface, the medium before it would show that surface's outline.
//
// A host's far land does not end in a hard edge, it dissolves into the sky behind it (cx_volume_frame.dissolve_start).
// Cut off by land that is no longer there to see, the medium behind it showed its blocky skyline. So a surface counts for
// as much as is left of it: behind it the ray goes on, and what it gathers there shows for the share that has dissolved.

uniform vec2 uVolFade;          // the medium thins out from x to y blocks over the ground
uniform vec2 uVolDissolve;      // the scene dissolves into the sky from x to y blocks over the ground; y <= x: never

// Distance standing in for "no surface" (sky), so differences stay finite; a half float holds it.
const float VOL_SKY_DISTANCE = 6e4;

// The share of a surface `ground` blocks off that the medium behind it shows through, 0..1. None until half of the surface
// is gone: land paled by distance is still land, and cloud drawn over it looked like a ghost.
float volDissolved(float ground) {
    if (uVolDissolve.y <= uVolDissolve.x) return 0.0;
    return smoothstep(0.5, 1.0, smoothstep(uVolDissolve.x, uVolDissolve.y, ground));
}

// Where a ray that covers `across` blocks of ground per block leaves the medium's reach.
float volEnd(float across) {
    return min(uVolFade.y / max(across, 1e-5), VOL_SKY_DISTANCE);
}

// The length rays are compared by: how far this one sees before the surface at `distance` ends it. Surfaces past the
// medium's reach, dissolved ones and the sky are all the same to it.
float volSeen(float distance, float across) {
    float end = volEnd(across);
    return mix(min(distance, end), end, volDissolved(distance * across));
}

// Whether the surface at `distance` hides everything from `entry` on.
bool volHides(float distance, float across, float entry) {
    return distance < VOL_SKY_DISTANCE && distance <= entry && volDissolved(distance * across) <= 0.0;
}
