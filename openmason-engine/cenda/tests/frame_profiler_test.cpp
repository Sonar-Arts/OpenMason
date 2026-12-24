// The Mason frame profiler (mfp_*) over a fake GL whose clock and statistics the test drives: what a
// window records, how scopes nest, which frame a cost lands in, and that it is inert outside a window.

#include "cenda/render.h"
#include "mason/profile.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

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

bool error_mentions(const char* text) { return std::strstr(mfp_last_error(), text) != nullptr; }

// ---- the fake GL: a GPU clock in ns, and a total per statistic -----------------------------------

struct Fake {
    uint64_t clock = 1000;
    int minor = 6;
    unsigned next = 1;
    int calls = 0;
    int live = 0;
    std::map<unsigned, uint64_t> results;
    std::map<unsigned, unsigned> target;          // query -> what it was first used for
    std::map<unsigned, uint64_t> work;            // total by statistic
    std::map<unsigned, unsigned> running;         // statistic -> query
    std::map<unsigned, uint64_t> running_from;    // statistic -> total when it began
} fake;

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    fake.calls++;
    fake.live += n;
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_delete(int n, const unsigned*) { fake.live -= n; }
// GL refuses a query object on another target than its first.
void use(unsigned id, unsigned target) { CHECK(fake.target.emplace(id, target).first->second == target); }
void FAKE_GLAPI fk_counter(unsigned id, unsigned target) {
    fake.calls++;
    use(id, target);
    fake.results[id] = fake.clock;
}
void FAKE_GLAPI fk_begin(unsigned target, unsigned id) {
    fake.calls++;
    use(id, target);
    CHECK(fake.running.count(target) == 0);  // GL forbids two queries of one kind at once
    fake.running[target] = id;
    fake.running_from[target] = fake.work[target];
}
void FAKE_GLAPI fk_end(unsigned target) {
    CHECK(fake.running.count(target) == 1);
    fake.results[fake.running[target]] = fake.work[target] - fake.running_from[target];
    fake.running.erase(target);
}
void FAKE_GLAPI fk_result(unsigned id, unsigned, unsigned long long* out) { *out = fake.results[id]; }
// GL 4.minor without extensions.
void FAKE_GLAPI fk_get_integerv(unsigned name, int* out) { *out = name == 0x821B ? 4 : name == 0x821C ? fake.minor : 0; }
void FAKE_GLAPI fk_unused() {}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> table = {
        {"glGenQueries", reinterpret_cast<cx_gl_proc>(&fk_gen)},
        {"glDeleteQueries", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glQueryCounter", reinterpret_cast<cx_gl_proc>(&fk_counter)},
        {"glBeginQuery", reinterpret_cast<cx_gl_proc>(&fk_begin)},
        {"glEndQuery", reinterpret_cast<cx_gl_proc>(&fk_end)},
        {"glGetQueryObjectui64v", reinterpret_cast<cx_gl_proc>(&fk_result)},
        {"glGetIntegerv", reinterpret_cast<cx_gl_proc>(&fk_get_integerv)},
    };
    auto at = table.find(name);
    return at != table.end() ? at->second : &fk_unused;
}

void gpu_ms(double ms) { fake.clock += static_cast<uint64_t>(ms * 1e6); }
void vertices(uint64_t n) { fake.work[0x82EE] += n; }

bool has(const std::string& text, const char* part) {
    if (text.find(part) != std::string::npos) return true;
    std::fprintf(stderr, "missing %s in %s\n", part, text.c_str());
    return false;
}

// ---- tests --------------------------------------------------------------------------------------

void test_needs_gl() {
    mfp_profiler* p = mfp_create();
    CHECK(mfp_start(p, MFP_TIME) == MFP_ERR_GL && error_mentions("cx_gl_load"));
    CHECK(mfp_frame(p) == MFP_OK);  // no window: nothing to do, no GL needed
    mfp_destroy(p);
}

void test_names() {
    mfp_profiler* p = mfp_create();
    CHECK(mfp_abi_version() == MFP_ABI_VERSION);
    CHECK(mfp_scope(p, "a") == 0 && mfp_scope(p, "b") == 1 && mfp_scope(p, "a") == 0);
    CHECK(mfp_counter(p, "a") == 0 && mfp_counter(p, "n") == 1);
    CHECK(mfp_scope(p, "") == MFP_ERR_ARG && mfp_scope(p, "say \"x\"") == MFP_ERR_ARG);
    CHECK(mfp_scope(p, std::string(64, 'x').c_str()) == MFP_ERR_ARG);
    CHECK(mfp_scope(nullptr, "a") == MFP_ERR_ARG && mfp_scope(p, nullptr) == MFP_ERR_ARG);
    CHECK(std::string(mfp_report(p)) == "{}");
    mfp_destroy(p);
    mfp_destroy(nullptr);
}

void test_inert_outside_a_window() {
    mfp_profiler* p = mfp_create();
    const int32_t a = mfp_scope(p, "a");
    fake.calls = 0;
    CHECK(mfp_frame(p) == MFP_OK && mfp_begin(p, a) == MFP_OK && mfp_end(p, a) == MFP_OK);
    CHECK(mfp_count(p, mfp_counter(p, "n"), 1) == MFP_OK && mfp_stop(p) == 0);
    CHECK(fake.calls == 0);
    mfp_destroy(p);
}

