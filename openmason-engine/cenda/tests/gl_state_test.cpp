// The GL state guard (mgs_*, OpenMason #145) over a fake GL that keeps the state a real one would: what a
// pass leaves is named, what it declares is not, and with the guard off nothing is read. Plain CHECKs.

#include "cenda/render.h"
#include "mason/gl_state.h"
#include "render/gl_guard.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>

namespace gl = cenda::gl;
using mason::SplitGuard;
using mason::StateGuard;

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

using Enum = gl::GLenum;
using Key = std::pair<Enum, int>;  // binding name, and its unit or index

struct Fake {
    std::map<Enum, int> value;
    std::map<Enum, bool> enabled;
    std::map<Key, int> bound;
    int viewport[4] = {0, 0, 64, 64};
    unsigned char depth_mask = 1;
    unsigned char color_mask[4] = {1, 1, 1, 1};
    float offset[2] = {0.0F, 0.0F};
    int active = 0;
    int reads = 0;
} fake;

bool of_unit(Enum name) {
    return name == gl::TEXTURE_BINDING_2D || name == gl::TEXTURE_BINDING_2D_ARRAY || name == gl::TEXTURE_BINDING_3D
           || name == gl::TEXTURE_BINDING_BUFFER || name == gl::SAMPLER_BINDING;
}

