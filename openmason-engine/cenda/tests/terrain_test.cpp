// Mason terrain (mtr_*, OpenMason #145). Without GL: the arena allocator, what a mesh sequence costs. Then the
// passes over a fake GL that keeps buffers and vertex arrays and records what each draw reads: first as a GL 4.1
// context (no compute, no indirect draws: macOS), then as a 4.3 one for the nodes' indirect draws. The GPU culling
// path needs a real context and is not run here. Plain CHECKs.

#include "cenda/render.h"
#include "cenda/voxel_world.h"
#include "mason/gl_state.h"
#include "mason/terrain.h"

#include "../native/kernels/src/terrain/arena.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32) && !defined(_WIN64)
#define FAKE_GLAPI __stdcall
#else
#define FAKE_GLAPI
#endif

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

// ---- the fake GL --------------------------------------------------------------------------------

using Enum = unsigned int;
constexpr Enum kArray = 0x8892, kElements = 0x8893, kCopyRead = 0x8F36, kCopyWrite = 0x8F37, kTexBuffer = 0x8C2A,
               kIndirect = 0x8F3F;

// One draw command as the vertex shader would see it.
struct Draw {
    float origin[4];        // attribute 5
    int32_t count;          // indices
    std::vector<uint32_t> first;  // the first record (or vertex) the command reads
    float fade;             // the last glUniform1f
};

struct VertexArray {
    unsigned elements = 0;
    std::map<unsigned, unsigned> buffer;  // attribute -> buffer, enabled ones
    std::map<unsigned, int> stride;
};

struct Fake {
    int version = 41;
    std::map<unsigned, std::vector<unsigned char>> buffers;
    std::map<Enum, unsigned> bound;
    std::map<unsigned, VertexArray> arrays;
    std::map<unsigned, unsigned> texture_buffer;  // texture -> buffer
    std::map<unsigned, unsigned> unit_texture;    // unit -> buffer texture
    unsigned array = 0;
    unsigned active = 0;
    unsigned program = 0;
    unsigned next = 1;
    float generic[4] = {0, 0, 0, 1};
    float fade = 1;
    std::vector<Draw> draws;
    int calls = 0;       // draw calls
    int origin_writes = 0;
    std::vector<float> boxes;  // corners of the last glDrawElements
    std::set<std::string> unknown;
} fake;

unsigned& target(Enum t) { return t == kElements ? fake.arrays[fake.array].elements : fake.bound[t]; }

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_delete_buffers(int n, const unsigned* ids) {
    for (int i = 0; i < n; i++) CHECK(ids[i] == 0 || fake.buffers.erase(ids[i]) == 1);
}
void FAKE_GLAPI fk_delete(int, const unsigned*) {}
void FAKE_GLAPI fk_bind_buffer(Enum t, unsigned id) { target(t) = id; }
void FAKE_GLAPI fk_buffer_data(Enum t, std::ptrdiff_t size, const void* data, Enum) {
    std::vector<unsigned char>& b = fake.buffers[target(t)];
    b.assign(static_cast<size_t>(size), 0);
    if (data != nullptr) std::memcpy(b.data(), data, static_cast<size_t>(size));
}
void FAKE_GLAPI fk_buffer_sub_data(Enum t, std::ptrdiff_t at, std::ptrdiff_t size, const void* data) {
    std::vector<unsigned char>& b = fake.buffers[target(t)];
    CHECK(static_cast<size_t>(at + size) <= b.size());
    if (t == kArray && size == 16) fake.origin_writes++;
    std::memcpy(b.data() + at, data, static_cast<size_t>(size));
}
void FAKE_GLAPI fk_copy_buffer(Enum from, Enum to, std::ptrdiff_t a, std::ptrdiff_t b, std::ptrdiff_t size) {
    const std::vector<unsigned char>& source = fake.buffers[target(from)];
    std::vector<unsigned char>& dest = fake.buffers[target(to)];
    CHECK(static_cast<size_t>(a + size) <= source.size() && static_cast<size_t>(b + size) <= dest.size());
    std::memcpy(dest.data() + b, source.data() + a, static_cast<size_t>(size));
}
void FAKE_GLAPI fk_bind_array(unsigned id) { fake.array = id; }
void FAKE_GLAPI fk_pointer(unsigned at, int, Enum, unsigned char, int stride, const void*) {
    fake.arrays[fake.array].buffer[at] = fake.bound[kArray];
    fake.arrays[fake.array].stride[at] = stride;
}
void FAKE_GLAPI fk_generic(unsigned, float x, float y, float z, float w) {
    fake.generic[0] = x;
    fake.generic[1] = y;
    fake.generic[2] = z;
    fake.generic[3] = w;
}
void FAKE_GLAPI fk_active(Enum unit) { fake.active = unit - 0x84C0; }
void FAKE_GLAPI fk_bind_texture(Enum t, unsigned id) {
    if (t == kTexBuffer) fake.unit_texture[fake.active] = id;
}
void FAKE_GLAPI fk_tex_buffer(Enum, Enum, unsigned buffer) {
    fake.texture_buffer[fake.unit_texture[fake.active]] = buffer;
}
void FAKE_GLAPI fk_use_program(unsigned id) { fake.program = id; }
void FAKE_GLAPI fk_uniform1f(int, float v) { fake.fade = v; }