void test_times() {
    mfp_profiler* p = mfp_create();
    const int32_t world = mfp_scope(p, "world"), water = mfp_scope(p, "water"), hud = mfp_scope(p, "hud");
    const int32_t draws = mfp_counter(p, "draws");
    CHECK(mfp_start(p, 3) == MFP_ERR_ARG);
    CHECK(mfp_start(p, MFP_TIME) == MFP_OK && mfp_start(p, MFP_TIME) == MFP_ERR_STATE);
    CHECK(mfp_begin(p, world) == MFP_OK);  // before the first frame: ignored
    // Ten frames of 1 + 2 + 0.5 + 0.5 (idle) = 4 ms; frame 6 has a 10 ms water spike.
    for (int f = 0; f < 10; f++) {
        CHECK(mfp_frame(p) == MFP_OK);
        CHECK(mfp_begin(p, world) == MFP_OK);
        gpu_ms(1);
        CHECK(mfp_begin(p, water) == MFP_OK);
        gpu_ms(f == 6 ? 12 : 2);
        CHECK(mfp_end(p, world) == MFP_ERR_STATE && error_mentions("innermost"));
        CHECK(mfp_end(p, water) == MFP_OK && mfp_end(p, world) == MFP_OK);
        CHECK(mfp_begin(p, hud) == MFP_OK);
        gpu_ms(0.25);
        CHECK(mfp_end(p, hud) == MFP_OK && mfp_begin(p, hud) == MFP_OK);
        gpu_ms(0.25);
        if (f % 2 == 0) CHECK(mfp_end(p, hud) == MFP_OK);  // else the frame closes it
        gpu_ms(f % 2 == 0 ? 0.5 : 0);
        CHECK(mfp_count(p, draws, 3) == MFP_OK && mfp_count(p, draws, 4) == MFP_OK);
    }
    CHECK(mfp_stop(p) == 9);  // the last frame's length is unknown
    const std::string r = mfp_report(p);
    CHECK(has(r, "\"kind\":\"time\",\"frames\":9"));
    CHECK(has(r, "{\"name\":\"world\",\"parent\":null,\"calls\":1.0000"));
    CHECK(has(r, "{\"name\":\"water\",\"parent\":\"world\",\"calls\":1.0000"));
    CHECK(has(r, "{\"name\":\"hud\",\"parent\":null,\"calls\":2.0000"));
    CHECK(has(r, "\"gpu\":{\"mean\":3.1111,\"p50\":2.0000,\"p95\":12.0000,\"p99\":12.0000,\"max\":12.0000}"));
    CHECK(has(r, "\"counters\":[{\"name\":\"draws\",\"mean\":7.0000"));
    // The worst frame is the spike, with the scope to blame; gpu_ms adds the outermost scopes only.
    CHECK(has(r, "\"worst\":[{\"frame\":6,\"frame_ms\":14.0000"));
    CHECK(has(r, "\"gpu_ms\":13.5000"));
    CHECK(has(r, "\"busy_ms\":{\"mean\":"));
    CHECK(mfp_stop(p) == 0);  // idempotent: the report stays
    CHECK(std::string(mfp_report(p)) == r);

    // A second window starts clean.
    CHECK(mfp_start(p, MFP_TIME) == MFP_OK);
    for (int f = 0; f < 3; f++) {
        mfp_frame(p);
        gpu_ms(5);
    }
    CHECK(mfp_stop(p) == 2);
    CHECK(has(mfp_report(p), "\"frame_ms\":{\"mean\":5.0000"));
    CHECK(has(mfp_report(p), "\"scopes\":[]"));
    mfp_destroy(p);
    CHECK(fake.live == 0);
}

void test_work_goes_to_the_innermost_scope() {
    mfp_profiler* p = mfp_create();
    const int32_t outer = mfp_scope(p, "outer"), inner = mfp_scope(p, "inner");
    fake.minor = 5;
    CHECK(mfp_start(p, MFP_WORK) == MFP_ERR_GL && error_mentions("4.6"));
    fake.minor = 6;
    CHECK(mfp_start(p, MFP_WORK) == MFP_OK);
    for (int f = 0; f < 4; f++) {
        CHECK(mfp_frame(p) == MFP_OK);
        vertices(1000);  // outside every scope: nobody's
        mfp_begin(p, outer);
        vertices(10);
        mfp_begin(p, inner);
        vertices(500);
        mfp_end(p, inner);
        vertices(20);
        mfp_end(p, outer);
    }
    CHECK(mfp_stop(p) == 4);
    CHECK(mfp_start(p, MFP_TIME) == MFP_OK && mfp_frame(p) == MFP_OK && mfp_frame(p) == MFP_OK && mfp_stop(p) == 1);
    CHECK(mfp_start(p, MFP_WORK) == MFP_OK);
    for (int f = 0; f < 4; f++) {
        mfp_frame(p);
        mfp_begin(p, outer);
        vertices(30);
        mfp_begin(p, inner);
        vertices(500);
    }
    CHECK(mfp_stop(p) == 4);
    const std::string r = mfp_report(p);
    CHECK(has(r, "{\"name\":\"outer\",\"parent\":null,\"vertices\":30.0000"));
    CHECK(has(r, "{\"name\":\"inner\",\"parent\":\"outer\",\"vertices\":500.0000"));
    CHECK(fake.running.empty());
    mfp_destroy(p);
}

}  // namespace

int main() {
    test_needs_gl();
    CHECK(cx_gl_load(&fake_proc) == 0);
    test_names();
    test_inert_outside_a_window();
    test_times();
    test_work_goes_to_the_innermost_scope();
    if (failures == 0) std::printf("frame profiler: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
