#version 330 core
// @volume-defines
#define VOL_LIGHT_BAKE 1

// Bakes one layer of one cascade of the light volume (volume_light.glsl): for each texel, the
// optical depth from it toward each light and toward the sky.
//
// Light is propagated, not marched: a texel's depth is the depth at the point where its ray
// toward the light crosses the next layer (already baked this sweep, read with one tap), plus
// the medium along the segment between them. A sweep runs layer by layer away from the light,
// so every texel's light has crossed the whole slab, however far the ray runs: a tower's
// shadow reaches the clouds kilometres downstream of it. The host spreads sweeps over frames
// (cx_volume_settings.bake_budget); layers it is not baking this pass keep their old texels
// through uVolBakeMask.

#include "/shaders/volume/volume_common.glsl"
// @volume-module

in vec2 vUv;
out vec4 fragColor;

uniform int uVolBakeCascade;
uniform int uVolBakeLayer;
uniform vec3 uVolBakeMask;      // 1 = bake this channel (light 0, sky, light 1), 0 = keep it
uniform vec3 uVolBakeGrid;      // texels per side, layers, blocks per texel
uniform ivec2 uVolBakeSteps;    // samples along the segment toward light 0, 1
uniform vec2 uVolBakeReach;     // blocks after which a light's, the sky's, shadow has faded to 1/e (0 = never)
// The detail the medium is read at, blocks: the finest cascade's texel, in EVERY cascade. Read at
// its own texel, a coarse cascade saw the medium blurred, and a blurred medium (its gaps filled
// in) is thicker: the cascades then disagreed on how much light gets through, and a ring showed
// on the ground where one took over from the other. A coarse texel is one sample of the medium
// as it is, which is right on average.
uniform float uVolBakeFootprint;

const int VOL_BAKE_MAX_STEPS = 16;

float volBakeDecay(float len, float reach) {
    return reach > 0.0 ? exp(-len / reach) : 1.0;
}

// Optical depth from p toward light `i`, in `channel` of the volume.
float volBakeLight(vec3 p, int i, int channel, float dy, int layers) {
    vec3 d = uVolLightDir[i];
    bool first = d.y > 0.0 ? uVolBakeLayer == layers - 1 : uVolBakeLayer == 0;
    float len = (first ? 0.5 * dy : dy) / abs(d.y);
    vec3 q = p + d * len;
    float incoming = first ? volLightEntry(q, d, i) : volLightDepthFrom(q, uVolBakeCascade)[channel];
    int n = max(first ? uVolBakeSteps[i] / 2 : uVolBakeSteps[i], 1);
    float seg = len / float(n);
    float od = 0.0;
    for (int j = 0; j < n && j < VOL_BAKE_MAX_STEPS; j++) {
        vec3 s = p + d * ((float(j) + 0.5) * seg);
        VolSite site = volSite(s);
        bool covered;
        od += volSample(site, s, uVolBakeFootprint, VOL_QUALITY_LIGHT, covered).shadow * seg;
    }
    return incoming * volBakeDecay(len, uVolBakeReach.x) + od;
}

void main() {
    float texels = uVolBakeGrid.x;
    int layers = int(uVolBakeGrid.y);
    float texel = uVolBakeGrid.z;
    float span = texels * texel;
    vec4 grid = uVolLightGrid[uVolBakeCascade];
    // The texel's cell is the one of its residue nearest the eye.
    vec2 cs = gl_FragCoord.xy * texel;
    cs += span * round((uVolLightEye + grid.xy - cs) / span);
    float dy = (uVolLightSlab.y - uVolLightSlab.x) / float(layers);
    vec3 p = vec3(cs.x - grid.x, uVolLightSlab.x + (float(uVolBakeLayer) + 0.5) * dy, cs.y - grid.y);

    ivec3 at = ivec3(ivec2(gl_FragCoord.xy), uVolBakeLayer);
    vec3 depth = uVolBakeCascade == 0 ? texelFetch(uVolLight0, at, 0).rgb : texelFetch(uVolLight1, at, 0).rgb;

    if (uVolBakeMask.x > 0.5) depth.r = volBakeLight(p, 0, 0, dy, layers);
    if (uVolBakeMask.z > 0.5) depth.b = uVolLightCount > 1 ? volBakeLight(p, 1, 2, dy, layers) : 0.0;
    if (uVolBakeMask.y > 0.5) {
        bool first = uVolBakeLayer == layers - 1;
        float rise = first ? 0.5 * dy : dy;
        vec3 q = p + vec3(0.0, rise, 0.0);
        float incoming = first ? 0.0 : volLightDepthFrom(q, uVolBakeCascade).g;
        vec3 s = p + vec3(0.0, 0.5 * rise, 0.0);
        VolSite site = volSite(s);
        bool covered;
        depth.g = incoming * volBakeDecay(rise, uVolBakeReach.y)
                + volSample(site, s, uVolBakeFootprint, VOL_QUALITY_LIGHT, covered).sky * rise;
    }
    fragColor = vec4(depth, 1.0);
}