void record(int count, int base_vertex, uint32_t base_instance) {
    Draw d{};
    d.count = count;
    d.fade = fake.fade;
    const VertexArray& a = fake.arrays[fake.array];
    CHECK(fake.buffers.count(a.elements) == 1);
    if (a.buffer.count(5) == 1) {
        const std::vector<unsigned char>& b = fake.buffers.at(a.buffer.at(5));
        CHECK(b.size() >= (base_instance + 1) * size_t{16});
        std::memcpy(d.origin, b.data() + base_instance * size_t{16}, 16);
    } else {
        std::memcpy(d.origin, fake.generic, 16);
    }
    // The first quad's record, through the buffer texture of unit 7 or the vertex buffer.
    size_t at = 0;
    unsigned source = 0;
    size_t bytes = 16;
    if (d.origin[3] < 0) {
        source = fake.texture_buffer[fake.unit_texture[7]];
        at = static_cast<size_t>(base_vertex) * 4;
    } else {
        source = a.buffer.at(0);
        at = static_cast<size_t>(base_vertex) * static_cast<size_t>(a.stride.at(0));
        bytes = 20;
    }
    const std::vector<unsigned char>& b = fake.buffers[source];
    CHECK(at + bytes * static_cast<size_t>(count / 6) <= b.size() || d.origin[3] > 0);
    d.first.resize(4);
    std::memcpy(d.first.data(), b.data() + at, 16);
    fake.draws.push_back(d);
}
void FAKE_GLAPI fk_draw_base(Enum, int count, Enum, const void*, int base) {
    fake.calls++;
    record(count, base, 0);
}
void FAKE_GLAPI fk_multi_draw(Enum, const int* counts, Enum, const void* const*, int n, const int* bases) {
    fake.calls++;
    for (int i = 0; i < n; i++) record(counts[i], bases[i], 0);
}
void FAKE_GLAPI fk_multi_indirect(Enum, Enum, const void* offset, int n, int) {
    fake.calls++;
    const std::vector<unsigned char>& b = fake.buffers.at(fake.bound[kIndirect]);
    for (int i = 0; i < n; i++) {
        uint32_t c[5];
        std::memcpy(c, b.data() + reinterpret_cast<intptr_t>(offset) + i * 20, 20);
        CHECK(c[1] == 1);
        record(static_cast<int>(c[0]), static_cast<int>(c[3]), c[4]);
    }
}
void FAKE_GLAPI fk_draw_elements(Enum, int count, Enum, const void*) {
    fake.calls++;
    const std::vector<unsigned char>& b = fake.buffers.at(fake.arrays[fake.array].buffer.at(0));
    fake.boxes.resize(static_cast<size_t>(count) / 36 * 24);
    std::memcpy(fake.boxes.data(), b.data(), fake.boxes.size() * 4);
}
void FAKE_GLAPI fk_get_integerv(Enum name, int* out) {
    *out = 0;
    if (name == 0x821B) *out = fake.version / 10;
    if (name == 0x821C) *out = fake.version % 10;
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
    if (name == 0x84E0) *out = static_cast<int>(fake.active + 0x84C0);
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x8C2C) *out = static_cast<int>(fake.unit_texture[fake.active]);
    if (name == 0x8894) *out = static_cast<int>(fake.bound[kArray]);
    if (name == kCopyRead || name == kCopyWrite) *out = static_cast<int>(fake.bound[name]);
    if (name == 0x8F43) *out = static_cast<int>(fake.bound[kIndirect]);
}
unsigned FAKE_GLAPI fk_create(Enum) { return fake.next++; }
unsigned FAKE_GLAPI fk_create_program() { return fake.next++; }
void FAKE_GLAPI fk_get_iv(unsigned, Enum name, int* out) { *out = name == 0x8B81 || name == 0x8B82 ? 1 : 0; }
int FAKE_GLAPI fk_location(unsigned, const char*) { return 3; }
void FAKE_GLAPI fk_nothing() {}

template <typename F>
cx_gl_proc proc(F* f) {
    return reinterpret_cast<cx_gl_proc>(f);
}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> known = {
        {"glGenBuffers", proc(&fk_gen)},
        {"glGenVertexArrays", proc(&fk_gen)},
        {"glGenTextures", proc(&fk_gen)},
        {"glDeleteBuffers", proc(&fk_delete_buffers)},
        {"glDeleteVertexArrays", proc(&fk_delete)},
        {"glDeleteTextures", proc(&fk_delete)},
        {"glBindBuffer", proc(&fk_bind_buffer)},
        {"glBufferData", proc(&fk_buffer_data)},
        {"glBufferSubData", proc(&fk_buffer_sub_data)},
        {"glCopyBufferSubData", proc(&fk_copy_buffer)},
        {"glBindVertexArray", proc(&fk_bind_array)},
        {"glVertexAttribPointer", proc(&fk_pointer)},
        {"glVertexAttrib4f", proc(&fk_generic)},
        {"glActiveTexture", proc(&fk_active)},
        {"glBindTexture", proc(&fk_bind_texture)},
        {"glTexBuffer", proc(&fk_tex_buffer)},
        {"glUseProgram", proc(&fk_use_program)},
        {"glUniform1f", proc(&fk_uniform1f)},
        {"glDrawElementsBaseVertex", proc(&fk_draw_base)},
        {"glMultiDrawElementsBaseVertex", proc(&fk_multi_draw)},
        {"glMultiDrawElementsIndirect", proc(&fk_multi_indirect)},
        {"glDrawElements", proc(&fk_draw_elements)},
        {"glGetIntegerv", proc(&fk_get_integerv)},
        {"glCreateShader", proc(&fk_create)},
        {"glCreateProgram", proc(&fk_create_program)},
        {"glGetShaderiv", proc(&fk_get_iv)},
        {"glGetProgramiv", proc(&fk_get_iv)},
        {"glGetUniformLocation", proc(&fk_location)},
        {"glGetStringi", nullptr},
    };
    auto at = known.find(name);
    return at != known.end() ? at->second : proc(&fk_nothing);
}

