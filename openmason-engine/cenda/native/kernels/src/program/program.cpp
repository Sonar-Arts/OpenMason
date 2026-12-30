// GL programs and their uniforms (mason/program.h).

#include "program.hpp"

#include "internal.hpp"

#include <vector>

namespace mason::program {

namespace {

thread_local std::string t_error;

std::string log_of(gl::GLuint object, decltype(gl::Api::glGetShaderiv) get, decltype(gl::Api::glGetShaderInfoLog) read) {
    gl::GLint length = 0;
    get(object, gl::INFO_LOG_LENGTH, &length);
    if (length <= 1) return {};
    std::vector<gl::GLchar> text(static_cast<size_t>(length));
    read(object, length, nullptr, text.data());
    text.back() = '\0';
    return text.data();
}

std::string program_log(gl::GLuint program) {
    return log_of(program, gl::api().glGetProgramiv, gl::api().glGetProgramInfoLog);
}

}  // namespace

void set_error(const std::string& text) { t_error = text; }

void clear_error() { t_error.clear(); }

const char* stage_name(gl::GLenum type) {
    switch (type) {
        case gl::VERTEX_SHADER: return "vertex";
        case gl::FRAGMENT_SHADER: return "fragment";
        case gl::GEOMETRY_SHADER: return "geometry";
        default: return "compute";
    }
}

gl::GLuint compile(gl::GLenum type, std::string_view text, std::string& why) {
    const gl::Api& g = gl::api();
    const gl::GLuint shader = g.glCreateShader(type);
    if (shader == 0) {
        why = "no shader object";
        return 0;
    }
    const gl::GLchar* source = text.data();
    const auto size = static_cast<gl::GLint>(text.size());
    g.glShaderSource(shader, 1, &source, &size);
    g.glCompileShader(shader);
    gl::GLint ok = 0;
    g.glGetShaderiv(shader, gl::COMPILE_STATUS, &ok);
    if (ok != 0) return shader;
    why = locate(text, log_of(shader, g.glGetShaderiv, g.glGetShaderInfoLog));
    g.glDeleteShader(shader);
    return 0;
}

bool link(gl::GLuint program, std::span<const gl::GLuint> stages, std::string& why) {
    const gl::Api& g = gl::api();
    for (const gl::GLuint stage : stages) {
        if (stage != 0) g.glAttachShader(program, stage);
    }
    g.glLinkProgram(program);
    gl::GLint ok = 0;
    g.glGetProgramiv(program, gl::LINK_STATUS, &ok);
    if (ok == 0) why = program_log(program);
    for (const gl::GLuint stage : stages) {
        if (stage == 0) continue;
        g.glDetachShader(program, stage);
        g.glDeleteShader(stage);
    }
    return ok != 0;
}

gl::GLuint build(std::span<const Stage> stages, std::string& why) {
    const gl::Api& g = gl::api();
    std::vector<gl::GLuint> compiled;
    for (const Stage& stage : stages) {
        const gl::GLuint shader = compile(stage.type, stage.text, why);
        if (shader == 0) {
            why = std::string(stage_name(stage.type)) + " shader does not compile: " + why;
            for (const gl::GLuint done : compiled) g.glDeleteShader(done);
            return 0;
        }
        compiled.push_back(shader);
    }
    const gl::GLuint program = g.glCreateProgram();
    if (program == 0) {
        why = "no program object";
        for (const gl::GLuint done : compiled) g.glDeleteShader(done);
        return 0;
    }
    if (link(program, compiled, why)) return program;
    why = "program does not link: " + why;
    g.glDeleteProgram(program);
    return 0;
}

}  // namespace mason::program

using namespace mason::program;

namespace {

bool require_gl() {
    if (gl::loaded()) return true;
    set_error("GL is not loaded: call cx_gl_load with a current context first");
    return false;
}

}  // namespace

