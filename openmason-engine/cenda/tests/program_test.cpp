// Mason shader programs (mpr_*, OpenMason #219). The include splice against what the Java loader it replaced made of the same
// files (fixtures/program/includes.txt); then programs, uniforms and located errors over a fake GL. Plain CHECKs.

#include "cenda/render.h"
#include "mason/program.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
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

using Files = std::map<std::string, std::string>;

struct Result {
    bool ok = false;
    std::string text;  // or the error
    int32_t code = 0;
    std::vector<std::string> asked;
};

Result splice(const std::string& root, const Files& files) {
    Result r;
    mpr_source* s = mpr_source_create(root.c_str());
    while (const char* path = mpr_source_wants(s)) {
        r.asked.emplace_back(path);
        const auto at = files.find(r.asked.back());
        if (at == files.end()) break;
        CHECK(mpr_source_give(s, path, at->second.data(), static_cast<int64_t>(at->second.size())) == MPR_OK);
    }
    int64_t size = -1;
    const char* text = mpr_source_text(s, &size, &r.code);
    r.ok = text != nullptr;
    r.text = r.ok ? std::string(text, static_cast<size_t>(size)) : mpr_last_error();
    mpr_source_destroy(s);
    return r;
}

std::string unescaped(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char c = s[++i];
        out += c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c;
    }
    return out;
}

void test_recorded_splices() {
    std::ifstream in(MASON_PROGRAM_FIXTURES "/includes.txt", std::ios::binary);
    CHECK(in.good());
    Files files;
    int cases = 0;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();  // a checkout with Windows line ends
        if (line.empty() || line[0] == '#') continue;
        const size_t space = line.find(' ');
        const std::string word = line.substr(0, space);
        const std::string rest = space == std::string::npos ? "" : line.substr(space + 1);
        if (word == "case") {
            files.clear();
        } else if (word == "file") {
            const size_t end = rest.find(' ');
            files[rest.substr(0, end)] = unescaped(rest.substr(end + 1));
        } else {
            const Result r = splice("/f0.glsl", files);
            const std::string wanted = unescaped(rest);
            CHECK(r.ok == (word == "text"));
            if (r.ok ? r.text != wanted : !r.text.starts_with(wanted)) {
                std::fprintf(stderr, "case %d: got <%s>, recorded <%s>\n", cases, r.text.c_str(), wanted.c_str());
                failures++;
            }
            cases++;
        }
    }
    CHECK(cases == 60);
}

void test_refusals() {
    Result r = splice("/a", {{"/a", "x\n#include \"/b\"\n"}});
    CHECK(!r.ok && r.code == MPR_ERR_ARG && r.text == "Shader resource not found: /b");
    CHECK((r.asked == std::vector<std::string>{"/a", "/b"}));
    r = splice("/a", {{"/a", "x\n#include </b>\n"}});
    CHECK(!r.ok && r.code == MPR_ERR_SOURCE && r.text.find("(/a:2)") != std::string::npos);
    r = splice("/a", {{"/a", "#include \"/b\""}, {"/b", "#include \"/a\""}});
    CHECK(!r.ok && r.code == MPR_ERR_SOURCE && r.text == "Cyclic shader #include: /a -> /b -> /a");
    // Every file once, however often it is included.
    r = splice("/a", {{"/a", "#include \"/b\"\n#include \"/b\"\n"}, {"/b", "b\n"}});
    CHECK(r.ok && r.text == "b\nb\n" && r.asked.size() == 2);
    r = splice("/a", {{"/a", ""}});
    CHECK(r.ok && r.text.empty() && r.code == MPR_OK);
    CHECK(mpr_source_create(nullptr) == nullptr);
    CHECK(mpr_source_give(nullptr, "/a", "", 0) == MPR_ERR_ARG);
    CHECK(mpr_source_wants(nullptr) == nullptr);
    int32_t why = 0;
    CHECK(mpr_source_text(nullptr, nullptr, &why) == nullptr && why == MPR_ERR_ARG);
}