void reset_draws() {
    fake.draws.clear();
    fake.calls = 0;
}

void check_state_left() {
    CHECK(fake.array == 0 && fake.active == 0 && fake.unit_texture[7] == 0);
    for (Enum t : {kArray, kCopyRead, kCopyWrite, kIndirect}) CHECK(fake.bound[t] == 0);
}

// ---- without GL -----------------------------------------------------------------------------------

using mason::terrain::ArenaAllocator;
using mason::terrain::Segment;

void check_chain(const ArenaAllocator& a) {
    int64_t at = 0;
    int64_t used = 0;
    const Segment* before = nullptr;
    for (const Segment* s = a.first(); s != nullptr; s = s->next) {
        CHECK(s->offset == at && s->prev == before);
        CHECK(before == nullptr || !before->free || !s->free);
        if (!s->free) used += s->length;
        at += s->length;
        before = s;
    }
    CHECK(at == a.capacity() && used == a.used());
}

void test_allocator() {
    ArenaAllocator a(100);
    Segment* x = a.allocate(40);
    Segment* y = a.allocate(40);
    CHECK(x != nullptr && x->offset == 60 && y != nullptr && y->offset == 20);  // off the end
    CHECK(a.allocate(30) == nullptr);
    a.release(x);
    Segment* z = a.allocate(15);  // best fit: the head's 20, not the tail's 40
    CHECK(z != nullptr && z->offset == 5);
    const std::vector<mason::terrain::Move> moves = a.compact(200);
    CHECK(moves.size() == 1 && moves[0].from == 5 && moves[0].to == 145 && moves[0].length == 55);
    CHECK(z->offset == 145 && y->offset == 160);
    a.extend(250);
    check_chain(a);
    a.release(y);
    a.release(z);
    CHECK(a.used() == 0 && a.first()->length == 250);

    // A random life: contents never overlap, whatever moves.
    std::mt19937 random(7);
    ArenaAllocator b(1000);
    std::vector<Segment*> live;
    for (int i = 0; i < 4000; i++) {
        if (!live.empty() && random() % 5 < 2) {
            const size_t at = random() % live.size();
            b.release(live[at]);
            live[at] = live.back();
            live.pop_back();
        } else {
            const auto length = static_cast<int32_t>(1 + random() % 60);
            Segment* s = b.allocate(length);
            if (s == nullptr) {
                if (random() % 2 == 0) {
                    b.extend(b.capacity() + 500);
                } else {
                    b.compact(std::max(b.used() + length, b.capacity()));
                }
                s = b.allocate(length);
            }
            if (s != nullptr) live.push_back(s);
        }
        if (i % 50 == 0) check_chain(b);
    }
    check_chain(b);
}

void test_dry() {
    mtr_context* c = mtr_context_create(MTR_DRY | MTR_SPARSE, 7);
    mtr_set* set = mtr_set_create(c, MTR_QUAD16, 0, 0);
    CHECK(set != nullptr && mtr_set_create(c, 9, 0, 0) == nullptr && mtr_set_create(c, MTR_COMPACT20, 3, 0) == nullptr);
    const int64_t key[3] = {0, 0, 0};
    const std::vector<uint32_t> quads(4 * 5000);
    mtr_mesh* m = mtr_set_add(set, key, key, quads.data(), 4 * 5000, nullptr, 0);
    mtr_set_stats s;
    CHECK(m != nullptr && mtr_set_stats_of(set, &s) == MTR_OK);
    CHECK(s.used_bytes == 80000 && s.bytes == 2 * 65536 && s.meshes == 1 && s.indices == 30000);  // whole pages
    CHECK(mtr_set_add(set, key, key, quads.data(), 6, nullptr, 0) == nullptr);                   // not whole quads
    CHECK(mtr_set_draw(set, key) == MTR_OK);  // nothing listed
    CHECK(mtr_set_list(set, &m, 1, nullptr) == MTR_OK && mtr_set_draw(set, key) == MTR_ERR_STATE);
    CHECK(mtr_mesh_remove(m) == MTR_OK && mtr_set_trim(set) == MTR_OK);
    int64_t bytes[2];
    CHECK(mtr_context_bytes(c, bytes) == MTR_OK && bytes[0] == 0 && bytes[1] == 0);
    mtr_set_destroy(set);
    mtr_context_destroy(c);

    c = mtr_context_create(0, 7);
    set = mtr_set_create(c, MTR_QUAD16, 0, 0);
    CHECK(mtr_set_add(set, key, key, quads.data(), 4, nullptr, 0) == nullptr
          && std::strstr(mtr_last_error(), "cx_gl_load") != nullptr);
    mtr_set_destroy(set);
    mtr_context_destroy(c);
}

// ---- the cube pass ----------------------------------------------------------------------------------

// Every quad record carries its cube and layer, so a recorded draw says what it drew.
uint32_t tag_of(int64_t x, int64_t y, int64_t z, uint32_t layer) {
    return (static_cast<uint32_t>(x + 512) << 20) | (static_cast<uint32_t>(y + 32) << 14)
           | (static_cast<uint32_t>(z + 512) << 4) | layer;
}

struct CubeMesh {
    std::vector<uint32_t> records[5];  // opaque, cutout, translucent, water, stamp
    std::vector<uint32_t> indices;
    cv_gpu_mesh mesh{};

