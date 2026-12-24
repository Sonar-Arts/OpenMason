// Mason compute kernels (mason/compute.h): GLSL in, a program whose inputs are checked by name out.

#include "mason/compute.h"

#include "../render/gl_guard.hpp"
#include "kernel.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace gl = cenda::gl;

namespace mason::compute {

namespace {

// Words and single punctuation characters of one line, comments cut.
std::vector<std::string> tokens(const char* begin, const char* end) {
    std::vector<std::string> out;
    for (const char* c = begin; c < end;) {
        const auto u = static_cast<unsigned char>(*c);
        if (std::isspace(u) != 0) {
            c++;
        } else if (*c == '/' && c + 1 < end && c[1] == '/') {
            break;
        } else if (std::isalnum(u) != 0 || *c == '_') {
            const char* from = c;
            while (c < end && (std::isalnum(static_cast<unsigned char>(*c)) != 0 || *c == '_')) c++;
            out.emplace_back(from, c);
        } else {
            out.emplace_back(1, *c++);
        }
    }
    return out;
}

// The number after `key =`, or -1.
int32_t number_after(const std::vector<std::string>& t, const char* key) {
    for (size_t i = 0; i + 2 < t.size(); i++) {
        if (t[i] == key && t[i + 1] == "=") return std::atoi(t[i + 2].c_str());
    }
    return -1;
}

}  // namespace

bool read_signature(const char* glsl, Signature& out, std::string& error) {
    out = Signature{};
    auto refuse = [&error](const char* from, const char* to, const char* why) {
        error = std::string(why) + ": " + std::string(from, to);
        return false;
    };
    bool sized = false;
    for (const char* line = glsl; *line != 0;) {
        const char* end = std::strchr(line, '\n');
        if (end == nullptr) end = line + std::strlen(line);
        const std::vector<std::string> t = tokens(line, end);
        if (!t.empty() && t[0] == "layout") {
            const int32_t size = number_after(t, "local_size_x");
            size_t at = 0;
            while (at < t.size() && t[at] != "buffer") at++;
            if (size > 0) {
                out.local_size = size;
                sized = true;
            } else if (at < t.size()) {
                // buffer Block { Type name[]; };
                const int32_t binding = number_after(t, "binding");
                if (binding < 0 || at + 5 >= t.size() || t[at + 2] != "{" || t[at + 5] != "[") {
                    return refuse(line, end, "a buffer must be `layout(std430, binding = N) buffer Block { Type name[]; };`");
                }
                out.buffers.push_back(Buffer{t[at + 4], static_cast<uint32_t>(binding)});
            }
        } else if (!t.empty() && t[0] == "uniform") {
            if (t.size() < 4) return refuse(line, end, "a uniform must be `uniform type name;` or `uniform type name[N];`");
            const bool array = t[3] == "[";
            if (!array && t[3] != ";") return refuse(line, end, "one uniform per line");
            out.uniforms.push_back(Uniform{t[2], t[1], array ? std::atoi(t[4].c_str()) : 0, -1});
        }
        line = *end == 0 ? end : end + 1;
    }
    if (!sized) {
        error = "no `layout(local_size_x = N) in;`";
        return false;
    }
    return true;
}

bool Kernel::create(const char* kernel_name, const char* glsl, std::string& error) {
    destroy();
    name = kernel_name;
    if (gl::api43() == nullptr) {
        error = "kernel '" + name + "': compute needs GL 4.3";
        return false;
    }
    std::string why;
    if (!read_signature(glsl, signature, why)) {
        error = "kernel '" + name + "': " + why;
        return false;
    }
    const gl::Api& g = gl::api();
    const gl::GLuint shader = g.glCreateShader(gl::COMPUTE_SHADER);
    g.glShaderSource(shader, 1, &glsl, nullptr);
    g.glCompileShader(shader);
    gl::GLint ok = 0;
    g.glGetShaderiv(shader, gl::COMPILE_STATUS, &ok);
    gl::GLchar log[4096] = "";
    if (ok == 0) {
        g.glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        g.glDeleteShader(shader);
        error = "kernel '" + name + "' does not compile: " + log;
        return false;
    }
    const gl::GLuint program = g.glCreateProgram();
    g.glAttachShader(program, shader);
    g.glLinkProgram(program);
    g.glDeleteShader(shader);
    g.glGetProgramiv(program, gl::LINK_STATUS, &ok);
    if (ok == 0) {
        g.glGetProgramInfoLog(program, sizeof log, nullptr, log);
        g.glDeleteProgram(program);
        error = "kernel '" + name + "' does not link: " + log;
        return false;
    }
    program_ = program;
    for (Uniform& u : signature.uniforms) u.location = g.glGetUniformLocation(program, u.name.c_str());
    return true;
}

void Kernel::destroy() {
    if (program_ != 0 && gl::loaded()) gl::api().glDeleteProgram(program_);
    program_ = 0;
}

void Kernel::begin() {
    gl::api().glGetIntegerv(gl::CURRENT_PROGRAM, &saved_);
    gl::api().glUseProgram(program_);
}

void Kernel::end() const {
    const gl::Api& g = gl::api();
    for (const Buffer& b : signature.buffers) g.glBindBufferBase(gl::SHADER_STORAGE_BUFFER, b.binding, 0);
    g.glUseProgram(static_cast<gl::GLuint>(saved_));
}

int32_t Kernel::binding(const char* buffer) const {
    for (const Buffer& b : signature.buffers) {
        if (b.name == buffer) return static_cast<int32_t>(b.binding);
    }
    return -1;
}

gl::GLint Kernel::location(const char* uniform) const {
    for (const Uniform& u : signature.uniforms) {
        if (u.name == uniform) return u.location;
    }
    return -1;
}

void Kernel::bind(const char* buffer, gl::GLuint id) const {
    const int32_t at = binding(buffer);
    if (at >= 0) gl::api().glBindBufferBase(gl::SHADER_STORAGE_BUFFER, static_cast<gl::GLuint>(at), id);
}

void Kernel::bind_range(const char* buffer, gl::GLuint id, int64_t offset, int64_t size) const {
    const int32_t at = binding(buffer);
    if (at >= 0) {
        gl::api43()->glBindBufferRange(gl::SHADER_STORAGE_BUFFER, static_cast<gl::GLuint>(at), id,
                                       static_cast<gl::GLsizeiptr>(offset), static_cast<gl::GLsizeiptr>(size));
    }
}

void Kernel::set(const char* uniform, uint32_t value) const { gl::api43()->glUniform1ui(location(uniform), value); }

void Kernel::set4(const char* uniform, const float* values, int32_t vectors) const {
    gl::api().glUniform4fv(location(uniform), vectors, values);
}

void Kernel::dispatch(int32_t elements) const {
    if (elements <= 0) return;
    const int32_t groups = (elements + signature.local_size - 1) / signature.local_size;
    gl::api43()->glDispatchCompute(static_cast<gl::GLuint>(groups), 1, 1);
}

}  // namespace mason::compute

