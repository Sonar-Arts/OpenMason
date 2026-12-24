// The GLSL of the shadow passes: depth only, no colour output.
#pragma once

namespace mason::shadow {

// Near terrain: pulled cube quads (MmsQuadCodec, 16 bytes a quad) and packed vertices, told apart by the origin
// attribute's w. The decode is world.vert's, without what depth does not need.
inline constexpr const char* kTerrainVertex = R"(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aTexCoord;
layout (location = 3) in vec4 aFlags;
layout (location = 4) in float aLayer;
layout (location = 5) in vec4 aOrigin;
uniform mat4 u_viewProjection;
uniform usamplerBuffer u_quads;
out vec2 v_uv;
out float v_layer;
out float v_cutout;
out float v_skip;

const vec3 QUAD_CORNER[24] = vec3[24](
    vec3(0,1,1), vec3(1,1,1), vec3(1,1,0), vec3(0,1,0),   // +Y
    vec3(0,0,0), vec3(1,0,0), vec3(1,0,1), vec3(0,0,1),   // -Y
    vec3(1,0,0), vec3(0,0,0), vec3(0,1,0), vec3(1,1,0),   // -Z
    vec3(0,0,1), vec3(1,0,1), vec3(1,1,1), vec3(0,1,1),   // +Z
    vec3(1,0,1), vec3(1,0,0), vec3(1,1,0), vec3(1,1,1),   // +X
    vec3(0,0,0), vec3(0,0,1), vec3(0,1,1), vec3(0,1,0));  // -X
const int QUAD_UAXIS[6] = int[6](0, 0, 0, 0, 2, 2);
const int QUAD_VAXIS[6] = int[6](2, 2, 1, 1, 1, 1);

vec3 pullQuad() {
    int corner = gl_VertexID & 3;
    uvec4 q = texelFetch(u_quads, gl_VertexID >> 2);
    int face = int((q.x >> 26u) & 7u);
    if (face > 5) { face = 0; corner = 0; }  // not a record: a point
    float w = float((q.y >> 25u) & 31u) + 1.0;
    float h = float((q.y & 15u) | ((q.y >> 26u) & 16u)) + 1.0;
    int orient = int((q.y >> 4u) & 7u);
    vec3 c = QUAD_CORNER[face * 4 + corner];
    float a = c[QUAD_UAXIS[face]] * w;
    float b = c[QUAD_VAXIS[face]] * h;
    c[QUAD_UAXIS[face]] = a;
    c[QUAD_VAXIS[face]] = b;
    // Partial-height cubes (snow layers): the last word lowers the top and shortens the sides.
    if (face == 0) {
        c.y -= float(q.w & 15u) / 8.0;
    } else if (face >= 2 && (q.w & 240u) != 0u) {
        c.y *= float((q.w >> 4u) & 15u) / 8.0;
    }
    float u0 = float(orient & 1);
    float v0 = float((orient >> 1) & 1);
    bool turned = (orient & 4) != 0;
    vec2 du = turned ? vec2(0.0, 1.0 - 2.0 * v0) : vec2(1.0 - 2.0 * u0, 0.0);
    vec2 dv = turned ? vec2(1.0 - 2.0 * u0, 0.0) : vec2(0.0, 1.0 - 2.0 * v0);
    v_uv = vec2(u0, v0) + a * du + b * dv;
    v_layer = float((q.y >> 9u) & 65535u);
    v_cutout = float((q.y >> 7u) & 1u);
    v_skip = float((q.y >> 8u) & 1u);
    return vec3(float(q.x & 255u), float((q.x >> 8u) & 1023u), float((q.x >> 18u) & 255u)) + c;
}

void main() {
    vec3 at;
    if (aOrigin.w < -1.5) {  // another pulled format: water and far terrain cast nothing here
        at = vec3(0.0);
        v_uv = vec2(0.0);
        v_layer = 0.0;
        v_cutout = 0.0;
        v_skip = 1.0;
    } else if (aOrigin.w < 0.0) {
        at = pullQuad();
    } else {
        at = aPos * aOrigin.w;
        v_uv = aTexCoord;
        v_layer = aLayer;
        v_cutout = aFlags.y;
        v_skip = step(0.5, aFlags.z);
    }
    gl_Position = u_viewProjection * vec4(at + aOrigin.xyz, 1.0);
}
)";

inline constexpr const char* kTerrainFragment = R"(#version 330 core
in vec2 v_uv;
in float v_layer;
in float v_cutout;
in float v_skip;
uniform sampler2DArray u_blocks;
void main() {
    if (v_skip > 0.5) discard;  // see-through solids (ice) cast no shadow
    if (v_cutout > 0.5 && texture(u_blocks, vec3(v_uv, v_layer)).a < 0.5) discard;
}
)";

// Posed models, many at once. u_poses holds each one's base matrix, its joints' matrices (4 texels each), then its
// morph weights, 4 a texel; u_instances where each instance's begin.
inline constexpr const char* kModelVertex = R"(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 2) in uvec2 aSkinRange;
layout (location = 3) in uvec2 aMorphRange;
uniform mat4 u_viewProjection;
uniform samplerBuffer u_poses;
uniform usamplerBuffer u_influences;
uniform samplerBuffer u_morphs;
uniform isamplerBuffer u_instances;
uniform int u_first;    // of this draw, in u_instances
uniform int u_weights;  // texels from a pose's begin to its morph weights; 0 = no morphs

mat4 matrixAt(int at) {
    return mat4(texelFetch(u_poses, at), texelFetch(u_poses, at + 1), texelFetch(u_poses, at + 2),
                texelFetch(u_poses, at + 3));
}

void main() {
    int pose = texelFetch(u_instances, u_first + gl_InstanceID).x;
    vec3 rest = aPos;
    if (u_weights != 0) {
        vec3 moved = vec3(0.0);
        int end = int(aMorphRange.x + aMorphRange.y);
        for (int i = int(aMorphRange.x); i < end; i++) {
            vec4 record = texelFetch(u_morphs, i);
            int target = int(record.w);
            moved += texelFetch(u_poses, pose + u_weights + (target >> 2))[target & 3] * record.xyz;
        }
        rest += moved;
    }
    vec4 posed = vec4(rest, 1.0);
    if (aSkinRange.y != 0u) {
        mat4 skin = mat4(0.0);
        int end = int(aSkinRange.x + aSkinRange.y);
        for (int i = int(aSkinRange.x); i < end; i++) {
            uvec2 influence = texelFetch(u_influences, i).xy;
            skin += (float(influence.y) / 65535.0) * matrixAt(pose + 4 + int(influence.x) * 4);
        }
        posed = vec4((skin * posed).xyz, 1.0);
    }
    gl_Position = u_viewProjection * (matrixAt(pose) * posed);
}
)";

inline constexpr const char* kModelFragment = R"(#version 330 core
void main() {}
)";

}  // namespace mason::shadow
