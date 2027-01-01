// What the volumetrics pass (Cenda cx_volume_*, OpenMason #112) shares with the module a host
// splices into it: the light volume, the types the two exchange, and the pass's own uniforms.
// A participating medium (clouds, fog banks, smoke) is the HOST's: it supplies GLSL that says
// how dense the medium is at a point and how a lit sample looks; the pass supplies the march,
// the light volume, the temporal accumulation and the composite.
//
// A module defines, for volume_march.frag and volume_light_bake.frag (the bake defines
// VOL_LIGHT_BAKE first, so a module can leave its shading out of it):
//
//   struct VolSite { ... };       whatever it resolves once per sample position and reuses
//   struct VolHostRay { ... };    whatever it needs to know about a view ray
//
//   float volEntry(float y, float dirY);
//       Distance along a unit ray, from height y and climbing dirY per block, to the first
//       medium it can meet (0 inside one, VOL_NO_ENTRY when none): the slab, and any layer the
//       module draws itself in volBefore / volAfter. volume_entry_default.glsl is the slab's.
//   VolSite volSite(vec3 p);
//   VolSample volSample(inout VolSite site, vec3 p, float footprint, int quality, out bool covered);
//       The medium at render-space p, where one pixel is `footprint` blocks across. `covered`
//       false means no medium is near, so the march may stride. `quality` is VOL_QUALITY_*.
//   float volClear(vec3 p, vec3 dir, float bend);      optional: only with `#define VOL_MODULE_CLEAR 1`
//       Blocks s along p + s * dir + (0, bend * s * s, 0) that certainly hold no medium, 0 where that is not known. The
//       march jumps them, so a tall slab with gaps in it costs what the medium in it costs.
//       Promising too much cuts the medium off; promising too little only costs steps.
//   float volLightEntry(vec3 p, vec3 dir, int light);
//       Optical depth light `light` has already crossed when it enters the slab at p (a layer
//       above the slab that shades it; 0 for none).
//   VolHostRay volRayBegin(VolRay ray);
//   vec3 volShade(VolRay ray, VolHostRay host, VolSite site, VolSample s, vec3 p, float t, vec3 depth, int quality);
//       The light a sample sends to the eye (not premultiplied). depth = optical depth toward
//       light 0, toward the sky, toward light 1.
//   void volBefore(VolRay ray, VolHostRay host, inout VolGathered g);   layers in front of the slab
//   void volAfter(VolRay ray, VolHostRay host, inout VolGathered g);    layers behind it
//   void volFinish(VolRay ray, VolHostRay host, inout VolGathered g);   what lies between eye and medium (fog)
//
// The slab may sink away from the eye (uVolLightSlab.w, cx_volume_frame.curve). The march bends its rays up by as much
// instead: every p a module is given is where the medium is, not where it is seen, which is
// uVolLightSlab.w * d * d lower at d blocks over the ground. volEntry alone is asked about the seen slab.

#include "/shaders/volume/volume_light.glsl"
#include "/shaders/volume/volume_reach.glsl"

const int VOL_QUALITY_FULL = 0;     // near the eye
const int VOL_QUALITY_MEDIUM = 1;   // past uVolLod.x, or wherever a pixel is wide
const int VOL_QUALITY_LOW = 2;      // past uVolLod.y
const int VOL_QUALITY_LIGHT = 3;    // the light volume's bake and the march's light samples: the broad shape only

// volEntry where the ray meets nothing. Finite, so it can be compared and subtracted.
const float VOL_NO_ENTRY = 1e6;

struct VolSample {
    float extinction;   // per block, toward the eye
    float shadow;       // per block, as the light volume counts it toward the lights
    float sky;          // per block, as the light volume counts it toward the sky
};

struct VolRay {
    vec3 origin;        // the eye, render space
    vec3 dir;           // unit
    float across;       // length(dir.xz): distance over the ground per unit along the ray
    float bend;         // what the ray gains on the sinking slab: t blocks along it, bend * t * t of height
    float pixelAngle;   // radians one pixel spans: a pixel t blocks away is t * this across
    float dither;       // 0..1, different per pixel and frame
    float tScene;       // distance to the opaque scene (1e9 for sky)
    float tLimit;       // where it ends: there, unless that has begun to dissolve (volume_reach.glsl), or at the fade distance
    float entry;        // volEntry of this ray
};

// What a ray has gathered so far, front to back.
struct VolGathered {
    float transmittance;
    vec3 light;         // premultiplied
    float distanceSum;  // of each sample's distance, weighted by the light it adds
    float opacitySum;
};

// This ray's dither (0.5 in the bake), for a module that dithers a threshold of its own.
float gVolDither = 0.5;
// How much of what lies behind the sample being shaded still shows: a sample behind most of the medium can
// take cheaper light.
float gVolTransmittance = 1.0;

// Adds a sample `t` along the ray of opacity `opacity` (0..1) sending `lit` to the eye.
void volGather(inout VolGathered g, vec3 lit, float opacity, float t) {
    float added = g.transmittance * opacity;
    g.light += added * lit;
    g.distanceSum += added * t;
    g.opacitySum += added;
    g.transmittance *= 1.0 - opacity;
}
