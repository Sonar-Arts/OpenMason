// The GL state guard (mason/gl_state.h, gl_guard.hpp).

#include "gl_guard.hpp"

#include "mason/gl_state.h"

#include <algorithm>
#include <array>
#include <string>

namespace gl = cenda::gl;

namespace {

constexpr int kUnits = 48;  // what GL 3.3 guarantees
constexpr int kIndexed = 8;
constexpr size_t kMostText = 64 * 1024;  // findings nobody reads do not pile up

bool g_on = false;
int64_t g_checked = 0;
std::string g_found;
std::string g_reported;

}  // namespace

namespace mason {

namespace {

enum class Kind : uint8_t {
    kProgram,
    kVertexArray,
    kActiveTexture,
    kFramebuffer,
    kViewport,
    kDepth,
    kDepthSwitch,
    kBlend,
    kBlendSwitch,
    kRaster,
    kUnpack,
    kBuffer,
    kIndexedUniform,
    kIndexedStorage,
    kTexture,
    kSampler
};

struct Entry {
    Kind kind;
    const char* name;
    int32_t at;  // unit or binding, -1 for none
    std::array<int32_t, 4> value;

    bool operator==(const Entry& o) const { return value == o.value; }
};

uint32_t reset_bit(Kind kind) {
    switch (kind) {
        case Kind::kProgram: return kResetsProgram;
        case Kind::kVertexArray: return kResetsVertexArray;
        case Kind::kActiveTexture: return kResetsActiveTexture;
        case Kind::kBuffer: return kResetsBuffers;
        case Kind::kTexture:
        case Kind::kSampler: return kResetsTextures;
        case Kind::kIndexedUniform:
        case Kind::kIndexedStorage: return kResetsIndexed;
        case Kind::kDepthSwitch: return kResetsDepth;
        case Kind::kBlendSwitch: return kResetsBlend;
        default: return 0;
    }
}

uint32_t leave_bit(Kind kind) {
    switch (kind) {
        case Kind::kProgram: return kLeavesProgram;
        case Kind::kVertexArray: return kLeavesVertexArray;
        case Kind::kActiveTexture: return kLeavesActiveTexture;
        case Kind::kFramebuffer: return kLeavesFramebuffers;
        case Kind::kViewport: return kLeavesViewport;
        case Kind::kDepth:
        case Kind::kDepthSwitch: return kLeavesDepth;
        case Kind::kBlend:
        case Kind::kBlendSwitch: return kLeavesBlend;
        case Kind::kRaster: return kLeavesRaster;
        case Kind::kBuffer: return kLeavesBuffers;
        case Kind::kTexture:
        case Kind::kSampler: return kLeavesTextures;
        case Kind::kIndexedUniform:
        case Kind::kIndexedStorage: return kLeavesIndexed;
        default: return 0;
    }
}

template <typename T>
bool contains(const std::vector<T>& in, int32_t what) {
    return std::find(in.begin(), in.end(), static_cast<T>(what)) != in.end();
}

}  // namespace

struct StateSnapshot {
    std::vector<Entry> entries;

    void add(Kind kind, const char* name, int32_t at, std::array<int32_t, 4> value) {
        entries.push_back(Entry{kind, name, at, value});
    }

    void integer(Kind kind, const char* name, gl::GLenum what, int32_t at = -1) {
        std::array<int32_t, 4> v{};
        gl::api().glGetIntegerv(what, v.data());
        add(kind, name, at, v);
    }

    void enabled(Kind kind, const char* name, gl::GLenum what) {
        add(kind, name, -1, {gl::api().glIsEnabled(what) != 0 ? 1 : 0});
    }