// ---- the fake GL ------------------------------------------------------------------------------------------------------

struct Fake {
    std::map<unsigned, std::string> sources;
    std::string compile_log, link_log, validate_log;  // empty: it succeeds
    unsigned next = 1;
    int alive = 0, attached = 0;
    std::vector<std::string> set;  // uniforms, as text
} fake;

unsigned FAKE_GLAPI fk_create_shader(unsigned) {
    fake.alive++;
    return fake.next++;
}
unsigned FAKE_GLAPI fk_create_program() {
    fake.alive++;
    return fake.next++;
}
void FAKE_GLAPI fk_delete(unsigned) { fake.alive--; }
void FAKE_GLAPI fk_source(unsigned id, int count, const char* const* text, const int* size) {
    CHECK(count == 1 && size != nullptr);
    fake.sources[id] = std::string(*text, static_cast<size_t>(*size));
}
void FAKE_GLAPI fk_attach(unsigned, unsigned) { fake.attached++; }
void FAKE_GLAPI fk_detach(unsigned, unsigned) { fake.attached--; }
void FAKE_GLAPI fk_shader_iv(unsigned, unsigned what, int* out) {
    *out = what == 0x8B81 ? (fake.compile_log.empty() ? 1 : 0) : static_cast<int>(fake.compile_log.size()) + 1;
}
void FAKE_GLAPI fk_shader_log(unsigned, int size, int*, char* out) {
    std::snprintf(out, static_cast<size_t>(size), "%s", fake.compile_log.c_str());
}
const std::string& program_log() { return fake.link_log.empty() ? fake.validate_log : fake.link_log; }
void FAKE_GLAPI fk_program_iv(unsigned, unsigned what, int* out) {
    if (what == 0x8B82) *out = fake.link_log.empty() ? 1 : 0;
    else if (what == 0x8B83) *out = fake.validate_log.empty() ? 1 : 0;
    else *out = static_cast<int>(program_log().size()) + 1;
}
void FAKE_GLAPI fk_program_log(unsigned, int size, int*, char* out) {
    std::snprintf(out, static_cast<size_t>(size), "%s", program_log().c_str());
}
int FAKE_GLAPI fk_location(unsigned program, const char* name) {
    return program != 0 && std::strcmp(name, "known") == 0 ? 7 : -1;
}
void set(const char* kind, int at, std::initializer_list<float> v) {
    std::ostringstream s;
    s << kind << '@' << at;
    for (const float f : v) s << ' ' << f;
    fake.set.push_back(s.str());
}
void FAKE_GLAPI fk_1i(int at, int v) { set("i", at, {static_cast<float>(v)}); }
void FAKE_GLAPI fk_1f(int at, float v) { set("f", at, {v}); }
void FAKE_GLAPI fk_2f(int at, float a, float b) { set("2", at, {a, b}); }
void FAKE_GLAPI fk_3f(int at, float a, float b, float c) { set("3", at, {a, b, c}); }
void FAKE_GLAPI fk_4f(int at, float a, float b, float c, float d) { set("4", at, {a, b, c, d}); }
void FAKE_GLAPI fk_m4(int at, int count, unsigned char transpose, const float* m) {
    CHECK(count == 1 && transpose == 0);
    set("m", at, {m[0], m[15]});
}
void FAKE_GLAPI fk_get_integerv(unsigned name, int* out) { *out = name == 0x821B ? 4 : name == 0x821C ? 3 : 0; }
void FAKE_GLAPI fk_nothing() {}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> table = {
        {"glCreateShader", reinterpret_cast<cx_gl_proc>(&fk_create_shader)},
        {"glCreateProgram", reinterpret_cast<cx_gl_proc>(&fk_create_program)},
        {"glDeleteShader", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glDeleteProgram", reinterpret_cast<cx_gl_proc>(&fk_delete)},
        {"glShaderSource", reinterpret_cast<cx_gl_proc>(&fk_source)},
        {"glAttachShader", reinterpret_cast<cx_gl_proc>(&fk_attach)},
        {"glDetachShader", reinterpret_cast<cx_gl_proc>(&fk_detach)},
        {"glGetShaderiv", reinterpret_cast<cx_gl_proc>(&fk_shader_iv)},
        {"glGetShaderInfoLog", reinterpret_cast<cx_gl_proc>(&fk_shader_log)},
        {"glGetProgramiv", reinterpret_cast<cx_gl_proc>(&fk_program_iv)},
        {"glGetProgramInfoLog", reinterpret_cast<cx_gl_proc>(&fk_program_log)},
        {"glGetUniformLocation", reinterpret_cast<cx_gl_proc>(&fk_location)},
        {"glUniform1i", reinterpret_cast<cx_gl_proc>(&fk_1i)},
        {"glUniform1f", reinterpret_cast<cx_gl_proc>(&fk_1f)},
        {"glUniform2f", reinterpret_cast<cx_gl_proc>(&fk_2f)},
        {"glUniform3f", reinterpret_cast<cx_gl_proc>(&fk_3f)},
        {"glUniform4f", reinterpret_cast<cx_gl_proc>(&fk_4f)},
        {"glUniformMatrix4fv", reinterpret_cast<cx_gl_proc>(&fk_m4)},
        {"glGetIntegerv", reinterpret_cast<cx_gl_proc>(&fk_get_integerv)},
    };
    if (std::strcmp(name, "glGetStringi") == 0) return nullptr;
    const auto at = table.find(name);
    return at != table.end() ? at->second : reinterpret_cast<cx_gl_proc>(&fk_nothing);
}

