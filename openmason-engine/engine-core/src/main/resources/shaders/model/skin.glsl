// GPU skinning (rig ABI 3, any number of influences a vertex), after the shape keys.
#include "/shaders/model/morph.glsl"
layout (location = 2) in uvec2 aSkinRange;
uniform samplerBuffer u_jointPalette;
uniform usamplerBuffer u_skinInfluences;
uniform bool u_skinned;
uniform int u_jointStride; // instanced draws: joints per instance, one instance's palette after another
uniform int u_jointBase;   // the texel the first instance's palette begins at
uniform int u_rigidJoint;  // a mesh without a skin: the joint that moves this part, + 1; 0 = none does

mat4 skinJointMatrix(uint joint) {
    int base = u_jointBase + (int(joint) + gl_InstanceID * u_jointStride) * 4;
    return mat4(texelFetch(u_jointPalette, base),
                texelFetch(u_jointPalette, base + 1),
                texelFetch(u_jointPalette, base + 2),
                texelFetch(u_jointPalette, base + 3));
}

// The vertex's blended skin matrix (identity when unskinned or without influences).
mat4 skinMatrix() {
    if (!u_skinned) return mat4(1.0);
    if (u_rigidJoint != 0) return skinJointMatrix(uint(u_rigidJoint - 1));
    if (aSkinRange.y == 0u) return mat4(1.0);
    int first = int(aSkinRange.x);
    int count = int(aSkinRange.y);
    mat4 m = mat4(0.0);
    for (int k = 0; k < count; k++) {
        uvec2 inf = texelFetch(u_skinInfluences, first + k).xy;
        m += (float(inf.y) / 65535.0) * skinJointMatrix(inf.x);
    }
    return m;
}

vec4 skinPosition(mat4 skin, vec3 position) {
    return vec4((skin * vec4(position, 1.0)).xyz, 1.0);
}

vec4 skinPosition(vec3 position) {
    if (!u_skinned) return vec4(position, 1.0);
    return skinPosition(skinMatrix(), position);
}

// Not normalized: the caller applies its normal matrix and normalizes.
vec3 skinNormal(mat4 skin, vec3 normal) {
    return mat3(skin) * normal;
}

vec3 skinNormal(vec3 normal) {
    if (!u_skinned) return normal;
    return skinNormal(skinMatrix(), normal);
}
