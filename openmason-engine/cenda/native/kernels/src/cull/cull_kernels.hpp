// The GLSL of Mason's GPU culling (mason/cull.h). One thread per mesh; cull_math.cpp is the same rules
// on the CPU, and the tests hold the two together.
#pragma once

namespace mason::cull {

#define MASON_CULL_TYPES                                                                  \
    "#version 430 core\n"                                                                 \
    "layout(local_size_x = 64) in;\n"                                                     \
    "struct MeshMeta { vec4 minb; vec4 maxb; uvec4 draw; };  // draw: index count, first index, base vertex, flags\n" \
    "struct DrawCmd { uint index_count; uint instance_count; uint first_index; uint base_vertex; uint base_instance; };\n" \
    "layout(std430, binding = 0) readonly buffer Meshes { MeshMeta meshes[]; };\n"        \
    "layout(std430, binding = 1) writeonly buffer Commands { DrawCmd cmds[]; };\n"

// The box corner farthest along each plane's normal decides: behind the plane, the whole box is out.
#define MASON_CULL_FRUSTUM(flag)                                                          \
    "    for (int p = 0; p < 6; ++p) {\n"                                                 \
    "        vec4 pl = planes[p];\n"                                                      \
    "        vec3 v = vec3(pl.x > 0.0 ? m.maxb.x : m.minb.x, pl.y > 0.0 ? m.maxb.y : m.minb.y,\n" \
    "                      pl.z > 0.0 ? m.maxb.z : m.minb.z) + origin.xyz;\n"             \
    "        if (dot(pl.xyz, v) + pl.w < 0.0) {\n"                                        \
    "            " flag " = false;\n"                                                     \
    "        }\n"                                                                         \
    "    }\n"

#define MASON_CULL_COMMAND(drawn)                                                         \
    "    cmds[i].index_count = m.draw.x;\n"                                               \
    "    cmds[i].instance_count = uint(" drawn ");\n"                                     \
    "    cmds[i].first_index = m.draw.y;\n"                                               \
    "    cmds[i].base_vertex = m.draw.z;\n"                                               \
    "    cmds[i].base_instance = 0u;\n"

inline constexpr const char* kFrustum = MASON_CULL_TYPES R"(uniform vec4 planes[6];
uniform vec4 origin;
uniform uint mesh_count;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= mesh_count) {
        return;
    }
    MeshMeta m = meshes[i];
    bool visible = (m.draw.w & 1u) != 0u;
)" MASON_CULL_FRUSTUM("visible") MASON_CULL_COMMAND("visible") "}\n";

// Round 1: in the frustum and visible last frame (history = 0: all of the frustum).
inline constexpr const char* kEarly = MASON_CULL_TYPES R"(layout(std430, binding = 2) readonly buffer Visible { uint vis[]; };
layout(std430, binding = 3) buffer Stats { uint stats[]; };
uniform vec4 planes[6];
uniform vec4 origin;
uniform uint mesh_count;
uniform uint history;
uniform uint stats_base;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= mesh_count) {
        return;
    }
    MeshMeta m = meshes[i];
    bool visible = (m.draw.w & 1u) != 0u;
)" MASON_CULL_FRUSTUM("visible") R"(    if (visible && history != 0u) {
        visible = vis[i] != 0u;
    }
    if (visible) {
        atomicAdd(stats[stats_base], 1u);
    }
)" MASON_CULL_COMMAND("visible") "}\n";

// Round 2: every mesh in the frustum against this frame's pyramid; draws what round 1 did not.
// early_rule: what round 1 drew of this region - 0 nothing, 1 all of the frustum, 2 where vis[i] != 0.
// Conservative: a corner on or behind the camera plane counts as visible, the screen rectangle is widened
// to whole pixels, the level is the smallest whose texels cover it with 2 x 2, and only a box whose NEAREST
// depth lies beyond the farthest depth there is hidden.
inline constexpr const char* kLate = MASON_CULL_TYPES R"(layout(std430, binding = 2) buffer Visible { uint vis[]; };
layout(std430, binding = 3) readonly buffer Pyramid { float pyramid[]; };
layout(std430, binding = 4) buffer Stats { uint stats[]; };
uniform vec4 planes[6];
uniform vec4 view_proj[4];
uniform vec4 origin;
uniform uint mesh_count;
uniform uint early_rule;
uniform uint use_pyramid;
uniform uint screen_w;
uniform uint screen_h;
uniform uint levels;
uniform uint stats_base;

uint level_offset(uint w, uint h, uint k) {
    uint off = 0u;
    uint lw = w;
    uint lh = h;
    uint j = 0u;
    while (j < k) {
        lw = (lw + 1u) / 2u;
        lh = (lh + 1u) / 2u;
        off = off + lw * lh;
        j = j + 1u;
    }
    return off;
}

