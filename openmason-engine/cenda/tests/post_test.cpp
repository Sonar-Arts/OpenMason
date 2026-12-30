// Mason post chain (mpo_*, OpenMason #219). The camera maths against numbers recorded from the Java renderer
// (fixtures/post/cameras.txt), bit for bit; targets and the order of a frame over a fake GL. What the chain draws was
// compared with the Java pipeline it replaced, and PostStackGlTest draws it on a real context. Plain CHECKs.

#include "cenda/render.h"
#include "mason/gl_state.h"
#include "mason/post.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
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

// ---- the camera -------------------------------------------------------------------------------------------------------

float next_float(std::istream& in) {
    uint32_t bits = 0;
    in >> std::hex >> bits >> std::dec;
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof v);
    return v;
}

double next_double(std::istream& in) {
    uint64_t bits = 0;
    in >> std::hex >> bits >> std::dec;
    double v = 0.0;
    std::memcpy(&v, &bits, sizeof v);
    return v;
}

bool matches(std::istream& in, const float m[16]) {
    bool same = true;
    for (int i = 0; i < 16; i++) {
        const float recorded = next_float(in);
        same = same && std::memcmp(&recorded, &m[i], sizeof recorded) == 0;
    }
    return same;
}

void test_recorded_cameras() {
    std::ifstream file(MASON_POST_FIXTURES "/cameras.txt");
    CHECK(file.good());
    int lenses = 0, reprojections = 0;
    std::string word;
    for (std::string line; std::getline(file, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        in >> word;
        if (word == "lens") {
            mpo_lens lens{};
            in >> lens.width >> lens.height;
            lens.fov_deg = next_float(in);
            lens.far_plane = next_float(in);
            lens.jitter[0] = next_float(in);
            lens.jitter[1] = next_float(in);
            in >> word;
            float still[16], jittered[16];
            CHECK(mpo_projection(&lens, still, jittered) == MPO_OK);
            CHECK(next_float(in) == lens.fov_deg);
            CHECK(matches(in, still));
            CHECK(matches(in, jittered));
            lenses++;
        } else {
            mpo_camera cameras[2]{};
            for (mpo_camera& c : cameras) {
                for (float& v : c.projection) v = next_float(in);
                for (float& v : c.view) v = next_float(in);
                for (double& v : c.origin) v = next_double(in);
            }
            int32_t has = 0;
            in >> word >> has;
            float m[16] = {};
            CHECK(mpo_reprojection(&cameras[0], &cameras[1], m) == has);
            if (has != 0) CHECK(matches(in, m));
            reprojections++;
        }
    }
    CHECK(lenses == 60 && reprojections == 150);
    CHECK(mpo_projection(nullptr, nullptr, nullptr) == MPO_ERR_ARG);
    CHECK(mpo_reprojection(nullptr, nullptr, nullptr) == 0);
}

// ---- the fake GL ------------------------------------------------------------------------------------------------------

struct Fake {
    std::vector<std::string> log;  // what a frame does that the order matters of
    std::map<unsigned, bool> on;
    std::map<std::string, float> values;  // the last value of a uniform, by name
    std::vector<std::string> names{""};
    unsigned next = 1, draw = 0, read = 0, program = 0, array = 0;
    int unit = 0, textures[32] = {}, viewport[4] = {}, depth_func = 0x0207;
    unsigned char depth_writes = 1;
    int alive = 0, storage[2] = {};
    bool incomplete = false, refuse_depth = false, error = false;
} fake;

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++, fake.alive++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_delete(int n, const unsigned* ids) {
    for (int i = 0; i < n; i++) {
        if (ids[i] == fake.draw) fake.draw = 0;
        if (ids[i] == fake.read) fake.read = 0;
        fake.alive--;
    }
}
void FAKE_GLAPI fk_bind_framebuffer(unsigned target, unsigned id) {
    if (target != 0x8CA8) fake.draw = id;
    if (target != 0x8CA9) fake.read = id;
}
unsigned FAKE_GLAPI fk_status(unsigned) { return fake.incomplete ? 0x8CD6u : 0x8CD5u; }
unsigned FAKE_GLAPI fk_create(unsigned) { return fake.next++; }
unsigned FAKE_GLAPI fk_create_program() { return fake.next++; }
void FAKE_GLAPI fk_ok(unsigned, unsigned, int* out) { *out = 1; }
int FAKE_GLAPI fk_location(unsigned, const char* name) {
    for (size_t i = 1; i < fake.names.size(); i++) {
        if (fake.names[i] == name) return static_cast<int>(i);
    }
    fake.names.emplace_back(name);
    return static_cast<int>(fake.names.size()) - 1;
}
void FAKE_GLAPI fk_1i(int at, int v) { fake.values[fake.names[static_cast<size_t>(at)]] = static_cast<float>(v); }
void FAKE_GLAPI fk_1f(int at, float v) { fake.values[fake.names[static_cast<size_t>(at)]] = v; }
void FAKE_GLAPI fk_enable(unsigned what) { fake.on[what] = true; }
void FAKE_GLAPI fk_disable(unsigned what) { fake.on[what] = false; }
unsigned char FAKE_GLAPI fk_is_enabled(unsigned what) { return fake.on[what] ? 1 : 0; }
void FAKE_GLAPI fk_depth_func(unsigned f) { fake.depth_func = static_cast<int>(f); }
void FAKE_GLAPI fk_depth_mask(unsigned char on) { fake.depth_writes = on; }
void FAKE_GLAPI fk_get_booleanv(unsigned name, unsigned char* out) {
    if (name == 0x0B72) *out = fake.depth_writes;
    if (name == 0x0C23) std::memset(out, 1, 4);
}
void FAKE_GLAPI fk_use(unsigned program) { fake.program = program; }
void FAKE_GLAPI fk_array(unsigned array) { fake.array = array; }
void FAKE_GLAPI fk_active(unsigned unit) { fake.unit = static_cast<int>(unit) - 0x84C0; }
void FAKE_GLAPI fk_texture(unsigned target, unsigned id) {
    if (target == 0x0DE1 && fake.unit < 32) fake.textures[fake.unit] = static_cast<int>(id);
}
void FAKE_GLAPI fk_storage(unsigned, int, int format, int w, int h, int, unsigned, unsigned, const void*) {
    if (format == 0x8C3A) fake.storage[0] = w * 10000 + h;
    if (format == 0x81A6) fake.storage[1] = w * 10000 + h;
}
void FAKE_GLAPI fk_viewport(int x, int y, int w, int h) {
    const int v[4] = {x, y, w, h};
    std::memcpy(fake.viewport, v, sizeof v);
}
void FAKE_GLAPI fk_get_integerv(unsigned name, int* out) {
    *out = 0;
    if (name == 0x821B || name == 0x821C) *out = 3;
    if (name == 0x0B74) *out = fake.depth_func;
    if (name == 0x84E0) *out = 0x84C0 + fake.unit;
    if (name == 0x8069 && fake.unit < 32) *out = fake.textures[fake.unit];
    if (name == 0x8B8D) *out = static_cast<int>(fake.program);
    if (name == 0x85B5) *out = static_cast<int>(fake.array);
    if (name == 0x8CA6) *out = static_cast<int>(fake.draw);
    if (name == 0x8CAA) *out = static_cast<int>(fake.read);
    if (name == 0x0BA2) std::memcpy(out, fake.viewport, sizeof fake.viewport);
}
void FAKE_GLAPI fk_clear(unsigned mask) { fake.log.push_back("clear " + std::to_string(mask)); }
void FAKE_GLAPI fk_draw(unsigned, int, int count) {
    CHECK(count == 3 && fake.array != 0);
    fake.log.push_back(fake.draw == 0 ? "draw screen" : "draw");
}
void FAKE_GLAPI fk_blit(int, int, int w, int h, int, int, int, int, unsigned mask, unsigned) {
    CHECK(fake.draw == 0 && fake.read != 0 && mask == 0x100);
    fake.log.push_back("depth " + std::to_string(w) + "x" + std::to_string(h));
    fake.error = fake.refuse_depth;
}
unsigned FAKE_GLAPI fk_error() {
    const bool was = fake.error;
    fake.error = false;
    return was ? 0x0502u : 0u;
}
void FAKE_GLAPI fk_nothing() {}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> table = {
        {"glGenFramebuffers", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glDeleteFramebuffers", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glGenTextures", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glDeleteTextures", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glGenVertexArrays", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glDeleteVertexArrays", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glGenBuffers", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glDeleteBuffers", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glBindFramebuffer", reinterpret_cast<cx_gl_proc>(&fk_bind_framebuffer)},
        {"glCheckFramebufferStatus", reinterpret_cast<cx_gl_proc>(&fk_status)},
        {"glCreateShader", reinterpret_cast<cx_gl_proc>(&fk_create)},
        {"glCreateProgram", reinterpret_cast<cx_gl_proc>(&fk_create_program)},
        {"glGetShaderiv", reinterpret_cast<cx_gl_proc>(&fk_ok)},
        {"glGetProgramiv", reinterpret_cast<cx_gl_proc>(&fk_ok)},
        {"glGetUniformLocation", reinterpret_cast<cx_gl_proc>(&fk_location)},
        {"glUniform1i", reinterpret_cast<cx_gl_proc>(&fk_1i)},
        {"glUniform1f", reinterpret_cast<cx_gl_proc>(&fk_1f)},
        {"glEnable", reinterpret_cast<cx_gl_proc>(&fk_enable)},
        {"glDisable", reinterpret_cast<cx_gl_proc>(&fk_disable)},
        {"glIsEnabled", reinterpret_cast<cx_gl_proc>(&fk_is_enabled)},
        {"glDepthFunc", reinterpret_cast<cx_gl_proc>(&fk_depth_func)},
        {"glDepthMask", reinterpret_cast<cx_gl_proc>(&fk_depth_mask)},
        {"glGetBooleanv", reinterpret_cast<cx_gl_proc>(&fk_get_booleanv)},
        {"glUseProgram", reinterpret_cast<cx_gl_proc>(&fk_use)},
        {"glBindVertexArray", reinterpret_cast<cx_gl_proc>(&fk_array)},
        {"glActiveTexture", reinterpret_cast<cx_gl_proc>(&fk_active)},
        {"glBindTexture", reinterpret_cast<cx_gl_proc>(&fk_texture)},
        {"glTexImage2D", reinterpret_cast<cx_gl_proc>(&fk_storage)},
        {"glViewport", reinterpret_cast<cx_gl_proc>(&fk_viewport)},
        {"glGetIntegerv", reinterpret_cast<cx_gl_proc>(&fk_get_integerv)},
        {"glClear", reinterpret_cast<cx_gl_proc>(&fk_clear)},
        {"glDrawArrays", reinterpret_cast<cx_gl_proc>(&fk_draw)},
        {"glBlitFramebuffer", reinterpret_cast<cx_gl_proc>(&fk_blit)},
        {"glGetError", reinterpret_cast<cx_gl_proc>(&fk_error)},
    };
    if (std::strcmp(name, "glGetStringi") == 0) return nullptr;
    const auto at = table.find(name);
    return at != table.end() ? at->second : reinterpret_cast<cx_gl_proc>(&fk_nothing);
}