    void capture() {
        const gl::Api& g = gl::api();
        const bool compute = gl::api43() != nullptr;
        entries.reserve(64 + kUnits * 5);
        integer(Kind::kProgram, "program", gl::CURRENT_PROGRAM);
        integer(Kind::kVertexArray, "vertex array", gl::VERTEX_ARRAY_BINDING);
        integer(Kind::kFramebuffer, "draw framebuffer", gl::DRAW_FRAMEBUFFER_BINDING);
        integer(Kind::kFramebuffer, "read framebuffer", gl::READ_FRAMEBUFFER_BINDING);
        integer(Kind::kViewport, "viewport", gl::VIEWPORT);
        enabled(Kind::kRaster, "scissor test", gl::SCISSOR_TEST);
        enabled(Kind::kRaster, "face culling", gl::CULL_FACE);
        enabled(Kind::kRaster, "polygon offset", gl::POLYGON_OFFSET_FILL);
        std::array<gl::GLfloat, 2> offset{};
        g.glGetFloatv(gl::POLYGON_OFFSET_FACTOR, &offset[0]);
        g.glGetFloatv(gl::POLYGON_OFFSET_UNITS, &offset[1]);
        add(Kind::kRaster, "polygon offset amount", -1,
            {static_cast<int32_t>(offset[0] * 1024.0F), static_cast<int32_t>(offset[1] * 1024.0F)});
        std::array<gl::GLboolean, 4> mask{};
        g.glGetBooleanv(gl::COLOR_WRITEMASK, mask.data());
        add(Kind::kRaster, "colour mask", -1, {mask[0], mask[1], mask[2], mask[3]});
        enabled(Kind::kDepthSwitch, "depth test", gl::DEPTH_TEST);
        integer(Kind::kDepth, "depth func", gl::DEPTH_FUNC);
        std::array<gl::GLboolean, 4> writes{};
        g.glGetBooleanv(gl::DEPTH_WRITEMASK, writes.data());
        add(Kind::kDepthSwitch, "depth writes", -1, {writes[0]});
        enabled(Kind::kBlendSwitch, "blending", gl::BLEND);
        integer(Kind::kBlend, "blend func", gl::BLEND_SRC_RGB);
        integer(Kind::kBlend, "blend func", gl::BLEND_DST_RGB);
        integer(Kind::kBlend, "blend func", gl::BLEND_SRC_ALPHA);
        integer(Kind::kBlend, "blend func", gl::BLEND_DST_ALPHA);
        integer(Kind::kBlend, "blend equation", gl::BLEND_EQUATION_RGB);
        integer(Kind::kBlend, "blend equation", gl::BLEND_EQUATION_ALPHA);
        integer(Kind::kUnpack, "unpack alignment", gl::UNPACK_ALIGNMENT);

        integer(Kind::kBuffer, "array buffer", gl::ARRAY_BUFFER_BINDING);
        integer(Kind::kBuffer, "copy read buffer", gl::COPY_READ_BUFFER);
        integer(Kind::kBuffer, "copy write buffer", gl::COPY_WRITE_BUFFER);
        integer(Kind::kBuffer, "uniform buffer", gl::UNIFORM_BUFFER_BINDING);
        integer(Kind::kBuffer, "texture buffer", gl::TEXTURE_BUFFER);
        integer(Kind::kBuffer, "pixel unpack buffer", 0x88EF);
        integer(Kind::kBuffer, "pixel pack buffer", 0x88ED);
        if (compute) {
            integer(Kind::kBuffer, "storage buffer", gl::SHADER_STORAGE_BUFFER_BINDING);
            integer(Kind::kBuffer, "indirect draw buffer", 0x8F43);
            integer(Kind::kBuffer, "indirect dispatch buffer", gl::DISPATCH_INDIRECT_BUFFER_BINDING);
        }
        for (int i = 0; i < kIndexed; i++) {
            const auto index = static_cast<gl::GLuint>(i);
            std::array<int32_t, 4> v{};
            g.glGetIntegeri_v(gl::UNIFORM_BUFFER_BINDING, index, v.data());
            add(Kind::kIndexedUniform, "uniform buffer at binding", i, v);
            if (!compute) continue;
            v = {};
            g.glGetIntegeri_v(gl::SHADER_STORAGE_BUFFER_BINDING, index, v.data());
            add(Kind::kIndexedStorage, "storage buffer at binding", i, v);
        }

        gl::GLint active = 0;
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
        add(Kind::kActiveTexture, "active texture unit", -1, {active - static_cast<gl::GLint>(gl::TEXTURE0)});
        for (int unit = 0; unit < kUnits; unit++) {
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
            integer(Kind::kTexture, "2D texture", gl::TEXTURE_BINDING_2D, unit);
            integer(Kind::kTexture, "2D array texture", gl::TEXTURE_BINDING_2D_ARRAY, unit);
            integer(Kind::kTexture, "3D texture", gl::TEXTURE_BINDING_3D, unit);
            integer(Kind::kTexture, "buffer texture", gl::TEXTURE_BINDING_BUFFER, unit);
            integer(Kind::kSampler, "sampler", gl::SAMPLER_BINDING, unit);
        }
        g.glActiveTexture(static_cast<gl::GLenum>(active));
    }
};

StateGuard::StateGuard(const char* pass, uint32_t resets, uint32_t leaves)
    : pass_(pass), resets_(resets), leaves_(leaves) {
    if (!g_on || !gl::loaded()) return;
    before_ = std::make_unique<StateSnapshot>();
    before_->capture();
}

StateGuard::~StateGuard() { finish(); }

StateGuard& StateGuard::leaves_unit(int32_t unit) {
    if (before_ != nullptr) units_.push_back(unit);
    return *this;
}

StateGuard& StateGuard::leaves_uniform_buffer(uint32_t binding) {
    if (before_ != nullptr) uniform_buffers_.push_back(binding);
    return *this;
}

StateGuard& StateGuard::resets_unit(int32_t unit) {
    if (before_ != nullptr) reset_units_.push_back(unit);
    return *this;
}

StateGuard& StateGuard::checks_unit(int32_t unit) {
    if (before_ != nullptr) checked_units_.push_back(unit);
    return *this;
}

void StateGuard::cancel() { before_.reset(); }

void StateGuard::finish() {
    if (before_ == nullptr) return;
    const std::unique_ptr<StateSnapshot> before = std::move(before_);
    StateSnapshot after;
    after.capture();
    g_checked++;
    std::string found;
    for (size_t i = 0; i < after.entries.size() && i < before->entries.size(); i++) {
        const Entry& now = after.entries[i];
        const Entry& was = before->entries[i];
        if (now == was) continue;
        const bool of_unit = now.kind == Kind::kTexture || now.kind == Kind::kSampler;
        if ((leaves_ & leave_bit(now.kind)) != 0 && !(of_unit && contains(checked_units_, now.at))) continue;
        const bool may_reset = (resets_ & reset_bit(now.kind)) != 0 || (of_unit && contains(reset_units_, now.at));
        if (may_reset && now.value == std::array<int32_t, 4>{}) continue;
        if (of_unit && contains(units_, now.at)) continue;
        if (now.kind == Kind::kIndexedUniform && contains(uniform_buffers_, now.at)) continue;
        if (!found.empty()) found += "; ";
        found += now.name;
        if (of_unit) found += " on unit";
        if (now.at >= 0) found += " " + std::to_string(now.at);
        const int values = now.kind == Kind::kViewport || now.kind == Kind::kRaster ? 4 : 1;
        for (const Entry* e : {&was, &now}) {
            found += e == &was ? " was" : ", is";
            for (int v = 0; v < values; v++) found += " " + std::to_string(e->value[static_cast<size_t>(v)]);
        }
    }
    if (found.empty() || g_found.size() > kMostText) return;
    if (!g_found.empty()) g_found += '\n';
    g_found += std::string(pass_) + ": " + found;
}

}  // namespace mason

extern "C" {

int32_t mgs_abi_version(void) { return MGS_ABI_VERSION; }

int32_t mgs_guard(int32_t on) {
    g_on = on != 0;
    return 0;
}

int64_t mgs_checked(void) { return g_checked; }

const char* mgs_report(void) {
    g_reported = std::move(g_found);
    g_found.clear();
    return g_reported.c_str();
}

}  // extern "C"
