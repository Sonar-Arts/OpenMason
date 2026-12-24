// The fixed parts of the particle kernels' GLSL (particle_gpu.cpp puts them together).
#pragma once

namespace mason::particles {

inline constexpr const char* kSpawnStruct = R"(struct Spawn {
    uint first;
    uint amount;
    uint owner;
    uint tint;
    uint seed;
    float ox;
    float oy;
    float oz;
    float dx;
    float dy;
    float dz;
    float pre;
    float ivx;
    float ivy;
    float ivz;
    float size;
    float speed;
    float pad0;
    float pad1;
    float pad2;
};
)";

inline constexpr const char* kSubSpawnStruct = R"(struct SubSpawn {
    float x;
    float y;
    float z;
    float vx;
    float vy;
    float vz;
    uint owner;
    uint seed;
};
)";

inline constexpr const char* kEventStruct = R"(struct Event {
    uint owner;
    uint kind;
    float x;
    float y;
    float z;
    float vx;
    float vy;
    float vz;
};
)";

inline constexpr const char* kVertexStruct = R"(struct Vertex {
    float x;
    float y;
    float z;
    uint color;
    uint size_rot;
    uint frame_flags;
    uint axis_xy;
    uint axis_z_soft;
};
)";

// The back-to-front sort key: far first; the far side of the split plane before the near side.
inline constexpr const char* kDepthKey = R"(
uint depth_key(float depth, bool behind) {
    uint far_first = 0x7FFFFFFEu - min(floatBitsToUint(max(depth, 0.0)) >> 1u, 0x7FFFFFFEu);
    return behind ? far_first : (0x80000000u | far_first);
}
)";

// PCG hash (Jarzynski & Olano): a particle's random stream is its seed hashed on and on.
inline constexpr const char* kRandom = R"(
uint pcg(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float u01(uint h) {
    return float(h >> 8u) * 0.000000059604645;
}
)";

// FxNoise: the same lattice hash and quintic value noise with its analytic gradient.
inline constexpr const char* kNoise = R"(
float lattice(int x, int y, int z) {
    uint h = ((uint(x) * 0x27D4EB2Du) ^ (uint(y) * 0x165667B1u)) ^ (uint(z) * 0x5BD1E995u);
    h = h ^ (h >> 15u);
    h = h * 0x2C1B3C6Du;
    h = h ^ (h >> 12u);
    h = h * 0x297A2D39u;
    h = h ^ (h >> 15u);
    return float(h & 0xFFFFFFu) * 0.00000011920929665 - 1.0;
}

vec4 noise_full(vec3 p) {
    vec3 f = floor(p);
    int ix = int(f.x);
    int iy = int(f.y);
    int iz = int(f.z);
    vec3 w = p - f;
    vec3 u = w * w * w * (w * (w * 6.0 - vec3(15.0)) + vec3(10.0));
    vec3 du = w * w * (w * (w - vec3(2.0)) + vec3(1.0)) * 30.0;
    float a = lattice(ix, iy, iz);
    float b = lattice(ix + 1, iy, iz);
    float c = lattice(ix, iy + 1, iz);
    float d = lattice(ix + 1, iy + 1, iz);
    float e = lattice(ix, iy, iz + 1);
    float f2 = lattice(ix + 1, iy, iz + 1);
    float g = lattice(ix, iy + 1, iz + 1);
    float h = lattice(ix + 1, iy + 1, iz + 1);
    float k1 = b - a;
    float k2 = c - a;
    float k3 = e - a;
    float k4 = a - b - c + d;
    float k5 = a - c - e + g;
    float k6 = a - b - e + f2;
    float k7 = 0.0 - a + b + c - d + e - f2 - g + h;
    float value = a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x
            + k7 * u.x * u.y * u.z;
    float gx = du.x * (k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z);
    float gy = du.y * (k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x);
    float gz = du.z * (k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y);
    return vec4(value, gx, gy, gz);
}

vec3 curl3(vec3 p) {
    vec4 n1 = noise_full(p);
    vec4 n2 = noise_full(p + vec3(31.416, 17.123, 5.927));
    vec4 n3 = noise_full(p + vec3(-11.31, 47.21, 23.71));
    return vec3(n3.z - n2.w, n1.w - n3.y, n2.y - n1.z);
}
)";

// ---- the merged sort ----

inline constexpr const char* kMergedBegin = R"(layout(local_size_x = 1) in;

layout(std430, binding = 0) writeonly buffer MergedCtl { int mctl[]; };
uniform uint cpu_count;

void main() {
    mctl[0] = int(cpu_count);
    mctl[1] = 0;
}
)";

// The CPU batch's records at the front of `blend` get keys like the pools'.
inline constexpr const char* kCpuKeys = R"(
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= cpu_count) {
        return;
    }
    vec3 rp = vec3(blend[i].x, blend[i].y, blend[i].z);
    bool behind = split_mode == 0u;
    if (split_mode != 0u) {
        behind = (dot(split.xyz, rp) + split.w >= 0.0) != (split_mode == 1u);
    }
    if (behind) {
        atomicAdd(mctl[1], 1);
    }
    mkeys[i] = depth_key(dot(rp - cam, forward), behind);
    mvals[i] = i;
}
)";