    CubeMesh(int64_t x, int64_t y, int64_t z, std::array<int, 5> quads) {
        mesh.cx = x;
        mesh.cy = y;
        mesh.cz = z;
        for (uint32_t l = 0; l < 5; l++) {
            const size_t words = l == 4 ? 20 : 4;  // a stamp quad is 4 vertices of 20 bytes
            records[l].assign(static_cast<size_t>(quads[l]) * words, tag_of(x, y, z, l));
        }
        for (int l = 0; l < 3; l++) {
            mesh.quad16[l] = reinterpret_cast<const uint8_t*>(records[l].data());
            mesh.quad_count[l] = quads[static_cast<size_t>(l)];
        }
        mesh.water = reinterpret_cast<const uint8_t*>(records[3].data());
        mesh.water_count = quads[3];
        mesh.stamp_vertices = reinterpret_cast<const uint8_t*>(records[4].data());
        mesh.stamp_vertex_count = quads[4] * 4;
        indices.assign(static_cast<size_t>(quads[4]) * 6, 0);
        mesh.stamp_indices = reinterpret_cast<const uint8_t*>(indices.data());
        mesh.stamp_index_count = quads[4] * 6;
        if (quads == std::array<int, 5>{}) mesh.flags = 1;
    }
};

int32_t accept(mtr_cubes* cubes, const CubeMesh& m) { return mtr_cubes_accept(cubes, &m.mesh, 1); }

// Column-major perspective * look along +x from the render origin's neighbourhood.
void camera(float eye_x, float eye_y, float eye_z, float out[16]) {
    const float f = 1.0F / std::tan(0.6F);
    const float n = 0.1F;
    const float r = 4000.0F;
    // view: right = +z, up = +y, back = -x
    const float view[16] = {0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, -eye_z, -eye_y, eye_x, 1};
    const float projection[16] = {f, 0, 0, 0, 0, f, 0, 0, 0, 0, (r + n) / (n - r), -1, 0, 0, 2 * r * n / (n - r), 0};
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            out[c * 4 + row] = 0;
            for (int k = 0; k < 4; k++) out[c * 4 + row] += projection[k * 4 + row] * view[c * 4 + k];
        }
    }
}

mtr_cubes_desc desc(int32_t flags) { return mtr_cubes_desc{-12, 20, 5.0F, 0.25F, flags, 64}; }

std::vector<uint32_t> drawn_tags() {
    std::vector<uint32_t> out;
    for (const Draw& d : fake.draws) out.push_back(d.first[0]);
    return out;
}

mtr_view view_at(double x, double y, double z) {
    mtr_view v{};
    const double at[3] = {x, y, z};
    for (int a = 0; a < 3; a++) {
        v.camera[a] = at[a];
        v.origin[a] = static_cast<int64_t>(std::floor(at[a] / 64)) * 64;
    }
    camera(static_cast<float>(x - static_cast<double>(v.origin[0])), static_cast<float>(y - static_cast<double>(v.origin[1])),
           static_cast<float>(z - static_cast<double>(v.origin[2])), v.view_projection);
    v.radius = 320;
    return v;
}