void CENDA_GLAPI fk_get_integerv(Enum name, int* out) {
    fake.reads++;
    if (name == 0x821B) {
        *out = 4;
    } else if (name == 0x821C) {
        *out = 3;
    } else if (name == gl::VIEWPORT) {
        std::memcpy(out, fake.viewport, sizeof(fake.viewport));
    } else if (name == gl::ACTIVE_TEXTURE) {
        *out = fake.active + static_cast<int>(gl::TEXTURE0);
    } else if (of_unit(name)) {
        *out = fake.bound[{name, fake.active}];
    } else {
        *out = fake.value[name];
    }
}
void CENDA_GLAPI fk_get_integeri_v(Enum name, unsigned index, int* out) {
    fake.reads++;
    *out = fake.bound[{name, static_cast<int>(index)}];
}
unsigned char CENDA_GLAPI fk_is_enabled(Enum cap) {
    fake.reads++;
    return fake.enabled[cap] ? 1 : 0;
}
void CENDA_GLAPI fk_get_booleanv(Enum name, unsigned char* out) {
    fake.reads++;
    if (name == gl::DEPTH_WRITEMASK) *out = fake.depth_mask;
    if (name == gl::COLOR_WRITEMASK) std::memcpy(out, fake.color_mask, 4);
}
void CENDA_GLAPI fk_get_floatv(Enum name, float* out) {
    fake.reads++;
    *out = fake.offset[name == gl::POLYGON_OFFSET_UNITS ? 1 : 0];
}
void CENDA_GLAPI fk_enable(Enum cap) { fake.enabled[cap] = true; }
void CENDA_GLAPI fk_disable(Enum cap) { fake.enabled[cap] = false; }
void CENDA_GLAPI fk_depth_mask(unsigned char flag) { fake.depth_mask = flag; }
void CENDA_GLAPI fk_use_program(unsigned program) { fake.value[gl::CURRENT_PROGRAM] = static_cast<int>(program); }
void CENDA_GLAPI fk_bind_vertex_array(unsigned vao) { fake.value[gl::VERTEX_ARRAY_BINDING] = static_cast<int>(vao); }
void CENDA_GLAPI fk_active_texture(Enum unit) { fake.active = static_cast<int>(unit - gl::TEXTURE0); }
void CENDA_GLAPI fk_bind_texture(Enum, unsigned texture) {
    fake.bound[{gl::TEXTURE_BINDING_2D, fake.active}] = static_cast<int>(texture);
}
void CENDA_GLAPI fk_bind_sampler(unsigned unit, unsigned sampler) {
    fake.bound[{gl::SAMPLER_BINDING, static_cast<int>(unit)}] = static_cast<int>(sampler);
}
void CENDA_GLAPI fk_blend_func(Enum sc, Enum dc, Enum sa, Enum da) {
    fake.value[gl::BLEND_SRC_RGB] = static_cast<int>(sc);
    fake.value[gl::BLEND_DST_RGB] = static_cast<int>(dc);
    fake.value[gl::BLEND_SRC_ALPHA] = static_cast<int>(sa);
    fake.value[gl::BLEND_DST_ALPHA] = static_cast<int>(da);
}
Enum binding_of(Enum target) {
    switch (target) {
        case gl::ARRAY_BUFFER: return gl::ARRAY_BUFFER_BINDING;
        case gl::UNIFORM_BUFFER: return gl::UNIFORM_BUFFER_BINDING;
        case gl::SHADER_STORAGE_BUFFER: return gl::SHADER_STORAGE_BUFFER_BINDING;
        default: return target;
    }
}
void CENDA_GLAPI fk_bind_buffer(Enum target, unsigned buffer) {
    fake.value[binding_of(target)] = static_cast<int>(buffer);
}
void CENDA_GLAPI fk_bind_buffer_base(Enum target, unsigned index, unsigned buffer) {
    fk_bind_buffer(target, buffer);
    fake.bound[{binding_of(target), static_cast<int>(index)}] = static_cast<int>(buffer);
}
void CENDA_GLAPI fk_unused() {}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> table = {
        {"glGetIntegerv", reinterpret_cast<cx_gl_proc>(&fk_get_integerv)},
        {"glGetIntegeri_v", reinterpret_cast<cx_gl_proc>(&fk_get_integeri_v)},
        {"glIsEnabled", reinterpret_cast<cx_gl_proc>(&fk_is_enabled)},
        {"glGetBooleanv", reinterpret_cast<cx_gl_proc>(&fk_get_booleanv)},
        {"glGetFloatv", reinterpret_cast<cx_gl_proc>(&fk_get_floatv)},
        {"glEnable", reinterpret_cast<cx_gl_proc>(&fk_enable)},
        {"glDisable", reinterpret_cast<cx_gl_proc>(&fk_disable)},
        {"glDepthMask", reinterpret_cast<cx_gl_proc>(&fk_depth_mask)},
        {"glUseProgram", reinterpret_cast<cx_gl_proc>(&fk_use_program)},
        {"glBindVertexArray", reinterpret_cast<cx_gl_proc>(&fk_bind_vertex_array)},
        {"glActiveTexture", reinterpret_cast<cx_gl_proc>(&fk_active_texture)},
        {"glBindTexture", reinterpret_cast<cx_gl_proc>(&fk_bind_texture)},
        {"glBindSampler", reinterpret_cast<cx_gl_proc>(&fk_bind_sampler)},
        {"glBlendFuncSeparate", reinterpret_cast<cx_gl_proc>(&fk_blend_func)},
        {"glBindBuffer", reinterpret_cast<cx_gl_proc>(&fk_bind_buffer)},
        {"glBindBufferBase", reinterpret_cast<cx_gl_proc>(&fk_bind_buffer_base)},
    };
    auto at = table.find(name);
    return at != table.end() ? at->second : &fk_unused;  // present, never called here
}