uint level_edge(uint n, uint k) {
    uint e = (n + 1u) / 2u;
    uint j = 0u;
    while (j < k) {
        e = (e + 1u) / 2u;
        j = j + 1u;
    }
    return e;
}

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= mesh_count) {
        return;
    }
    MeshMeta m = meshes[i];
    bool inside = (m.draw.w & 1u) != 0u;
)" MASON_CULL_FRUSTUM("inside") R"(    bool early = false;
    if (inside) {
        early = early_rule == 1u || (early_rule == 2u && vis[i] != 0u);
    }
    bool visible = inside;
    if (inside && use_pyramid != 0u) {
        atomicAdd(stats[stats_base + 1u], 1u);
        // Screen rectangle and nearest depth of the box's eight corners.
        bool behind = false;
        float nx0 = 1.0e30;
        float ny0 = 1.0e30;
        float nx1 = -1.0e30;
        float ny1 = -1.0e30;
        float nz0 = 1.0e30;
        for (int c = 0; c < 8; ++c) {
            uint cu = uint(c);
            float px = ((cu & 1u) != 0u ? m.maxb.x : m.minb.x) + origin.x;
            float py = ((cu & 2u) != 0u ? m.maxb.y : m.minb.y) + origin.y;
            float pz = ((cu & 4u) != 0u ? m.maxb.z : m.minb.z) + origin.z;
            vec4 clip = view_proj[0] * px + view_proj[1] * py + view_proj[2] * pz + view_proj[3];
            if (clip.w <= 0.00001) {
                behind = true;
            } else {
                float inv = 1.0 / clip.w;
                nx0 = min(nx0, clip.x * inv);
                ny0 = min(ny0, clip.y * inv);
                nx1 = max(nx1, clip.x * inv);
                ny1 = max(ny1, clip.y * inv);
                nz0 = min(nz0, clip.z * inv);
            }
        }
        if (!behind) {
            float fw = float(screen_w);
            float fh = float(screen_h);
            float sx0 = clamp((nx0 * 0.5 + 0.5) * fw, 0.0, fw - 1.0);
            float sy0 = clamp((ny0 * 0.5 + 0.5) * fh, 0.0, fh - 1.0);
            float sx1 = clamp((nx1 * 0.5 + 0.5) * fw, 0.0, fw - 1.0);
            float sy1 = clamp((ny1 * 0.5 + 0.5) * fh, 0.0, fh - 1.0);
            float near_depth = nz0 * 0.5 + 0.5;
            float span = max(float(uint(sx1) - uint(sx0)), float(uint(sy1) - uint(sy0))) + 1.0;
            uint k = 0u;
            float texel = 2.0;
            while (texel < span && k + 1u < levels) {
                texel = texel * 2.0;
                k = k + 1u;
            }
            uint lw = level_edge(screen_w, k);
            uint lh = level_edge(screen_h, k);
            uint base = level_offset(screen_w, screen_h, k);
            uint tx0 = min(uint(sx0) >> (k + 1u), lw - 1u);
            uint tx1 = min(uint(sx1) >> (k + 1u), lw - 1u);
            uint ty0 = min(uint(sy0) >> (k + 1u), lh - 1u);
            uint ty1 = min(uint(sy1) >> (k + 1u), lh - 1u);
            float far_depth = 0.0;
            uint ty = ty0;
            while (ty <= ty1) {
                uint tx = tx0;
                while (tx <= tx1) {
                    far_depth = max(far_depth, pyramid[base + ty * lw + tx]);
                    tx = tx + 1u;
                }
                ty = ty + 1u;
            }
            if (near_depth > far_depth) {
                visible = false;
                atomicAdd(stats[stats_base + 2u], 1u);
            }
        }
    }
    vis[i] = uint(visible);
    bool draw_now = visible && !early;
    if (draw_now) {
        atomicAdd(stats[stats_base + 3u], 1u);
    }
)" MASON_CULL_COMMAND("draw_now") "}\n";

// One pyramid level from the one below: the farthest of 2 x 2 sources, clamped at odd edges.
inline constexpr const char* kReduce = R"(#version 430 core
layout(local_size_x = 64) in;
layout(std430, binding = 0) buffer Pyramid { float pyramid[]; };
uniform uint src_offset;
uniform uint src_w;
uniform uint src_h;
uniform uint dst_offset;
uniform uint dst_w;
uniform uint dst_h;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= dst_w * dst_h) {
        return;
    }
    uint y = i / dst_w;
    uint x = i - y * dst_w;
    uint x0 = min(x * 2u, src_w - 1u);
    uint x1 = min(x * 2u + 1u, src_w - 1u);
    uint y0 = min(y * 2u, src_h - 1u);
    uint y1 = min(y * 2u + 1u, src_h - 1u);
    float a = pyramid[src_offset + y0 * src_w + x0];
    float b = pyramid[src_offset + y0 * src_w + x1];
    float c = pyramid[src_offset + y1 * src_w + x0];
    float d = pyramid[src_offset + y1 * src_w + x1];
    pyramid[dst_offset + i] = max(max(a, b), max(c, d));
}
)";

// Level 0 straight from the depth texture, by the same rule: no pixel is ever read back.
inline constexpr const char* kSeed = R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;
layout(std430, binding = 0) writeonly buffer Pyramid { float pyramid[]; };
uniform sampler2D u_depth;
uniform ivec2 u_src_size;
uniform ivec2 u_dst_size;

void main() {
    ivec2 t = ivec2(gl_GlobalInvocationID.xy);
    if (t.x >= u_dst_size.x || t.y >= u_dst_size.y) {
        return;
    }
    ivec2 p0 = t * 2;
    ivec2 p1 = min(p0 + 1, u_src_size - 1);
    float a = texelFetch(u_depth, p0, 0).r;
    float b = texelFetch(u_depth, ivec2(p1.x, p0.y), 0).r;
    float c = texelFetch(u_depth, ivec2(p0.x, p1.y), 0).r;
    float d = texelFetch(u_depth, p1, 0).r;
    pyramid[t.y * u_dst_size.x + t.x] = max(max(a, b), max(c, d));
}
)";

}  // namespace mason::cull