uint32_t stage(int32_t kind, const std::string& text) { return mpr_stage(kind, text.data(), static_cast<int64_t>(text.size())); }

std::string error_of(const std::string& text, const std::string& log) {
    fake.compile_log = log;
    CHECK(stage(MPR_FRAGMENT, text) == 0);
    fake.compile_log.clear();
    const std::string error = mpr_last_error();
    const std::string head = "fragment shader does not compile: ";
    CHECK(error.starts_with(head));
    return error.substr(head.size());
}

void test_programs() {
    CHECK(stage(MPR_VERTEX, "void main() {}") == 0 && std::strstr(mpr_last_error(), "cx_gl_load") != nullptr);
    CHECK(mpr_program_create() == 0);
    CHECK(mpr_uniform_location(1, "known") == -1);
    CHECK(cx_gl_load(&fake_proc) == CX_OK);

    CHECK(stage(MPR_VERTEX, "") == 0 && std::strstr(mpr_last_error(), "empty") != nullptr);
    CHECK(stage(4, "x") == 0);
    const uint32_t vertex = stage(MPR_VERTEX, "vertex text");
    const uint32_t stages[] = {vertex, 0, stage(MPR_FRAGMENT, "fragment text")};
    CHECK(vertex != 0 && stages[2] != 0 && fake.sources[vertex] == "vertex text");
    const uint32_t program = mpr_program_create();
    CHECK(program != 0 && fake.alive == 3);
    CHECK(mpr_program_link(program, stages, 3) == MPR_OK);
    CHECK(fake.alive == 1 && fake.attached == 0);  // the stages are gone
    CHECK(mpr_program_validate(program) == nullptr);
    fake.validate_log = "two samplers on one unit";
    CHECK(std::string(mpr_program_validate(program)) == "two samplers on one unit");
    fake.validate_log.clear();

    fake.link_log = "no main";
    const uint32_t broken[] = {stage(MPR_VERTEX, "v")};
    CHECK(mpr_program_link(program, broken, 1) == MPR_ERR_SHADER);
    CHECK(std::string(mpr_last_error()) == "program does not link: no main" && fake.alive == 1);
    fake.link_log.clear();
    CHECK(mpr_program_link(0, nullptr, 0) == MPR_ERR_ARG);
    mpr_program_destroy(program);
    mpr_program_destroy(0);
    mpr_stage_destroy(0);
    CHECK(fake.alive == 0);
}