void test_cubes() {
    mtr_context* c = mtr_context_create(MTR_SPARSE | MTR_STAGING, 7);  // neither is there: plain buffers
    const mtr_cubes_desc d = desc(MTR_GPU_CULL | MTR_OCCLUSION);       // nor compute
    mtr_cubes* cubes = mtr_cubes_create(c, &d);
    // Ahead (+x) near and far, behind, and one with everything.
    CHECK(accept(cubes, CubeMesh(4, 2, 0, {3, 0, 0, 0, 0})) == 1);
    CHECK(accept(cubes, CubeMesh(12, 2, 0, {2, 1, 2, 5, 1})) == 1);
    CHECK(accept(cubes, CubeMesh(7, 2, 1, {0, 0, 0, 4, 0})) == 1);
    CHECK(accept(cubes, CubeMesh(-20, 2, 0, {9, 0, 1, 1, 0})) == 1);
    CHECK(accept(cubes, CubeMesh(6, 2, 0, {})) == 0);
    const mtr_view v = view_at(10, 80, 16);
    mtr_visible seen{};
    CHECK(mtr_cubes_begin_frame(cubes) == MTR_OK && mtr_cubes_view(cubes, nullptr, &v, &seen) == MTR_OK);
    CHECK(seen.walked == 0 && seen.cubes == 3 && seen.translucent == 1 && seen.water == 2);

    reset_draws();
    CHECK(mtr_cubes_draw_camera(cubes, 0) == MTR_OK);
    check_state_left();
    // Nearest region first, then the stamps' region.
    CHECK((drawn_tags() == std::vector<uint32_t>{tag_of(4, 2, 0, 0), tag_of(12, 2, 0, 0), tag_of(12, 2, 0, 1),
                                                 tag_of(12, 2, 0, 4)}));
    CHECK(fake.calls == 3);
    CHECK(fake.draws[0].count == 18 && fake.draws[0].origin[0] == 0 && fake.draws[0].origin[1] == -64
          && fake.draws[0].origin[3] == -1);
    CHECK(fake.draws[1].origin[0] == 256);
    // Stamps store y around 512 and scale by 1/32.
    CHECK(fake.draws[3].origin[1] == 512 - 64 && fake.draws[3].origin[3] == 1.0F / 32.0F && fake.draws[3].count == 6);

    reset_draws();
    CHECK(mtr_cubes_draw_layer(cubes, MTR_LAYER_WATER) == MTR_OK);
    CHECK((drawn_tags() == std::vector<uint32_t>{tag_of(12, 2, 0, 3), tag_of(7, 2, 1, 3)}));  // farthest first
    CHECK(fake.draws[0].origin[3] == -3);
    check_state_left();
    reset_draws();
    CHECK(mtr_cubes_draw_layer(cubes, MTR_LAYER_TRANSLUCENT) == MTR_OK);
    CHECK((drawn_tags() == std::vector<uint32_t>{tag_of(12, 2, 0, 2)}));
    CHECK(mtr_cubes_draw_layer(cubes, MTR_LAYER_SOLID) == MTR_ERR_ARG);

    // A light sees what it looks at, whatever the camera saw.
    const mtr_view behind = view_at(-1000, 80, 16);
    reset_draws();
    CHECK(mtr_cubes_draw_light(cubes, behind.view_projection, behind.origin) == MTR_OK);
    CHECK(drawn_tags().size() == 5 && drawn_tags()[0] == tag_of(-20, 2, 0, 0));
    CHECK(fake.draws[0].origin[0] == static_cast<float>(-24 * 32 + 1024));  // relative to the light's own origin

    // A mesh that goes, or comes anew, between the view and a draw is simply not there.
    CHECK(mtr_cubes_drop(cubes, 7, 2, 1) == 1 && mtr_cubes_drop(cubes, 7, 2, 1) == 0);
    CHECK(accept(cubes, CubeMesh(3, 2, 0, {0, 0, 0, 1, 0})) == 1);  // takes the freed slot
    reset_draws();
    CHECK(mtr_cubes_draw_layer(cubes, MTR_LAYER_WATER) == MTR_OK && drawn_tags().size() == 1);

    // The handover hides columns that are not ready.
    CHECK(mtr_cubes_set_handover(cubes, 1) == MTR_OK && mtr_cubes_set_ready(cubes, 4, 0, 0) == MTR_OK);
    CHECK(mtr_cubes_ready(cubes, 4, 0) == 0);
    mtr_cubes_begin_frame(cubes);
    mtr_cubes_view(cubes, nullptr, &v, &seen);
    reset_draws();
    mtr_cubes_draw_camera(cubes, 0);
    CHECK((drawn_tags()
           == std::vector<uint32_t>{tag_of(12, 2, 0, 0), tag_of(12, 2, 0, 1), tag_of(12, 2, 0, 4)}));
    CHECK(mtr_cubes_set_ready(cubes, 4, 0, 1) == MTR_OK && mtr_cubes_ready(cubes, 4, 0) == 1);
    reset_draws();
    mtr_cubes_draw_camera(cubes, 0);
    CHECK(drawn_tags().size() == 4);
    // Depth first: the same draws twice, and the caller's program back.
    const std::vector<uint32_t> once = drawn_tags();
    fake.program = 21;
    reset_draws();
    CHECK(mtr_cubes_draw_camera(cubes, 9) == MTR_OK && fake.program == 21);
    check_state_left();
    const std::vector<uint32_t> twice = drawn_tags();
    CHECK(twice.size() == 8 && std::equal(once.begin(), once.end(), twice.begin())
          && std::equal(once.begin(), once.end(), twice.begin() + 4));

    mtr_cubes_begin_frame(cubes);
    mtr_cubes_stats s;
    CHECK(mtr_cubes_stats_of(cubes, &s) == MTR_OK);
    CHECK(s.cubes == 4 && s.uploads == 5 && s.drops == 1 && s.failures == 0 && s.gpu_cull == 0 && s.gpu_draws == 0);
    CHECK(s.layer_meshes[MTR_LAYER_SOLID] == 4 && s.layer_meshes[MTR_LAYER_STAMP] == 1 && s.layer_regions[0] == 3);
    // An empty region goes at the next frame.
    CHECK(mtr_cubes_drop(cubes, -20, 2, 0) == 1 && mtr_cubes_begin_frame(cubes) == MTR_OK);
    mtr_cubes_stats_of(cubes, &s);
    CHECK(s.layer_regions[MTR_LAYER_SOLID] == 2);

    // Point-light faces draw the planned cubes, their solid layers only.
    mlt_pshadow_settings ps;
    mlt_pshadow_settings_default(&ps);
    ps.radius = 40;
    mlt_pshadow* shadows = mlt_pshadow_create(&ps);
    const float light[3] = {static_cast<float>(12 * 32 - 20 - v.origin[0]), 16, 16};
    CHECK(mtr_cubes_plan_shadows(cubes, shadows, v.origin, light, 1, nullptr, 0) == MTR_OK);
    reset_draws();
    CHECK(mtr_cubes_draw_shadow(cubes, shadows, 0, 0) == MTR_OK);  // +X
    CHECK((drawn_tags()
           == std::vector<uint32_t>{tag_of(12, 2, 0, 0), tag_of(12, 2, 0, 1), tag_of(12, 2, 0, 4)}));
    reset_draws();
    CHECK(mtr_cubes_draw_shadow(cubes, shadows, 0, 1) == MTR_OK && fake.draws.empty());  // -X
    mlt_pshadow_destroy(shadows);

    CHECK(mtr_cubes_clear(cubes) == MTR_OK);
    int64_t bytes[2];
    mtr_context_bytes(c, bytes);
    CHECK(bytes[0] == 0);
    CHECK(accept(cubes, CubeMesh(4, 2, 0, {3, 0, 0, 0, 0})) == 1);
    mtr_cubes_destroy(cubes);
    mtr_context_destroy(c);
}

// The columns' map against a set, over close and far coordinates.
void test_ready_columns() {
    mtr_context* c = mtr_context_create(MTR_DRY, 7);
    const mtr_cubes_desc d = desc(0);
    mtr_cubes* cubes = mtr_cubes_create(c, &d);
    std::set<std::pair<int64_t, int64_t>> model;
    std::mt19937_64 random(447);
    for (int step = 0; step < 100000; step++) {
        const int64_t x = random() % 2 == 0 ? static_cast<int64_t>(random() % 60) - 30 : static_cast<int64_t>(random());
        const int64_t z = static_cast<int64_t>(random() % 60) - 30;
        if (random() % 2 == 0) {
            mtr_cubes_set_ready(cubes, x, z, 1);
            model.insert({x, z});
        } else {
            mtr_cubes_set_ready(cubes, x, z, 0);
            model.erase({x, z});
        }
        const int64_t a = static_cast<int64_t>(random() % 60) - 30;
        CHECK(mtr_cubes_ready(cubes, a, z) == static_cast<int32_t>(model.count({a, z})));
    }
    for (const auto& [x, z] : model) CHECK(mtr_cubes_ready(cubes, x, z) == 1);
    mtr_cubes_destroy(cubes);
    mtr_context_destroy(c);
}