// ---- targets and the chain --------------------------------------------------------------------------------------------

void test_targets() {
    CHECK(mpo_target_create(4, 4, 0x8058, 0) == nullptr && std::strstr(mpo_last_error(), "cx_gl_load") != nullptr);
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    fake.draw = 77, fake.textures[0] = 78;
    mpo_target* target = mpo_target_create(0, 20, 0x8C3A, 1);
    CHECK(target != nullptr && fake.draw == 77 && fake.textures[0] == 78);
    mpo_target_state s{};
    CHECK(mpo_target_get(target, &s) == MPO_OK && s.width == 1 && s.height == 20);
    CHECK(s.framebuffer != 0 && s.color != 0 && s.depth != 0);
    CHECK(mpo_target_resize(target, 1, 20) == MPO_OK && mpo_target_resize(target, 0, 9) == MPO_OK);
    mpo_target_state same{};
    CHECK(mpo_target_get(target, &same) == MPO_OK && same.framebuffer == s.framebuffer);
    CHECK(mpo_target_resize(target, 30, 40) == MPO_OK && fake.storage[0] == 300040 && fake.storage[1] == 300040);
    CHECK(mpo_target_get(target, &s) == MPO_OK && s.framebuffer != same.framebuffer && fake.alive == 3);
    mpo_target_bind(target);
    CHECK(fake.draw == s.framebuffer && fake.read == s.framebuffer && fake.viewport[2] == 30 && fake.viewport[3] == 40);
    mpo_target_destroy(target);
    mpo_target_destroy(nullptr);
    CHECK(fake.alive == 0);
    target = mpo_target_create(5, 5, 0x8058, 0);
    CHECK(mpo_target_get(target, &s) == MPO_OK && s.depth == 0);
    mpo_target_destroy(target);
    fake.incomplete = true;
    CHECK(mpo_target_create(5, 5, 0x8058, 0) == nullptr && std::strstr(mpo_last_error(), "incomplete") != nullptr);
    fake.incomplete = false;
    CHECK(fake.alive == 0 && mpo_target_get(nullptr, &s) == MPO_ERR_ARG && mpo_target_resize(nullptr, 1, 1) == MPO_ERR_ARG);
}