void test_located_errors() {
    const Files files = {{"/a.frag", "#version 330 core\nint before;\n  #include \"/b.glsl\"\nint after;\nvoid main() {\n}\n"},
                         {"/b.glsl", "int b1;\nint b2;\n#include \"/c.glsl\"\nint b4;\n"},
                         {"/c.glsl", "int c1;\nint c2;"}};
    const std::string text = splice("/a.frag", files).text;
    CHECK(text == "#version 330 core\nint before;\nint b1;\nint b2;\nint c1;\nint c2;\nint b4;\nint after;\nvoid main() {\n}\n");

    // Every line, in the words of each driver.
    const char* origins[] = {"/a.frag:1", "/a.frag:2", "/b.glsl:1", "/b.glsl:2", "/c.glsl:1",
                             "/c.glsl:2", "/b.glsl:4", "/a.frag:4", "/a.frag:5", "/a.frag:6"};
    for (int i = 0; i < 10; i++) {
        const std::string n = std::to_string(i + 1), at = origins[i];
        CHECK(error_of(text, "0(" + n + ") : error C1503: undefined") == at + ": 0(" + n + ") : error C1503: undefined");
        CHECK(error_of(text, "0:" + n + "(4): error: x") == at + ": 0:" + n + "(4): error: x");
        CHECK(error_of(text, "ERROR: 0:" + n + ": 'x' : y") == at + ": ERROR: 0:" + n + ": 'x' : y");
    }
    // Several lines at once; one without a place, one outside the text.
    CHECK(error_of(text, "0(5) : error A\n0(8) : error B\nsummary\n0(99) : error C\n")
          == "/c.glsl:1: 0(5) : error A\n/a.frag:4: 0(8) : error B\nsummary\n0(99) : error C\n");

    // Lines a host put in (a #define after the version), and a source it built round a snippet.
    const std::string defined = "#version 330 core\n#define WIDE 1\n" + text.substr(text.find('\n') + 1);
    CHECK(error_of(defined, "0(6) : error") == "/c.glsl:1: 0(6) : error");
    CHECK(error_of(defined, "0(2) : error") == "0(2) : error");
    const std::string snippet = splice("/b.glsl", files).text;
    const std::string built = "#version 330 core\nuniform int u;\n" + snippet + "void main() { gl_FragDepth = u; }\n";
    CHECK(error_of(built, "0(5) : error") == "/c.glsl:1: 0(5) : error");
    CHECK(error_of(built, "0(2) : error") == "0(2) : error");
    CHECK(error_of(built, "0(8) : error") == "0(8) : error");
    CHECK(error_of("nobody spliced this", "0(1) : error") == "0(1) : error");
}

void test_uniforms() {
    CHECK(mpr_uniform_location(3, "known") == 7 && mpr_uniform_location(3, "other") == -1);
    float m[16] = {};
    m[0] = 11.0f, m[15] = 12.0f;
    fake.set.clear();
    mpr_uniform_int(1, -5);
    mpr_uniform_float(2, 0.5f);
    mpr_uniform_vec2(3, 1, 2);
    mpr_uniform_vec3(4, 1, 2, 3);
    mpr_uniform_vec4(5, 1, 2, 3, 4);
    mpr_uniform_mat4(6, m);
    CHECK((fake.set == std::vector<std::string>{"i@1 -5", "f@2 0.5", "2@3 1 2", "3@4 1 2 3", "4@5 1 2 3 4", "m@6 11 12"}));
}

}  // namespace

int main() {
    CHECK(mpr_abi_version() == MPR_ABI_VERSION);
    test_recorded_splices();
    test_refusals();
    test_programs();
    test_located_errors();
    test_uniforms();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("program: ok");
    return 0;
}
