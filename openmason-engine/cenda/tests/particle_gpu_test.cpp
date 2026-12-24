// The particle kernel generator (mpg_*): constants become exact plain decimals, stage programs become
// statements, and what cannot run is refused. (What real effects give is frozen by ParticleGpuCodegenTest.)

#include "mason/particle_gpu.h"

#include "mason/compute.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

struct Case {
    mpg_effect e{};
    mpg_program update{};
    float color_t[1] = {0};
    float color[4] = {1, 1, 1, 1};
    std::vector<int32_t> code;
    std::vector<float> constants;

    Case() {
        e.name = "case";
        e.color_t = color_t;
        e.color_rgba = color;
        e.color_count = 1;
        e.capacity = 64;
        e.frame_count = 1;
        e.life_min = 1;
        e.collision_step = 0.25F;
    }
    const char* source(const char* kernel) {
        update.lane_code = code.data();
        update.lane_length = static_cast<int32_t>(code.size());
        update.constants = constants.data();
        update.constant_count = static_cast<int32_t>(constants.size());
        update.lane_registers = 3;
        e.update = &update;
        return mpg_source(&e, kernel);
    }
};

bool has(const char* text, const std::string& part) {
    if (text != nullptr && std::strstr(text, part.c_str()) != nullptr) return true;
    std::fprintf(stderr, "missing \"%s\" (%s)\n", part.c_str(), mpg_last_error());
    return false;
}

void test_numbers() {
    const struct {
        float value;
        const char* text;
    } cases[] = {{0.5F, "0.5"},          {-20.0F, "(-20.0)"},   {1e-4F, "0.0001"},  {1e8F, "100000000.0"},
                 {-0.0F, "0.0"},         {1.2345e-7F, "0.00000012345"}, {123.25F, "123.25"}, {0.1F, "0.1"},
                 {16777216.0F, "16777216.0"}, {1.0F / 3.0F, "0.33333334"}};
    for (const auto& c : cases) {
        Case k;
        k.constants = {c.value};
        k.code = {MPG_OP_CONST, 0, 0};
        CHECK(has(k.source("simulate"), std::string("r0 = ") + c.text + ";"));
    }
}

void test_programs() {
    Case k;
    k.constants = {2};
    k.code = {MPG_OP_LOAD, 0, 6, MPG_OP_CONST, 1, 0, MPG_OP_MUL, 2, 0, 1, MPG_OP_STORE, 10, 2};
    const char* glsl = k.source("simulate");
    CHECK(has(glsl, "r0 = p.age;") && has(glsl, "r2 = r0 * r1;") && has(glsl, "p.size0 = r2;"));
    CHECK(mcp_signature(glsl) != nullptr);
    for (int32_t op = 0; op < MPG_OP_COUNT; op++) CHECK(mpg_op_length(op) > 0);
    CHECK(mpg_op_length(-1) == 0 && mpg_op_length(MPG_OP_COUNT) == 0);
}

void test_refusals() {
    CHECK(mpg_abi_version() == MPG_ABI_VERSION);
    auto refused = [](Case& k, const char* why) {
        return k.source("simulate") == nullptr && std::strstr(mpg_last_error(), why) != nullptr;
    };
    Case nan;
    nan.constants = {std::numeric_limits<float>::quiet_NaN()};
    nan.code = {MPG_OP_CONST, 0, 0};
    CHECK(refused(nan, "not finite"));
    Case emitter;
    emitter.code = {MPG_OP_OUTRATE, 0};
    CHECK(refused(emitter, "only emitters"));
    Case unknown;
    unknown.code = {99, 0, 0};
    CHECK(refused(unknown, "damaged"));
    Case cut;
    cut.code = {MPG_OP_ADD, 0, 1};  // two operands short
    CHECK(refused(cut, "damaged"));
    Case column;
    column.code = {MPG_OP_LOAD, 0, MPG_COLUMNS};  // no custom attribute
    CHECK(refused(column, "column"));
    Case constant;
    constant.code = {MPG_OP_CONST, 0, 4};
    CHECK(refused(constant, "constant"));
    Case fine;
    CHECK(fine.source("other") == nullptr && mpg_source(nullptr, "pack") == nullptr);
    CHECK(mpg_merged_source("other") == nullptr && mpg_merged_source("gather") != nullptr);
}

void test_a_name_cannot_leave_its_comment() {
    Case k;
    k.e.name = "a\nuniform float evil; \\";
    CHECK(has(k.source("pack"), "effect 'a uniform float evil;  '"));
}

}  // namespace

int main() {
    test_numbers();
    test_programs();
    test_refusals();
    test_a_name_cannot_leave_its_comment();
    if (failures == 0) std::printf("particle_gpu: ok\n");
    return failures == 0 ? 0 : 1;
}