using mason::compute::Kernel;
using mason::compute::Signature;
using mason::compute::Uniform;

struct mcp_kernel {
    Kernel kernel;
    mason::SplitGuard guard;
};

namespace {

thread_local std::string t_error;
thread_local std::string t_text;

int32_t fail(int32_t code, const std::string& text) {
    t_error = text;
    return code;
}

const char* type_name(int32_t type) {
    switch (type) {
        case MCP_UINT: return "uint";
        case MCP_INT: return "int";
        case MCP_FLOAT: return "float";
        case MCP_VEC3: return "vec3";
        case MCP_VEC4: return "vec4";
        default: return "?";
    }
}

const Uniform* uniform_at(const mcp_kernel* k, int32_t slot) {
    if (k == nullptr || slot < 0 || static_cast<size_t>(slot) >= k->kernel.signature.uniforms.size()) return nullptr;
    return &k->kernel.signature.uniforms[static_cast<size_t>(slot)];
}

}  // namespace

extern "C" {

int32_t mcp_abi_version(void) { return MCP_ABI_VERSION; }

const char* mcp_last_error(void) { return t_error.c_str(); }

int32_t mcp_supported(void) { return gl::api43() != nullptr ? 1 : 0; }

const char* mcp_signature(const char* glsl) {
    t_error.clear();
    Signature s;
    if (glsl == nullptr || !mason::compute::read_signature(glsl, s, t_error)) {
        if (glsl == nullptr) t_error = "null source";
        return nullptr;
    }
    t_text = "local " + std::to_string(s.local_size) + "\n";
    for (const auto& b : s.buffers) t_text += "buffer " + std::to_string(b.binding) + " " + b.name + "\n";
    for (const auto& u : s.uniforms) t_text += "uniform " + u.type + " " + std::to_string(u.array) + " " + u.name + "\n";
    return t_text.c_str();
}

mcp_kernel* mcp_create(const char* name, const char* glsl) {
    t_error.clear();
    if (name == nullptr || glsl == nullptr) {
        t_error = "null name or source";
        return nullptr;
    }
    auto k = std::unique_ptr<mcp_kernel>(new (std::nothrow) mcp_kernel());
    if (k == nullptr) {
        t_error = "out of memory";
        return nullptr;
    }
    return k->kernel.create(name, glsl, t_error) ? k.release() : nullptr;
}

void mcp_destroy(mcp_kernel* kernel) { delete kernel; }

int32_t mcp_buffer(const mcp_kernel* kernel, const char* name) {
    t_error.clear();
    if (kernel == nullptr || name == nullptr) return fail(MCP_ERR_ARG, "null kernel or name");
    const int32_t at = kernel->kernel.binding(name);
    return at >= 0 ? at : fail(MCP_ERR_ARG, "kernel '" + kernel->kernel.name + "' has no buffer '" + name + "'");
}

int32_t mcp_uniform(const mcp_kernel* kernel, const char* name, int32_t type, int32_t array) {
    t_error.clear();
    if (kernel == nullptr || name == nullptr) return fail(MCP_ERR_ARG, "null kernel or name");
    const auto& all = kernel->kernel.signature.uniforms;
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].name != name) continue;
        if (all[i].type != type_name(type) || all[i].array != array) {
            return fail(MCP_ERR_ARG, "kernel '" + kernel->kernel.name + "': uniform '" + name + "' is " + all[i].type
                                         + (all[i].array > 0 ? "[" + std::to_string(all[i].array) + "]" : ""));
        }
        return static_cast<int32_t>(i);
    }
    return fail(MCP_ERR_ARG, "kernel '" + kernel->kernel.name + "' has no uniform '" + name + "'");
}

