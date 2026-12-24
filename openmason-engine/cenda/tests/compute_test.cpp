// Mason compute kernels (mcp_*) without GL: reading what a kernel takes from its GLSL, and refusing politely.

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

void test_signature() {
    const char* text = mcp_signature(
        "#version 430 core\n"
        "layout(local_size_x = 64) in;\n"
        "// uniform float commented_out;\n"
        "struct Mesh { vec4 a; };\n"
        "layout(std430, binding = 0) readonly buffer Take0 { Mesh meshes[]; };\n"
        "layout(std430, binding = 3) buffer Take1 { uint out_words[]; };\n"
        "uniform vec4 planes[6];\n"
        "uniform uint count;\n"
        "void main() { out_words[0] = count; }\n");
    CHECK(text != nullptr);
    if (text != nullptr) {
        CHECK(std::string(text) == "local 64\nbuffer 0 meshes\nbuffer 3 out_words\nuniform vec4 6 planes\nuniform uint 0 count\n");
    }
    CHECK(mcp_signature(nullptr) == nullptr);
}

void test_needs_gl() {
    CHECK(mcp_abi_version() == MCP_ABI_VERSION);
    CHECK(mcp_supported() == 0);
    CHECK(mcp_create("k", "#version 430 core\nlayout(local_size_x = 1) in;\nvoid main() {}\n") == nullptr);
    CHECK(std::strlen(mcp_last_error()) > 0);
    CHECK(mcp_begin(nullptr) == MCP_ERR_ARG && mcp_dispatch(nullptr, 1) == MCP_ERR_ARG);
    mcp_destroy(nullptr);
}

}  // namespace

int main() {
    test_signature();
    test_needs_gl();
    if (failures == 0) std::printf("compute: ok\n");
    return failures == 0 ? 0 : 1;
}