// The whole of a wide region survives growth, trims and moves of the render origin.
void test_growth_and_origin() {
    mtr_context* c = mtr_context_create(0, 7);
    const mtr_cubes_desc d = desc(0);
    mtr_cubes* cubes = mtr_cubes_create(c, &d);
    std::mt19937 random(3);
    std::map<uint32_t, int> expected;
    const int64_t far_away = int64_t{1} << 40;
    for (int round = 0; round < 6; round++) {
        for (int64_t x = 0; x < 8; x++) {
            for (int64_t z = 0; z < 8; z++) {
                const int quads = round == 5 ? 30 : static_cast<int>(500 + random() % 4000);
                CubeMesh m(x, 1, z, {quads, 0, 0, 0, 0});
                m.mesh.cx += far_away / 32;
                CHECK(mtr_cubes_accept(cubes, &m.mesh, 1) == 1);
                expected[tag_of(x, 1, z, 0)] = quads * 6;
            }
        }
        for (int i = 0; i < 4; i++) mtr_cubes_begin_frame(cubes);
        mtr_view v = view_at(-200, 40, 128);
        for (int step = 0; step < 2; step++) {
            v = view_at(static_cast<double>(far_away) - 200 - step * 64, 40, 128);
            mtr_visible seen{};
            mtr_cubes_view(cubes, nullptr, &v, &seen);
            reset_draws();
            fake.origin_writes = 0;
            mtr_cubes_draw_camera(cubes, 0);
            CHECK(fake.origin_writes == 1);  // the origin moved; no other write
            fake.origin_writes = 0;
            const size_t once = fake.draws.size();
            mtr_cubes_draw_camera(cubes, 0);
            CHECK(fake.origin_writes == 0 && fake.draws.size() == once * 2);
            std::map<uint32_t, int> drawn;
            for (size_t i = 0; i < once; i++) drawn[fake.draws[i].first[0]] = fake.draws[i].count;
            CHECK(drawn.size() == static_cast<size_t>(seen.cubes) && drawn.size() > 40);
            for (const auto& [tag, count] : drawn) CHECK(expected.at(tag) == count);
            CHECK(fake.draws[0].origin[0] == static_cast<float>(far_away - v.origin[0]));
        }
    }
    mtr_cubes_stats s;
    mtr_cubes_stats_of(cubes, &s);
    CHECK(s.layer_bytes[0] < (int64_t{3} << 20));  // given back after the last, small round

    // More quads than one draw's 16-bit indices reach.
    CubeMesh big(0, 1, 0, {40000, 0, 0, 0, 0});
    mtr_cubes_clear(cubes);
    CHECK(mtr_cubes_accept(cubes, &big.mesh, 1) == 1);
    const mtr_view v = view_at(-200, 40, 16);
    mtr_visible seen{};
    mtr_cubes_view(cubes, nullptr, &v, &seen);
    reset_draws();
    mtr_cubes_draw_camera(cubes, 0);
    CHECK(fake.draws.size() == 3 && fake.draws[0].count == 16384 * 6 && fake.draws[2].count == (40000 - 32768) * 6);
    mtr_cubes_destroy(cubes);
    mtr_context_destroy(c);
}

// The walk: what it reaches draws, what it reaches unloaded gets a box.
void test_walk_and_proxies() {
    cv_world_desc wd{};
    wd.min_y = -384;
    wd.max_y = 640;
    wd.surface = [](void*, int64_t, int64_t, int64_t* sky, int64_t* top) {
        std::fill_n(sky, 1024, 64);
        std::fill_n(top, 1024, 64);
        return 1;
    };
    cv_world* world = cv_world_create(&wd);
    CHECK(world != nullptr);
    for (int64_t x = -1; x <= 3; x++) CHECK(cv_cube_create(world, x, 3, 0, 0) == CV_OK);
    mtr_context* c = mtr_context_create(0, 7);
    const mtr_cubes_desc d = desc(MTR_WALK);
    mtr_cubes* cubes = mtr_cubes_create(c, &d);
    CHECK(accept(cubes, CubeMesh(2, 3, 0, {1, 0, 0, 0, 0})) == 1);
    CHECK(accept(cubes, CubeMesh(2, 5, 9, {1, 0, 0, 0, 0})) == 1);  // not a cube of the world
    const mtr_view v = view_at(16, 112, 16);
    mtr_visible seen{};
    CHECK(mtr_cubes_view(cubes, world, &v, &seen) == MTR_OK);
    CHECK(seen.walked == 1 && seen.cubes == 1 && seen.missing == 64 && seen.missing_total > 64);
    reset_draws();
    CHECK(mtr_cubes_draw_camera(cubes, 0) == MTR_OK && drawn_tags().size() == 1);

    const float color[3] = {1, 0, 0};
    const int32_t boxes = mtr_cubes_draw_proxies(cubes, color);
    CHECK(boxes == 64 && fake.boxes.size() == size_t{64} * 24);
    check_state_left();
    CHECK(fake.program == 0);
    for (size_t b = 0; b < fake.boxes.size(); b += 24) CHECK(fake.boxes[b + 1] + 32 <= static_cast<float>(64 - v.origin[1]));  // below ground
    // Far terrain draws columns that are not ready: no box over it.
    mtr_cubes_set_handover(cubes, 1);
    CHECK(mtr_cubes_draw_proxies(cubes, color) == 0);

    // Above the world there is no walk, and every cube in the frustum draws.
    mtr_cubes_set_handover(cubes, 0);
    const mtr_view above = view_at(16, 700, 16);
    CHECK(mtr_cubes_view(cubes, world, &above, &seen) == MTR_OK && seen.walked == 0 && seen.missing_total == 0);
    mtr_cubes_destroy(cubes);
    mtr_context_destroy(c);
    cv_world_destroy(world);
}

