// The light volume of a volumetrics pass (Cenda cx_volume_*, OpenMason #112): for any point in
// the media's slab, the optical depth between it and each light, and between it and the sky
// overhead. The pass bakes it a few layers a frame (volume_light_bake.frag), so a march reads
// one texel where it used to march toward the light at every sample, and any other shader can
// ask the same question: shadows the media casts on the ground, light shafts, fog.
// Uniforms and bindings: cx_volume_light_bind (CendaRender.Volume#bindLight).
//
// Up to two cascades, both centred on the eye: a fine one near, a coarse one that reaches the
// media's fade distance. Texels are anchored to the world (addressed modulo the cascade's
// span), so nothing crawls as the eye moves. Layers are level, evenly spaced from the slab's
// bottom to its top.
//   r = optical depth toward light 0     g = optical depth toward the sky (reach-limited)
//   b = optical depth toward light 1 (0 without a second light)

uniform sampler3D uVolLight0;       // near cascade (or the only one)
uniform sampler3D uVolLight1;       // far cascade
uniform int uVolLightCascades;      // 0 = no volume: everything is unshadowed
// Per cascade: xy = render-space xz + this = cascade-space xz, z = 1 / span, w = half span.
uniform vec4 uVolLightGrid[2];
uniform vec4 uVolLightSlab;         // bottom, top (render space), 1 / (top - bottom), curve (volume_common.glsl)
uniform vec2 uVolLightEye;          // the cascades' centre, render-space xz
uniform vec3 uVolLightDir[2];       // toward each light, as the volume was baked (slope-limited)
uniform int uVolLightCount;
// Share of a cascade's half span, in from its edge, that fades into the next cascade (or into
// "unshadowed" for the last): what lies there may be a sweep out of date.
const float VOL_LIGHT_EDGE = 0.12;

// How much of cascade `cascade` may be read at render-space xz: 1 inside, 0 at its edge.
float volLightWeight(vec2 xz, int cascade) {
    vec2 d = abs(xz - uVolLightEye);
    float reach = uVolLightGrid[cascade].w;
    return 1.0 - smoothstep(reach * (1.0 - VOL_LIGHT_EDGE), reach * (1.0 - 0.25 * VOL_LIGHT_EDGE), max(d.x, d.y));
}

vec3 volLightRead(vec3 uvw, int cascade) {
    return cascade == 0 ? textureLod(uVolLight0, uvw, 0.0).rgb : textureLod(uVolLight1, uvw, 0.0).rgb;
}

vec3 volLightTap(vec3 p, int cascade) {
    vec4 g = uVolLightGrid[cascade];
    vec3 uvw = vec3((p.x + g.x) * g.z, (p.z + g.y) * g.z, (p.y - uVolLightSlab.x) * uVolLightSlab.z);
#ifdef VOL_LIGHT_BAKE
    return volLightRead(uvw, cascade);      // asked at a layer's very height
#else
    // A cubic B-spline up the layers, in two taps. They are many blocks apart, and light mixed straight from one to the
    // next had a crease at each: level lines across the medium.
    float layers = float(cascade == 0 ? textureSize(uVolLight0, 0).z : textureSize(uVolLight1, 0).z);
    float at = uvw.z * layers - 0.5;
    float f = fract(at), e = 1.0 - f;
    float w0 = e * e * e / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0, w3 = f * f * f / 6.0;
    float low = w0 + w1;
    float base = floor(at) + 0.5;
    vec3 below = volLightRead(vec3(uvw.xy, (base - 1.0 + w1 / low) / layers), cascade);
    vec3 above = volLightRead(vec3(uvw.xy, (base + 1.0 + w3 / (1.0 - low)) / layers), cascade);
    return mix(above, below, low);
#endif
}

// The volume at render-space p, from cascade `first` on. Above or below the slab the nearest
// layer answers (texture clamp); beyond the last cascade nothing shadows.
vec3 volLightDepthFrom(vec3 p, int first) {
    vec3 depth = vec3(0.0);
    float left = 1.0;
    for (int c = first; c < uVolLightCascades; c++) {
        float w = volLightWeight(p.xz, c) * left;
        if (w > 0.0) depth += w * volLightTap(p, c);
        left -= w;
        if (left <= 0.0) break;
    }
    return depth;
}

vec3 volLightDepth(vec3 p) {
    return volLightDepthFrom(p, 0);
}

// How much of light 0 reaches render-space p through the medium, for a surface outside it: the
// ground under the clouds, a wall of fog. The point's ray toward the light is followed to the
// slab's near face and the volume read there; a point inside the slab reads where it stands.
// `strength` scales the optical depth: 1 is the direct beam alone, less stands for the light a
// thick medium still passes on by scattering it forward. 1 without a volume. Multiply into
// DIRECT light only.
float volLightTransmittance(vec3 p, float strength) {
    if (uVolLightCascades <= 0) return 1.0;
    vec3 d = uVolLightDir[0];
    float toSlab = d.y > 0.0 ? max(uVolLightSlab.x - p.y, 0.0) : min(uVolLightSlab.y - p.y, 0.0);
    return exp(-strength * volLightDepth(p + d * (toSlab / d.y)).r);
}
