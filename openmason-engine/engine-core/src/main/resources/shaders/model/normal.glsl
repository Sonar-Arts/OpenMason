// Corner normals of a posed model (OpenMason #169, #180), after skin.glsl.
layout (location = 4) in ivec2 aNormalOct;
uniform bool u_hasNormals;
out vec3 vNormal;
out float vSmooth;

vec3 octDecode(ivec2 o) {
    vec2 f = max(vec2(o) / 32767.0, vec2(-1.0));
    vec3 n = vec3(f, 1.0 - abs(f.x) - abs(f.y));
    float t = max(-n.z, 0.0);
    n.x += n.x >= 0.0 ? -t : t;
    n.y += n.y >= 0.0 ? -t : t;
    return normalize(n);
}

// 1 when this corner carries its own (smooth or custom) normal, 0 = flat (face normal).
float modelNormalSmooth() {
    return (u_hasNormals && !(aNormalOct.x == -32768 && aNormalOct.y == -32768)) ? 1.0 : 0.0;
}

// Skinned normal rings (OpenMason #180): a vertex whose neighbours are skinned differently gets the normal of
// the skinned SURFACE - its one-ring is skinned too, and the corner normal turned from the ring's rest normal
// to its posed one (custom normals keep their offsets). rig.h cr_skin_normal_rings documents the data.
uniform bool u_ringNormals;
uniform usamplerBuffer u_ringRanges;
uniform usamplerBuffer u_ringData;
uniform samplerBuffer u_restPositions;
uniform usamplerBuffer u_skinRanges;
const int RING_MAX = 16;

// Any vertex's blended skin matrix (its range read by index, unlike skinMatrix()).
mat4 ringSkinMatrixOf(int v) {
    uvec2 r = texelFetch(u_skinRanges, v).xy;
    if (r.y == 0u) return mat4(1.0);
    mat4 m = mat4(0.0);
    for (int k = 0; k < int(r.y); k++) {
        uvec2 inf = texelFetch(u_skinInfluences, int(r.x) + k).xy;
        m += (float(inf.y) / 65535.0) * skinJointMatrix(inf.x);
    }
    return m;
}

// v turned by the rotation that takes unit a onto unit b.
vec3 ringTurn(vec3 a, vec3 b, vec3 v) {
    float d = dot(a, b);
    if (d < -0.9999) {
        vec3 axis = normalize(abs(a.x) < 0.9 ? cross(a, vec3(1.0, 0.0, 0.0)) : cross(a, vec3(0.0, 1.0, 0.0)));
        return 2.0 * dot(axis, v) * axis - v;
    }
    vec3 c = cross(a, b);
    return v + cross(c, v) + cross(c, cross(c, v)) / (1.0 + d);
}

// True (and the turned normal) when this vertex has a ring and both ring normals are defined.
bool ringNormal(mat4 skin, vec3 n, out vec3 result) {
    result = n;
    if (!u_ringNormals || !u_skinned) return false;
    uvec2 rr = texelFetch(u_ringRanges, gl_VertexID).xy;
    int nb = min(int(rr.y & 255u), RING_MAX);
    int nt = int(rr.y >> 8u);
    if (nt == 0) return false;
    int off = int(rr.x);
    vec3 p0 = texelFetch(u_restPositions, gl_VertexID).xyz;
    vec3 q0 = (skin * vec4(p0, 1.0)).xyz;
    vec3 restEdge[RING_MAX];
    vec3 posedEdge[RING_MAX];
    for (int i = 0; i < nb; i++) {
        int v = int(texelFetch(u_ringData, off + i).x);
        vec3 p = texelFetch(u_restPositions, v).xyz;
        restEdge[i] = p - p0;
        posedEdge[i] = (ringSkinMatrixOf(v) * vec4(p, 1.0)).xyz - q0;
    }
    vec3 n0 = vec3(0.0);
    vec3 n1 = vec3(0.0);
    for (int t = 0; t < nt; t++) {
        uint pr = texelFetch(u_ringData, off + nb + t).x;
        int a = min(int(pr & 65535u), RING_MAX - 1);
        int b = min(int(pr >> 16u), RING_MAX - 1);
        n0 += cross(restEdge[a], restEdge[b]);
        n1 += cross(posedEdge[a], posedEdge[b]);
    }
    if (dot(n0, n0) < 1e-24 || dot(n1, n1) < 1e-24) return false;
    result = ringTurn(normalize(n0), normalize(n1), n);
    return true;
}

// The corner normal in world space: morphed (shape keys, before skinning), skinned - by the skinned surface's
// ring where the vertex has one, else by the blended matrix's inverse transpose (exact for a patch that moves
// with one matrix; its plain mat3 where it is degenerate) - then the normal matrix of `model` (inverse
// transpose: part matrices may scale non-uniformly). Zero for a flat corner.
vec3 modelWorldNormal(mat4 model, mat4 skin) {
    if (modelNormalSmooth() < 0.5) return vec3(0.0);
    vec3 rest = morphNormal(octDecode(aNormalOct));
    vec3 n;
    if (!ringNormal(skin, rest, n)) {
        mat3 s = mat3(skin);
        n = abs(determinant(s)) > 1e-8 ? transpose(inverse(s)) * rest : s * rest;
    }
    return transpose(inverse(mat3(model))) * n;
}
