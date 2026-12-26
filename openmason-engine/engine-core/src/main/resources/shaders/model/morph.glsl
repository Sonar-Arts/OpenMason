// Shape keys (OpenMason #171), applied to the rest position and normal before skinning. rig.h documents the data.
layout (location = 3) in uvec2 aMorphRange;
uniform bool u_morphed;
uniform bool u_morphNormals;
uniform samplerBuffer u_morphDeltas;
uniform samplerBuffer u_morphNormalDeltas;
uniform samplerBuffer u_morphWeights;

// The rest position displaced by the weighted shape keys (unchanged without morphs).
vec3 morphPosition(vec3 position) {
    if (!u_morphed || aMorphRange.y == 0u) return position;
    int first = int(aMorphRange.x);
    int count = int(aMorphRange.y);
    vec3 d = vec3(0.0);
    for (int i = first; i < first + count; i++) {
        vec4 rec = texelFetch(u_morphDeltas, i);
        d += texelFetch(u_morphWeights, int(rec.w)).r * rec.xyz;
    }
    return position + d;
}

// The rest normal turned by the weighted normal deltas (unchanged without them).
vec3 morphNormal(vec3 normal) {
    if (!u_morphed || !u_morphNormals || aMorphRange.y == 0u) return normal;
    int first = int(aMorphRange.x);
    int count = int(aMorphRange.y);
    vec3 dn = vec3(0.0);
    bool moved = false;
    for (int i = first; i < first + count; i++) {
        float w = texelFetch(u_morphWeights, int(texelFetch(u_morphDeltas, i).w)).r;
        vec3 n = texelFetch(u_morphNormalDeltas, i).xyz;
        moved = moved || (w != 0.0 && n != vec3(0.0));
        dn += w * n;
    }
    if (!moved) return normal;
    vec3 r = normal + dn;
    return dot(r, r) > 0.0 ? normalize(r) : normal;
}
