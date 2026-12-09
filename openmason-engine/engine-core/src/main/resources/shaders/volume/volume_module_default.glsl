// A sample module for the volumetrics pass (volume_common.glsl): rounded puffs on a lattice,
// lit by the light volume. It is what the pass draws when a host supplies no module of its
// own, and the engine's proof that the pass knows nothing about any one game's medium.

#include "/shaders/volume/volume_entry_default.glsl"

uniform vec3 uVolSampleLight;       // light 0's colour x strength
uniform vec3 uVolSampleAmbient;     // the sky's light
uniform vec3 uVolSamplePuff;        // lattice spacing (blocks), extinction per block at the heart, cover 0..1

struct VolSite {
    float cover;    // 0..1 over the column
};

struct VolHostRay {
    float phase;
};

VolSite volSite(vec3 p) {
    vec2 c = p.xz * (6.2831853 / uVolSamplePuff.x);
    float lattice = 0.5 + 0.25 * (sin(c.x) + sin(c.y));
    return VolSite(smoothstep(1.0 - uVolSamplePuff.z, 1.0, lattice + 0.25));
}

VolSample volSample(inout VolSite site, vec3 p, float footprint, int quality, out bool covered) {
    float h = (p.y - uVolLightSlab.x) * uVolLightSlab.z;
    float body = site.cover * smoothstep(0.0, 0.15, h) * (1.0 - smoothstep(0.45, 1.0, h));
    covered = body > 0.0;
    float ext = uVolSamplePuff.y * smoothstep(0.0, 0.3, body);
    return VolSample(ext, ext, ext);
}

float volLightEntry(vec3 p, vec3 dir, int light) {
    return 0.0;
}

#ifndef VOL_LIGHT_BAKE
VolHostRay volRayBegin(VolRay ray) {
    float g = 0.6, c = dot(ray.dir, uVolLightDir[0]);
    return VolHostRay((1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-4), 1.5));
}

vec3 volShade(VolRay ray, VolHostRay host, VolSite site, VolSample s, vec3 p, float t, vec3 depth, int quality) {
    // Single scattering plus a second, flatter order, so thick medium is not black.
    float sun = mix(1.0, host.phase, 0.5) * exp(-depth.r) + 0.35 * exp(-0.25 * depth.r);
    vec3 lit = uVolSampleLight * sun + uVolSampleAmbient * mix(0.4, 1.0, exp(-0.5 * depth.g));
    return 1.0 - exp(-lit);
}

void volBefore(VolRay ray, VolHostRay host, inout VolGathered g) {
}

void volAfter(VolRay ray, VolHostRay host, inout VolGathered g) {
}

void volFinish(VolRay ray, VolHostRay host, inout VolGathered g) {
}
#endif
