// A compute program with its inputs by name (mason/compute.h), for the engine's own passes.
#pragma once

#include "../render/gl_api.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace mason::compute {

struct Buffer {
    std::string name;
    uint32_t binding;
};

struct Uniform {
    std::string name;
    std::string type;
    int32_t array;  // 0 = not an array
    cenda::gl::GLint location;
};

struct Signature {
    int32_t local_size = 1;
    std::vector<Buffer> buffers;
    std::vector<Uniform> uniforms;
};

// Reads the declarations; false (and why) when one has another form than compute.h documents.
bool read_signature(const char* glsl, Signature& out, std::string& error);

class Kernel {
public:
    Kernel() = default;
    ~Kernel() { destroy(); }
    Kernel(const Kernel&) = delete;
    Kernel& operator=(const Kernel&) = delete;

    bool create(const char* name, const char* glsl, std::string& error);
    void destroy();
    [[nodiscard]] bool valid() const { return program_ != 0; }

    void begin();
    // Binds the program begin() found and unbinds every storage buffer the kernel declares.
    void end() const;
    // -1 when the kernel has none of that name.
    [[nodiscard]] int32_t binding(const char* name) const;
    [[nodiscard]] cenda::gl::GLint location(const char* name) const;

    // By name, for passes that own their source: an unknown name is ignored by GL (location -1).
    void bind(const char* name, cenda::gl::GLuint buffer) const;
    void bind_range(const char* name, cenda::gl::GLuint buffer, int64_t offset, int64_t size) const;
    void set(const char* name, uint32_t value) const;
    void set4(const char* name, const float* values, int32_t vectors) const;
    void dispatch(int32_t elements) const;

    std::string name;
    Signature signature;

private:
    cenda::gl::GLuint program_ = 0;
    cenda::gl::GLint saved_ = 0;
};

}  // namespace mason::compute