// ---- sets and nodes ---------------------------------------------------------------------------------

void test_sets() {
    mtr_context* c = mtr_context_create(0, 7);
    mtr_set* set = mtr_set_create(c, MTR_LODQUAD16, 0, 3);
    std::vector<mtr_mesh*> meshes;
    for (int64_t r = 0; r < 3; r++) {
        for (uint32_t k = 0; k < 2; k++) {
            const std::vector<uint32_t> quads(4 * 5, static_cast<uint32_t>(r * 10) + k);
            const int64_t key[3] = {r, 0, 0};
            const int64_t corner[3] = {r * 256, 0, 0};
            meshes.push_back(mtr_set_add(set, key, corner, quads.data(), 20, nullptr, 0));
        }
    }
    const int64_t origin[3] = {512, 0, 0};
    const double eye[3] = {600, 0, 0};
    CHECK(mtr_set_list(set, meshes.data(), 6, eye) == MTR_OK);
    reset_draws();
    CHECK(mtr_set_draw(set, origin) == MTR_OK);
    CHECK((drawn_tags() == std::vector<uint32_t>{20, 21, 10, 11, 0, 1}) && fake.calls == 3);
    CHECK(fake.draws[2].origin[0] == -256 && fake.draws[2].origin[3] == -2);
    check_state_left();
    // Growing moves listed meshes to another place in another buffer.
    const std::vector<uint32_t> large(size_t{4} * 40000, 99);
    const int64_t first_key[3] = {0, 0, 0};
    mtr_mesh* grower = mtr_set_add(set, first_key, first_key, large.data(), 4 * 40000, nullptr, 0);
    reset_draws();
    CHECK(mtr_set_draw(set, origin) == MTR_OK);
    CHECK((drawn_tags() == std::vector<uint32_t>{20, 21, 10, 11, 0, 1}));
    CHECK(mtr_mesh_remove(grower) == MTR_OK);
    // A mesh removed after it was listed.
    CHECK(mtr_mesh_remove(meshes[2]) == MTR_OK);
    reset_draws();
    CHECK(mtr_set_draw(set, origin) == MTR_OK && drawn_tags().size() == 5);
    reset_draws();
    CHECK(mtr_mesh_draw(meshes[5], origin) == MTR_OK && (drawn_tags() == std::vector<uint32_t>{21}));
    mtr_set_stats s;
    CHECK(mtr_set_stats_of(set, &s) == MTR_OK && s.meshes == 5 && s.regions == 3 && s.draws == 9 && s.commands == 17);
    mtr_set_destroy(set);

    // Vertices with indices of their own.
    set = mtr_set_create(c, MTR_COMPACT20, 4, 2);
    const std::vector<uint32_t> vertices(5 * 6, 77);
    const uint32_t indices[9] = {0, 1, 2, 3, 4, 5, 0, 2, 4};
    const int64_t zero[3] = {0, 0, 0};
    mtr_mesh* m = mtr_set_add(set, zero, zero, vertices.data(), 6, indices, 9);
    CHECK(m != nullptr && mtr_set_add(set, zero, zero, vertices.data(), 6, nullptr, 0) == nullptr);
    int64_t info[6];
    CHECK(mtr_mesh_info(m, info) == MTR_OK);
    const std::vector<unsigned char>& stored = fake.buffers.at(static_cast<unsigned>(info[3]));
    CHECK(std::memcmp(stored.data() + info[1] * 4, indices, sizeof indices) == 0);
    reset_draws();
    CHECK(mtr_mesh_draw(m, zero) == MTR_OK && fake.draws.size() == 1 && fake.draws[0].count == 9);
    mtr_set_destroy(set);
    mtr_context_destroy(c);
}

struct NodeMesh {
    std::vector<uint32_t> quads;
    std::vector<uint32_t> water;
    cv_lod_mesh mesh{};
    NodeMesh(int32_t level, int64_t x, int quad_count, int water_count, uint32_t tag)
        : quads(static_cast<size_t>(quad_count) * 4, tag), water(static_cast<size_t>(water_count) * 4, tag + 1000) {
        mesh.level = level;
        mesh.cell_size = 1 << level;
        mesh.nx = x;
        mesh.origin[0] = x * (int64_t{32} << level);
        mesh.quads = reinterpret_cast<const uint8_t*>(quads.data());
        mesh.quad_count = quad_count;
        mesh.water = reinterpret_cast<const uint8_t*>(water.data());
        mesh.water_count = water_count;
        for (float& v : mesh.aabb_max) v = 32;
    }
};

int32_t show(mtr_nodes* nodes, const NodeMesh& m, int32_t snap) { return mtr_nodes_show(nodes, &m.mesh, snap); }

