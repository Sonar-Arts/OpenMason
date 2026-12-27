// The debug-draw pass (mdd_pass): a buffer's lines in one upload and one call, its models through the model pass.

#include "buffer.hpp"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>

using namespace mason::debug_draw;
namespace gl = cenda::gl;

namespace {

// Attributes 0 .. 3.
struct Vertex {
    float from[3];
    float to[3];
    uint32_t color;
    float width;
};
static_assert(sizeof(Vertex) == 32);

// What a draw changes of the host's state.
class SavedState {
public:
    SavedState() {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &program_);
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array_);
        g.glGetIntegerv(gl::DEPTH_FUNC, &depth_func_);
        g.glGetIntegerv(gl::POLYGON_MODE, mode_);
        g.glGetIntegerv(gl::BLEND_SRC_RGB, &blend_[0]);
        g.glGetIntegerv(gl::BLEND_DST_RGB, &blend_[1]);
        g.glGetIntegerv(gl::BLEND_SRC_ALPHA, &blend_[2]);
        g.glGetIntegerv(gl::BLEND_DST_ALPHA, &blend_[3]);
        g.glGetBooleanv(gl::DEPTH_WRITEMASK, &writes_);
        tested_ = g.glIsEnabled(gl::DEPTH_TEST) != 0;
        culled_ = g.glIsEnabled(gl::CULL_FACE) != 0;
        blended_ = g.glIsEnabled(gl::BLEND) != 0;
    }
    ~SavedState() {
        const gl::Api& g = gl::api();
        const auto put = [&](gl::GLenum what, bool on) { on ? g.glEnable(what) : g.glDisable(what); };
        put(gl::DEPTH_TEST, tested_);
        put(gl::CULL_FACE, culled_);
        put(gl::BLEND, blended_);
        g.glDepthMask(writes_);
        g.glDepthFunc(static_cast<gl::GLenum>(depth_func_));
        g.glPolygonMode(gl::FRONT_AND_BACK, static_cast<gl::GLenum>(mode_[0]));
        g.glBlendFuncSeparate(static_cast<gl::GLenum>(blend_[0]), static_cast<gl::GLenum>(blend_[1]),
                              static_cast<gl::GLenum>(blend_[2]), static_cast<gl::GLenum>(blend_[3]));
        g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array_));
        g.glUseProgram(static_cast<gl::GLuint>(program_));
    }
    SavedState(const SavedState&) = delete;
    SavedState& operator=(const SavedState&) = delete;

private:
    gl::GLint program_ = 0, vertex_array_ = 0, depth_func_ = 0;
    gl::GLint mode_[2] = {};
    gl::GLint blend_[4] = {};
    gl::GLboolean writes_ = 0;
    bool tested_ = false, culled_ = false, blended_ = false;
};

void multiply(const float a[16], const float b[16], float out[16]) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            float sum = 0;
            for (int k = 0; k < 4; k++) sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
    }
}

// Lines relative to the view's origin; one that is not finite there is left out.
void pack(const std::vector<Line>& lines, const double origin[3], std::vector<Vertex>& out) {
    out.clear();
    out.reserve(lines.size());
    for (const Line& line : lines) {
        Vertex v;
        bool finite = true;
        for (int a = 0; a < 3; a++) {
            v.from[a] = static_cast<float>(line.from[a] - origin[a]);
            v.to[a] = static_cast<float>(line.to[a] - origin[a]);
            finite = finite && std::isfinite(v.from[a]) && std::isfinite(v.to[a]);
        }
        if (!finite) continue;
        v.color = line.color;
        v.width = line.width;
        out.push_back(v);
    }
}

int32_t draw_model(const Model& m, const mdd_view& view, mmd_pass* models) {
    mmd_view camera{};
    std::copy_n(view.view, 16, camera.view);
    std::copy_n(view.projection, 16, camera.projection);
    float place[16];
    std::copy_n(m.model, 16, place);
    // The pose is relative to its own origin.
    for (int a = 0; a < 3; a++) place[12 + a] += static_cast<float>(m.origin[a] - view.origin[a]);
    mmd_draw d = m.draw;
    d.joints = m.joints.data();
    d.weights = d.weights != nullptr ? m.weights.data() : nullptr;
    d.parts = d.parts != nullptr ? m.parts.data() : nullptr;
    d.model = place;
    return mmd_draw_flat(models, &camera, &d, m.color, m.through ? MMD_WIRE_THROUGH : MMD_WIRE_TESTED);
}

}  // namespace

struct mdd_pass {
    gl::GLuint program = 0, vertex_array = 0, buffer = 0;
    gl::GLint view_projection = -1, viewport = -1;
    std::vector<Vertex> vertices;

    void draw_lines(const mdd_view& view) const;
};