mpo_frame a_frame(double origin) {
    mpo_frame f{};
    mpo_lens lens{100, 50, 70.0f, 500.0f, {0.0f, 0.0f}};
    CHECK(mpo_projection(&lens, f.camera.projection, f.projection) == MPO_OK);
    for (int i = 0; i < 16; i += 5) f.camera.view[i] = f.view[i] = 1.0f;
    f.camera.origin[0] = origin;
    f.sun_direction[2] = -1.0f;
    f.exposure = 1.0f;
    f.has_camera = 1;
    return f;
}

// One frame; whether TAA had a past to work with.
bool with_history(mpo_chain* chain, const mpo_frame& f) {
    CHECK(mpo_begin_frame(chain) == MPO_OK);
    CHECK(mpo_end_frame(chain, &f) == MPO_OK);
    return fake.values["historyValid"] == 1.0f;
}

void test_chain() {
    mpo_sources sources{};
    const char* text = "#version 330 core\nvoid main() {}\n";
    CHECK(mpo_create(100, 50, nullptr) == nullptr);
    CHECK(mpo_create(100, 50, &sources) == nullptr && std::strlen(mpo_last_error()) > 0 && fake.alive == 0);
    sources.post = {text, text, text, text, text, text, text, text, text, text, text, text, text, text, text};
    sources.god_rays_occlusion = sources.god_rays_blur = text;
    mpo_chain* chain = mpo_create(100, 50, &sources);
    CHECK(chain != nullptr);
    if (chain == nullptr) return;
    mpo_target_state scene{};
    CHECK(mpo_target_get(mpo_scene(chain), &scene) == MPO_OK && scene.width == 100 && scene.depth != 0);

    // The order of a frame, and what it leaves.
    mgs_guard(1);
    CHECK(mpo_begin_frame(chain) == MPO_OK);
    CHECK(fake.draw == scene.framebuffer && fake.read == scene.framebuffer && fake.viewport[2] == 100);
    fake.on[0x0BE2] = true;
    fake.unit = 5;
    fake.program = 9;
    mpo_frame f = a_frame(0);
    f.god_rays = 0.5f;
    CHECK(mpo_end_frame(chain, &f) == MPO_OK);
    CHECK((fake.log == std::vector<std::string>{"clear 16640", "draw", "draw", "depth 100x50", "draw screen"}));
    CHECK(fake.draw == 0 && fake.read == 0 && fake.viewport[2] == 100 && fake.viewport[3] == 50);
    CHECK(fake.on[0x0B71] && !fake.on[0x0BE2] && fake.depth_func == 0x0201 && fake.depth_writes == 1);
    CHECK(fake.program == 0 && fake.array == 0 && fake.unit == 0 && fake.textures[0] == 0);
    mgs_guard(0);
    const std::string left = mgs_report();
    CHECK(left.empty());
    if (!left.empty()) std::fprintf(stderr, "%s\n", left.c_str());

    // Without rays; and a driver that refuses the depth says so once.
    fake.log.clear();
    f.god_rays = 0.0f;
    CHECK(mpo_begin_frame(chain) == MPO_OK && mpo_end_frame(chain, &f) == MPO_OK);
    CHECK((fake.log == std::vector<std::string>{"clear 16640", "depth 100x50", "draw screen"}));
    mpo_chain* other = mpo_create(100, 50, &sources);
    fake.refuse_depth = true;
    CHECK(mpo_end_frame(other, &f) == 1);
    fake.log.clear();
    CHECK(mpo_end_frame(other, &f) == MPO_OK && fake.log.size() == 1);
    fake.refuse_depth = false;
    mpo_destroy(other);

    // TAA's past: none at first, after a cut, without a camera before, after a resize and when asked.
    float jitter[2] = {1.0f, 1.0f};
    CHECK(mpo_jitter(chain, jitter) == MPO_OK && jitter[0] == 0.0f && jitter[1] == 0.0f);
    cx_post_settings s{};
    CHECK(cx_post_get_settings(mpo_stack(chain), &s) == CX_OK);
    s.aa = CX_AA_TAA;
    CHECK(cx_post_set_settings(mpo_stack(chain), &s) == CX_OK);
    CHECK(mpo_jitter(chain, jitter) == MPO_OK && std::fabs(jitter[0]) <= 0.01f && jitter[1] != 0.0f);
    CHECK(!with_history(chain, a_frame(0)));
    CHECK(with_history(chain, a_frame(0)));
    CHECK(with_history(chain, a_frame(64)));
    CHECK(!with_history(chain, a_frame(64 + 192)));
    CHECK(with_history(chain, a_frame(64 + 192)));
    mpo_frame blind = a_frame(256);
    blind.has_camera = 0;
    CHECK(!with_history(chain, blind));
    CHECK(!with_history(chain, a_frame(256)));
    CHECK(with_history(chain, a_frame(256)));
    mpo_reset_history(chain);
    CHECK(!with_history(chain, a_frame(256)) && with_history(chain, a_frame(256)));
    CHECK(mpo_resize(chain, 0, 9) == MPO_OK && with_history(chain, a_frame(256)));
    CHECK(mpo_resize(chain, 60, 40) == MPO_OK && !with_history(chain, a_frame(256)));
    CHECK(fake.viewport[2] == 60);

    CHECK(mpo_begin_frame(nullptr) == MPO_ERR_ARG && mpo_end_frame(chain, nullptr) == MPO_ERR_ARG);
    CHECK(mpo_ambient_occlusion(chain, nullptr) == MPO_ERR_ARG && mpo_resize(nullptr, 1, 1) == MPO_ERR_ARG);
    CHECK(mpo_stack(nullptr) == nullptr && mpo_scene(nullptr) == nullptr);
    mpo_destroy(chain);
    mpo_destroy(nullptr);
    CHECK(fake.alive == 0);
}

}  // namespace

int main() {
    CHECK(mpo_abi_version() == MPO_ABI_VERSION);
    test_recorded_cameras();
    test_targets();
    test_chain();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("post: ok");
    return 0;
}