void test_nodes() {
    mtr_context* c = mtr_context_create(0, 7);
    mtr_nodes* nodes = mtr_nodes_create(c, 4.0F, 0.5F);
    CHECK(show(nodes, NodeMesh(2, 3, 5, 0, 1), 1) == MTR_OK);
    CHECK(show(nodes, NodeMesh(1, 1, 7, 2, 2), 1) == MTR_OK);
    CHECK(show(nodes, NodeMesh(1, 5, 4, 1, 3), 0) == MTR_OK);      // fades in
    CHECK(show(nodes, NodeMesh(1, -40, 4, 0, 4), 1) == MTR_OK);    // behind
    CHECK(show(nodes, NodeMesh(3, 2, 40000, 0, 5), 1) == MTR_OK);  // more than one draw
    const mtr_view v = view_at(-10, 16, 16);
    CHECK(mtr_nodes_view(nodes, v.view_projection, v.origin, 0.1F, 1) == 4);
    reset_draws();
    CHECK(mtr_nodes_draw_solid(nodes, MTR_NODES_TERRAIN) == MTR_OK);
    CHECK((drawn_tags() == std::vector<uint32_t>{2, 1, 5, 5, 5}));  // nearest first
    CHECK(fake.calls == (fake.version >= 43 ? 1 : 5));
    CHECK(fake.draws[0].count == 42 && fake.draws[0].origin[0] == 64 + 64 && fake.draws[0].origin[3] == -5);
    CHECK(fake.draws[1].origin[0] == 384 + 64 && fake.draws[1].origin[3] == -6);
    CHECK(fake.draws[4].count == (40000 - 32768) * 6 && fake.draws[4].origin[3] == -7);
    check_state_left();
    CHECK(fake.generic[0] == 0 && fake.generic[3] == 1);
    reset_draws();
    CHECK(mtr_nodes_draw_fading(nodes, MTR_NODES_TERRAIN, 3) == MTR_OK);
    CHECK(fake.draws.size() == 1 && fake.draws[0].first[0] == 3 && std::fabs(fake.draws[0].fade - 0.4F) < 1e-6F);
    CHECK(fake.draws[0].origin[0] == 320 + 64 && fake.fade == 1);
    check_state_left();
    CHECK(fake.generic[0] == 0 && fake.generic[3] == 1);
    reset_draws();
    CHECK(mtr_nodes_draw_solid(nodes, MTR_NODES_WATER) == MTR_OK && (drawn_tags() == std::vector<uint32_t>{1002}));

    // Replaced in place: the fade goes on. Hidden: drawn until its hold is over, then freed.
    CHECK(show(nodes, NodeMesh(1, 5, 2, 0, 6), 0) == MTR_OK);
    CHECK(mtr_nodes_hide(nodes, 2, 3, 0, 0) == MTR_OK && mtr_nodes_hide(nodes, 9, 9, 9, 9) == MTR_OK);
    CHECK(mtr_nodes_view(nodes, v.view_projection, v.origin, 0.3F, 1) == 4);
    reset_draws();
    mtr_nodes_draw_solid(nodes, MTR_NODES_TERRAIN);
    CHECK((drawn_tags() == std::vector<uint32_t>{2, 6, 1, 5, 5, 5}));  // faded in by now
    CHECK(mtr_nodes_view(nodes, v.view_projection, v.origin, 0.3F, 1) == 4);
    CHECK(mtr_nodes_view(nodes, v.view_projection, v.origin, 0.3F, 1) == 3);
    mtr_nodes_stats s;
    CHECK(mtr_nodes_stats_of(nodes, &s) == MTR_OK && s.nodes == 4 && s.drawn == 3 && s.culled == 1 && s.uploads == 6);
    CHECK(s.used_bytes == (7 + 2 + 2 + 4 + 40000) * 16 && s.per_level[1] == 3 && s.per_level[3] == 1);
    CHECK(mtr_nodes_clear(nodes) == MTR_OK && mtr_nodes_draw_solid(nodes, MTR_NODES_TERRAIN) == MTR_OK);
    int64_t bytes[2];
    mtr_context_bytes(c, bytes);
    CHECK(bytes[0] == 0);
    mtr_nodes_destroy(nodes);
    mtr_context_destroy(c);
}

void test_arguments() {
    CHECK(mtr_abi_version() == MTR_ABI_VERSION);
    // The layouts the Java binding writes and reads.
    CHECK(sizeof(mtr_cubes_desc) == 32 && sizeof(mtr_view) == 120 && sizeof(mtr_visible) == 40);
    CHECK(sizeof(mtr_cubes_stats) == 168 && offsetof(mtr_cubes_stats, gpu_frame) == 144);
    CHECK(sizeof(mtr_set_stats) == 48 && sizeof(mtr_nodes_stats) == 112);
    CHECK(mtr_context_create(0, 99) == nullptr && std::strlen(mtr_last_error()) > 0);
    CHECK(mtr_cubes_create(nullptr, nullptr) == nullptr && mtr_nodes_create(nullptr, 1, 1) == nullptr);
    CHECK(mtr_cubes_accept(nullptr, nullptr, 0) == MTR_ERR_ARG && mtr_mesh_remove(nullptr) == MTR_ERR_ARG);
    mtr_cubes_destroy(nullptr);
    mtr_nodes_destroy(nullptr);
    mtr_set_destroy(nullptr);
    mtr_context_destroy(nullptr);
}

}  // namespace

int main() {
    test_allocator();
    test_arguments();
    test_dry();
    test_ready_columns();
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    mgs_guard(1);
    test_cubes();
    test_growth_and_origin();
    test_walk_and_proxies();
    test_sets();
    test_nodes();
    fake.version = 43;
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    test_nodes();
    CHECK(mgs_checked() > 100);
    const std::string leaks = mgs_report();
    if (!leaks.empty()) std::fprintf(stderr, "%s\n", leaks.c_str());
    CHECK(leaks.empty());
    CHECK(fake.buffers.empty());  // everything given back
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("terrain: ok");
    return 0;
}