extern "C" {

int32_t mpr_abi_version(void) { return MPR_ABI_VERSION; }

const char* mpr_last_error(void) { return t_error.c_str(); }

uint32_t mpr_stage(int32_t kind, const char* text, int64_t size) {
    clear_error();
    constexpr gl::GLenum kTypes[] = {gl::VERTEX_SHADER, gl::FRAGMENT_SHADER, gl::GEOMETRY_SHADER, gl::COMPUTE_SHADER};
    if (kind < MPR_VERTEX || kind > MPR_COMPUTE) {
        set_error("no such shader stage");
        return 0;
    }
    if (!require_gl()) return 0;
    if (kind == MPR_COMPUTE && gl::api43() == nullptr) {
        set_error("compute needs GL 4.3");
        return 0;
    }
    gl::GLuint shader = 0;
    (void)guarded([&] {
        const std::string name = stage_name(kTypes[kind]);
        if (text == nullptr || size <= 0) return fail(MPR_ERR_ARG, "the " + name + " shader's source is empty");
        std::string why;
        shader = compile(kTypes[kind], {text, static_cast<size_t>(size)}, why);
        return shader != 0 ? MPR_OK : fail(MPR_ERR_SHADER, name + " shader does not compile: " + why);
    });
    return shader;
}

void mpr_stage_destroy(uint32_t stage) {
    if (stage != 0 && gl::loaded()) gl::api().glDeleteShader(stage);
}

uint32_t mpr_program_create(void) {
    clear_error();
    if (!require_gl()) return 0;
    const gl::GLuint program = gl::api().glCreateProgram();
    if (program == 0) set_error("no program object");
    return program;
}

void mpr_program_destroy(uint32_t program) {
    if (program != 0 && gl::loaded()) gl::api().glDeleteProgram(program);
}

int32_t mpr_program_link(uint32_t program, const uint32_t* stages, int32_t count) {
    clear_error();
    if (program == 0 || count < 0 || (stages == nullptr && count > 0)) return fail(MPR_ERR_ARG, "no program or stages");
    if (!require_gl()) return MPR_ERR_GL;
    return guarded([&] {
        std::string why;
        if (link(program, {stages, static_cast<size_t>(count)}, why)) return static_cast<int32_t>(MPR_OK);
        return fail(MPR_ERR_SHADER, "program does not link: " + why);
    });
}

const char* mpr_program_validate(uint32_t program) {
    clear_error();
    if (program == 0 || !gl::loaded()) return nullptr;
    const gl::Api& g = gl::api();
    g.glValidateProgram(program);
    gl::GLint ok = 0;
    g.glGetProgramiv(program, gl::VALIDATE_STATUS, &ok);
    if (ok != 0) return nullptr;
    (void)guarded([&] { return fail(MPR_ERR_GL, program_log(program)); });
    return t_error.c_str();
}

void mpr_program_use(uint32_t program) { gl::api().glUseProgram(program); }

int32_t mpr_uniform_location(uint32_t program, const char* name) {
    if (program == 0 || name == nullptr || !gl::loaded()) return -1;
    return gl::api().glGetUniformLocation(program, name);
}

void mpr_uniform_int(int32_t location, int32_t v) { gl::api().glUniform1i(location, v); }

void mpr_uniform_float(int32_t location, float v) { gl::api().glUniform1f(location, v); }

void mpr_uniform_vec2(int32_t location, float x, float y) { gl::api().glUniform2f(location, x, y); }

void mpr_uniform_vec3(int32_t location, float x, float y, float z) { gl::api().glUniform3f(location, x, y, z); }

void mpr_uniform_vec4(int32_t location, float x, float y, float z, float w) { gl::api().glUniform4f(location, x, y, z, w); }

void mpr_uniform_mat4(int32_t location, const float m[16]) {
    if (m != nullptr) gl::api().glUniformMatrix4fv(location, 1, gl::FALSE_, m);
}

}  // extern "C"