int32_t mcp_begin(mcp_kernel* kernel) {
    if (kernel == nullptr) return fail(MCP_ERR_ARG, "null kernel");
    kernel->guard.begin(kernel->kernel.name.c_str(), mason::kResetsBuffers | mason::kResetsIndexed);
    kernel->kernel.begin();
    return MCP_OK;
}

int32_t mcp_end(mcp_kernel* kernel) {
    if (kernel == nullptr) return fail(MCP_ERR_ARG, "null kernel");
    kernel->kernel.end();
    kernel->guard.end();
    return MCP_OK;
}

int32_t mcp_bind(mcp_kernel* kernel, int32_t binding, uint32_t buffer, int64_t offset, int64_t size) {
    if (kernel == nullptr || binding < 0 || offset < 0 || size < 0) return fail(MCP_ERR_ARG, "null kernel or negative range");
    const auto at = static_cast<gl::GLuint>(binding);
    if (size == 0) {
        gl::api().glBindBufferBase(gl::SHADER_STORAGE_BUFFER, at, buffer);
    } else {
        gl::api43()->glBindBufferRange(gl::SHADER_STORAGE_BUFFER, at, buffer, static_cast<gl::GLsizeiptr>(offset),
                                       static_cast<gl::GLsizeiptr>(size));
    }
    return MCP_OK;
}

int32_t mcp_set_uint(mcp_kernel* kernel, int32_t slot, uint32_t value) {
    const Uniform* u = uniform_at(kernel, slot);
    if (u == nullptr) return fail(MCP_ERR_ARG, "null kernel or unknown slot");
    gl::api43()->glUniform1ui(u->location, value);
    return MCP_OK;
}

int32_t mcp_set_int(mcp_kernel* kernel, int32_t slot, int32_t value) {
    const Uniform* u = uniform_at(kernel, slot);
    if (u == nullptr) return fail(MCP_ERR_ARG, "null kernel or unknown slot");
    gl::api().glUniform1i(u->location, value);
    return MCP_OK;
}

int32_t mcp_set_floats(mcp_kernel* kernel, int32_t slot, const float* values, int32_t count) {
    const Uniform* u = uniform_at(kernel, slot);
    if (u == nullptr || values == nullptr) return fail(MCP_ERR_ARG, "null kernel or values, or unknown slot");
    const gl::Api& g = gl::api();
    if (u->type == "float" && count == 1) {
        g.glUniform1f(u->location, values[0]);
    } else if (u->type == "vec3" && count == 3) {
        g.glUniform3f(u->location, values[0], values[1], values[2]);
    } else if (u->type == "vec4" && count == 4 * (u->array > 0 ? u->array : 1)) {
        g.glUniform4fv(u->location, count / 4, values);
    } else {
        return fail(MCP_ERR_ARG, "uniform '" + u->name + "' does not hold " + std::to_string(count) + " floats");
    }
    return MCP_OK;
}

int32_t mcp_dispatch(mcp_kernel* kernel, int32_t elements) {
    if (kernel == nullptr) return fail(MCP_ERR_ARG, "null kernel");
    kernel->kernel.dispatch(elements);
    return MCP_OK;
}

int32_t mcp_dispatch_groups(mcp_kernel* kernel, int32_t groups) {
    if (kernel == nullptr) return fail(MCP_ERR_ARG, "null kernel");
    if (groups > 0) gl::api43()->glDispatchCompute(static_cast<gl::GLuint>(groups), 1, 1);
    return MCP_OK;
}

int32_t mcp_dispatch_indirect(mcp_kernel* kernel, uint32_t buffer, int64_t offset) {
    if (kernel == nullptr || offset < 0) return fail(MCP_ERR_ARG, "null kernel or negative offset");
    const gl::Api& g = gl::api();
    gl::GLint previous = 0;
    g.glGetIntegerv(gl::DISPATCH_INDIRECT_BUFFER_BINDING, &previous);
    g.glBindBuffer(gl::DISPATCH_INDIRECT_BUFFER, buffer);
    gl::api43()->glDispatchComputeIndirect(static_cast<gl::GLsizeiptr>(offset));
    g.glBindBuffer(gl::DISPATCH_INDIRECT_BUFFER, static_cast<gl::GLuint>(previous));
    return MCP_OK;
}

}  // extern "C"