// A host in the middle of its frame: nothing a pass may assume to be 0.
void host_state() {
    fake = Fake{};
    fk_use_program(11);
    fk_bind_vertex_array(12);
    fk_active_texture(gl::TEXTURE0 + 5);
    fk_bind_texture(gl::TEXTURE_2D, 13);
    fk_bind_buffer(gl::ARRAY_BUFFER, 14);
    fk_bind_buffer_base(gl::UNIFORM_BUFFER, 1, 15);
    fk_bind_sampler(2, 16);
    fk_blend_func(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA, gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
    fk_enable(gl::DEPTH_TEST);
    mgs_report();
}

std::string report() { return mgs_report(); }

bool reports(const std::string& text, const char* item) {
    if (text.find(item) != std::string::npos) return true;
    std::fprintf(stderr, "not named: '%s' in '%s'\n", item, text.c_str());
    return false;
}

// ---- tests --------------------------------------------------------------------------------------

void test_off_reads_nothing() {
    host_state();
    const int64_t checked = mgs_checked();
    fake.reads = 0;
    {
        const StateGuard guard("off");
        fk_enable(gl::BLEND);
        SplitGuard split;
        split.begin("off too").leaves_unit(1);
        CHECK(split.open());
        split.end();
        CHECK(!split.open());
    }
    CHECK(fake.reads == 0 && mgs_checked() == checked && report().empty());
}

void test_clean_pass() {
    host_state();
    const int64_t checked = mgs_checked();
    {
        const StateGuard guard("clean");
        fk_use_program(20);
        fk_enable(gl::BLEND);
        fk_bind_sampler(2, 0);
        fk_bind_sampler(2, 16);
        fk_disable(gl::BLEND);
        fk_use_program(11);
    }
    CHECK(mgs_checked() == checked + 1 && report().empty());
    CHECK(fake.active == 5 && fake.value[gl::CURRENT_PROGRAM] == 11);  // the guard itself moved nothing
}

void test_leaks_are_named() {
    host_state();
    {
        const StateGuard guard("careless");
        fk_bind_sampler(1, 3);
        fk_enable(gl::BLEND);
        fk_blend_func(gl::ONE, gl::ONE, gl::ONE, gl::ONE);
        fk_bind_buffer(gl::COPY_WRITE_BUFFER, 21);
        fk_bind_buffer_base(gl::SHADER_STORAGE_BUFFER, 4, 22);
        fk_active_texture(gl::TEXTURE0 + 7);
        fk_bind_texture(gl::TEXTURE_2D, 23);
        fk_use_program(24);
        fk_bind_vertex_array(0);
        fk_depth_mask(0);
        fake.viewport[2] = 128;
        fake.color_mask[3] = 0;
    }
    const std::string text = report();
    CHECK(text.rfind("careless: ", 0) == 0);
    for (const char* item :
         {"sampler on unit 1 was 0, is 3", "blending was 0, is 1", "blend func", "copy write buffer was 0, is 21",
          "storage buffer was 0, is 22", "storage buffer at binding 4 was 0, is 22", "2D texture on unit 7 was 0, is 23",
          "program was 11, is 24", "vertex array was 12, is 0", "active texture unit was 5, is 7",
          "depth writes was 1, is 0", "viewport was 0 0 64 64, is 0 0 128 64", "colour mask was 1 1 1 1, is 1 1 1 0"}) {
        CHECK(reports(text, item));
    }
    CHECK(text.find("array buffer was") == std::string::npos && text.find("unit 5 ") == std::string::npos);
    CHECK(report().empty());  // told once
}

void test_resets() {
    auto end_at_zero = [] {
        fk_use_program(0);
        fk_bind_vertex_array(0);
        fk_bind_buffer(gl::ARRAY_BUFFER, 0);
        fk_bind_texture(gl::TEXTURE_2D, 0);
        fk_active_texture(gl::TEXTURE0);
        fk_bind_sampler(2, 0);
        fk_bind_buffer_base(gl::UNIFORM_BUFFER, 1, 0);
        fk_disable(gl::DEPTH_TEST);
        fk_depth_mask(0);
        fk_disable(gl::BLEND);
    };
    host_state();
    fk_enable(gl::BLEND);
    {
        const StateGuard guard("resets", mason::kResetsObjects | mason::kResetsTextures | mason::kResetsIndexed
                                             | mason::kResetsDepth | mason::kResetsBlend);
        end_at_zero();
    }
    CHECK(report().empty());

    // Undeclared, the same is a leak; declared, another value than 0 still is.
    host_state();
    {
        StateGuard guard("one unit", mason::kResetsObjects | mason::kResetsIndexed | mason::kResetsDepth);
        guard.resets_unit(5);
        end_at_zero();
        fk_use_program(9);
    }
    const std::string text = report();
    CHECK(text == "one unit: program was 11, is 9; sampler on unit 2 was 16, is 0");

    host_state();
    {
        const StateGuard guard("blend off", mason::kResetsBlend);
        fk_enable(gl::BLEND);
        fk_blend_func(gl::ONE, gl::ONE, gl::ONE, gl::ONE);
        fk_disable(gl::BLEND);
    }
    CHECK(reports(report(), "blend func"));  // the switch alone is covered
}

void test_leaves() {
    host_state();
    {
        StateGuard guard("binds", 0, mason::kLeavesProgram | mason::kLeavesViewport);
        guard.leaves_unit(6).leaves_uniform_buffer(3);
        fk_use_program(30);
        fake.viewport[0] = 8;
        fk_active_texture(gl::TEXTURE0 + 6);
        fk_bind_texture(gl::TEXTURE_2D, 31);
        fk_active_texture(gl::TEXTURE0 + 5);
        fk_bind_buffer_base(gl::UNIFORM_BUFFER, 3, 32);
        fk_bind_buffer(gl::UNIFORM_BUFFER, 15);
    }
    CHECK(report().empty());
    {
        StateGuard guard("binds more");
        guard.leaves_unit(6).leaves_uniform_buffer(3);
        fk_bind_sampler(7, 33);
        fk_bind_buffer_base(gl::UNIFORM_BUFFER, 4, 34);
        fk_bind_buffer(gl::UNIFORM_BUFFER, 15);
    }
    CHECK(report() == "binds more: uniform buffer at binding 4 was 0, is 34; sampler on unit 7 was 0, is 33");
}

void test_split_pass() {
    host_state();
    SplitGuard pass;
    pass.begin("split", 0, mason::kLeavesHostDraws).checks_unit(3);
    // The host draws: its vertex array, buffers and textures are its own.
    fk_bind_vertex_array(40);
    fk_bind_buffer(gl::ARRAY_BUFFER, 41);
    fk_bind_buffer_base(gl::UNIFORM_BUFFER, 2, 42);
    fk_active_texture(gl::TEXTURE0 + 1);
    fk_bind_texture(gl::TEXTURE_2D, 43);
    fk_active_texture(gl::TEXTURE0 + 3);
    fk_bind_texture(gl::TEXTURE_2D, 44);
    fk_active_texture(gl::TEXTURE0 + 5);
    CHECK(report().empty());  // not before it ends
    pass.end();
    CHECK(report() == "split: 2D texture on unit 3 was 0, is 44");

    const int64_t checked = mgs_checked();
    {
        SplitGuard dropped;
        dropped.begin("dropped");
        fk_enable(gl::BLEND);
    }
    CHECK(mgs_checked() == checked && report().empty());  // its object went inside the pass
}

void test_nested_passes() {
    host_state();
    const int64_t checked = mgs_checked();
    {
        const StateGuard outer("outer");
        {
            const StateGuard inner("inner");
            fk_enable(gl::CULL_FACE);
        }
    }
    CHECK(mgs_checked() == checked + 2);
    CHECK(report() == "inner: face culling was 0 0 0 0, is 1 0 0 0\nouter: face culling was 0 0 0 0, is 1 0 0 0");
}

void test_unread_findings_stop() {
    host_state();
    for (int i = 0; i < 5000; i++) {
        const StateGuard guard("every frame");
        fk_use_program(static_cast<unsigned>(100 + i));
    }
    const std::string text = report();
    CHECK(text.size() > 1000 && text.size() < 128 * 1024);
}

}  // namespace

int main() {
    CHECK(mgs_abi_version() == MGS_ABI_VERSION);
    CHECK(mgs_guard(1) == 0);
    { const StateGuard no_gl("no GL yet"); }
    CHECK(mgs_checked() == 0 && report().empty());
    mgs_guard(0);
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    test_off_reads_nothing();
    mgs_guard(1);
    test_clean_pass();
    test_leaks_are_named();
    test_resets();
    test_leaves();
    test_split_pass();
    test_nested_passes();
    test_unread_findings_stop();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("gl_state: ok");
    return 0;
}