inline constexpr const char* kCpuKeysInputs = R"(layout(std430, binding = 0) readonly buffer Blend { Vertex blend[]; };
layout(std430, binding = 1) writeonly buffer MergedKeys { uint mkeys[]; };
layout(std430, binding = 2) writeonly buffer MergedValues { uint mvals[]; };
layout(std430, binding = 3) buffer MergedCtl { int mctl[]; };
uniform uint cpu_count;
uniform vec3 cam;
uniform vec3 forward;
uniform vec4 split;
uniform uint split_mode;
)";

// Keys past the record count sort last, so the sort size can be any power of 2 that holds them.
inline constexpr const char* kSortPad = R"(layout(local_size_x = 256) in;

layout(std430, binding = 0) readonly buffer MergedCtl { int mctl[]; };
layout(std430, binding = 1) writeonly buffer MergedKeys { uint mkeys[]; };
layout(std430, binding = 2) writeonly buffer MergedValues { uint mvals[]; };
uniform uint sort_size;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i < sort_size && i >= uint(mctl[0])) {
        mkeys[i] = 0xFFFFFFFFu;
        mvals[i] = 0u;
    }
}
)";

// Bitonic stages with a stride under 1024 in shared memory: stage_k = 0 sorts every block of 1024 from
// scratch, otherwise it finishes stage stage_k (strides 512 .. 1).
inline constexpr const char* kSortLocal = R"(layout(local_size_x = 512) in;

layout(std430, binding = 0) buffer MergedKeys { uint mkeys[]; };
layout(std430, binding = 1) buffer MergedValues { uint mvals[]; };
uniform uint stage_k;
shared uint sk[1024];
shared uint sv[1024];

void main() {
    uint base = gl_WorkGroupID.x * 1024u;
    uint t = gl_LocalInvocationID.x;
    sk[t] = mkeys[base + t];
    sv[t] = mvals[base + t];
    sk[t + 512u] = mkeys[base + t + 512u];
    sv[t + 512u] = mvals[base + t + 512u];
    barrier();
    uint k = stage_k == 0u ? 2u : stage_k;
    uint k_end = stage_k == 0u ? 1024u : stage_k;
    while (k <= k_end) {
        uint j = stage_k == 0u ? k / 2u : 512u;
        while (j > 0u) {
            uint a = 2u * j * (t / j) + t % j;
            uint b = a + j;
            bool up = ((base + a) & k) == 0u;
            uint ka = sk[a];
            uint kb = sk[b];
            if ((ka > kb) == up) {
                uint va = sv[a];
                sk[a] = kb;
                sk[b] = ka;
                sv[a] = sv[b];
                sv[b] = va;
            }
            barrier();
            j = j / 2u;
        }
        k = k * 2u;
    }
    mkeys[base + t] = sk[t];
    mvals[base + t] = sv[t];
    mkeys[base + t + 512u] = sk[t + 512u];
    mvals[base + t + 512u] = sv[t + 512u];
}
)";

// One bitonic compare-exchange pass with stride stage_j >= 1024, one thread per pair.
inline constexpr const char* kSortGlobal = R"(layout(local_size_x = 256) in;

layout(std430, binding = 0) buffer MergedKeys { uint mkeys[]; };
layout(std430, binding = 1) buffer MergedValues { uint mvals[]; };
uniform uint stage_k;
uniform uint stage_j;
uniform uint sort_size;

void main() {
    uint t = gl_GlobalInvocationID.x;
    if (t >= sort_size / 2u) {
        return;
    }
    uint a = 2u * stage_j * (t / stage_j) + t % stage_j;
    uint b = a + stage_j;
    bool up = (a & stage_k) == 0u;
    uint ka = mkeys[a];
    uint kb = mkeys[b];
    if ((ka > kb) == up) {
        uint va = mvals[a];
        mkeys[a] = kb;
        mkeys[b] = ka;
        mvals[a] = mvals[b];
        mvals[b] = va;
    }
}
)";

// The sorted records in draw order.
inline constexpr const char* kGather = R"(
layout(std430, binding = 0) readonly buffer Blend { Vertex blend[]; };
layout(std430, binding = 1) readonly buffer MergedValues { uint mvals[]; };
layout(std430, binding = 2) readonly buffer MergedCtl { int mctl[]; };
layout(std430, binding = 3) writeonly buffer DrawVertices { Vertex draw_verts[]; };
uniform uint sort_size;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= min(uint(mctl[0]), sort_size)) {
        return;
    }
    draw_verts[i] = blend[mvals[i]];
}
)";

// Two DrawArraysIndirect commands: the far side of the split plane, then the near side.
inline constexpr const char* kMergedDraw = R"(layout(local_size_x = 1) in;

layout(std430, binding = 0) readonly buffer MergedCtl { int mctl[]; };
layout(std430, binding = 1) writeonly buffer MergedArgs { uint margs[]; };
uniform uint sort_size;

void main() {
    uint shown = min(uint(mctl[0]), sort_size);
    uint behind = min(uint(mctl[1]), shown);
    margs[0] = 4u;
    margs[1] = behind;
    margs[2] = 0u;
    margs[3] = 0u;
    margs[4] = 4u;
    margs[5] = shown - behind;
    margs[6] = 0u;
    margs[7] = behind;
}
)";

}  // namespace mason::particles