void mdd_pass::draw_lines(const mdd_view& view) const {
    const gl::Api& g = gl::api();
    const SavedState state;
    gl::GLint port[4] = {};
    g.glGetIntegerv(gl::VIEWPORT, port);
    g.glEnable(gl::DEPTH_TEST);
    g.glDepthFunc(gl::LESS);
    g.glDepthMask(0);
    g.glDisable(gl::CULL_FACE);
    g.glPolygonMode(gl::FRONT_AND_BACK, gl::FILL);
    g.glEnable(gl::BLEND);
    g.glBlendFuncSeparate(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA, gl::ONE, gl::ONE_MINUS_SRC_ALPHA);

    float combined[16];
    multiply(view.projection, view.view, combined);
    g.glUseProgram(program);
    g.glUniformMatrix4fv(view_projection, 1, gl::FALSE_, combined);
    g.glUniform2f(viewport, static_cast<float>(std::max(port[2], 1)), static_cast<float>(std::max(port[3], 1)));
    g.glBindVertexArray(vertex_array);
    g.glBindBuffer(gl::ARRAY_BUFFER, buffer);
    // A new store each time: the last one may still be read.
    g.glBufferData(gl::ARRAY_BUFFER, static_cast<gl::GLsizeiptr>(vertices.size() * sizeof(Vertex)), vertices.data(),
                   gl::STREAM_DRAW);
    g.glDrawArraysInstanced(gl::TRIANGLE_STRIP, 0, 4, static_cast<gl::GLsizei>(vertices.size()));
    g.glBindBuffer(gl::ARRAY_BUFFER, 0);
}

extern "C" {

mdd_pass* mdd_pass_create(const char* vertex, const char* fragment) {
    if (vertex == nullptr || fragment == nullptr) {
        fail(MDD_ERR_ARG, "null shader");
        return nullptr;
    }
    if (!gl::loaded()) {
        fail(MDD_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
        return nullptr;
    }
    mdd_pass* pass = nullptr;
    contained([&] {
        auto made = std::make_unique<mdd_pass>();
        const gl::Api& g = gl::api();
        made->program = cenda::render::link_program(vertex, fragment, "debug lines");
        if (made->program == 0) return fail(MDD_ERR_GL, cenda::render::last_error());
        made->view_projection = g.glGetUniformLocation(made->program, "u_viewProjection");
        made->viewport = g.glGetUniformLocation(made->program, "u_viewport");

        gl::GLint before = 0, buffer_before = 0;
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &before);
        g.glGetIntegerv(gl::ARRAY_BUFFER_BINDING, &buffer_before);
        g.glGenVertexArrays(1, &made->vertex_array);
        g.glGenBuffers(1, &made->buffer);
        g.glBindVertexArray(made->vertex_array);
        g.glBindBuffer(gl::ARRAY_BUFFER, made->buffer);
        const auto attribute = [&](gl::GLuint at, gl::GLint size, gl::GLenum type, gl::GLboolean normalized, size_t offset) {
            g.glVertexAttribPointer(at, size, type, normalized, sizeof(Vertex), reinterpret_cast<const void*>(offset));
            g.glVertexAttribDivisor(at, 1);
            g.glEnableVertexAttribArray(at);
        };
        attribute(0, 3, gl::FLOAT, 0, offsetof(Vertex, from));
        attribute(1, 3, gl::FLOAT, 0, offsetof(Vertex, to));
        attribute(2, 4, gl::UNSIGNED_BYTE, 1, offsetof(Vertex, color));
        attribute(3, 1, gl::FLOAT, 0, offsetof(Vertex, width));
        g.glBindVertexArray(static_cast<gl::GLuint>(before));
        g.glBindBuffer(gl::ARRAY_BUFFER, static_cast<gl::GLuint>(buffer_before));
        pass = made.release();
        return static_cast<int32_t>(MDD_OK);
    });
    return pass;
}

void mdd_pass_destroy(mdd_pass* pass) {
    if (pass == nullptr) return;
    const gl::Api& g = gl::api();
    g.glDeleteProgram(pass->program);
    g.glDeleteVertexArrays(1, &pass->vertex_array);
    g.glDeleteBuffers(1, &pass->buffer);
    delete pass;
}

int32_t mdd_draw(mdd_pass* pass, mdd_buffer* buffer, const mdd_view* view, mmd_pass* models) {
    if (pass == nullptr || buffer == nullptr || view == nullptr) return fail(MDD_ERR_ARG, "null pass, buffer or view");
    return contained([&] {
        int32_t calls = 0, error = MDD_OK;
        {
            const std::lock_guard lock(buffer->mutex);
            pack(buffer->lines, view->origin, pass->vertices);
            buffer->shown = buffer->lines.size();
            for (const Model& m : buffer->models) {
                if (models == nullptr) break;
                const int32_t drawn = draw_model(m, *view, models);
                if (drawn < 0) error = fail(drawn == MMD_ERR_ARG ? MDD_ERR_ARG : MDD_ERR_GL, mmd_last_error());
                else calls += drawn;
            }
        }
        if (!pass->vertices.empty()) {
            const mason::StateGuard guard("debug lines", mason::kResetsBuffers);
            pass->draw_lines(*view);
            calls++;
        }
        return error != MDD_OK ? error : calls;
    });
}

}  // extern "C"
