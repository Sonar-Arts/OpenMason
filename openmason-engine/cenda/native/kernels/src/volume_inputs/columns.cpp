// Column caches (mason/volume_inputs.h, 3).

#include "inputs.hpp"

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"
#include "../render/volume_plan.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <new>
#include <vector>

using namespace mason::volume_inputs;

namespace {

constexpr int32_t kMaxTexels = 4096;
constexpr int32_t kUnits = 80;

struct Grid {
    mvi_column_grid desc{};
    float x = 0, z = 0;  // this frame's corner
    bool due = false;
    // What the targets hold. Compared with the origin it was drawn from: the same corner of another origin is
    // another place.
    bool drawn = false;
    float drawn_x = 0, drawn_z = 0;
    int64_t drawn_origin[2] = {0, 0};
};

struct Target {
    mvi_column_target desc{};
    gl::GLuint texture = 0;
};

struct Pass {
    gl::GLuint program = 0;
    gl::GLuint framebuffer = 0;
    gl::GLint grids_at = -1;
    gl::GLint texels_at = -1;
};

// The host's state around the passes.
class DrawScope {
public:
    explicit DrawScope(const std::vector<Target>& targets) {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_);
        g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_);
        g.glGetIntegerv(gl::VIEWPORT, viewport_);
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &program_);
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &array_);
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_);
        g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask_);
        g.glGetBooleanv(gl::COLOR_WRITEMASK, color_mask_);
        for (size_t i = 0; i < kOff.size(); i++) {
            on_[i] = g.glIsEnabled(kOff[i]) != 0;
            if (on_[i]) g.glDisable(kOff[i]);
        }
        g.glDepthMask(gl::FALSE_);
        g.glColorMask(1, 1, 1, 1);
        for (const Target& t : targets) {
            if (t.desc.unit < 0) continue;
            Unit u{t.desc.unit, 0, 0};
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(u.unit));
            g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &u.texture);
            g.glGetIntegerv(gl::SAMPLER_BINDING, &u.sampler);
            if (u.sampler != 0) g.glBindSampler(static_cast<gl::GLuint>(u.unit), 0);
            units_.push_back(u);
        }
    }
    ~DrawScope() {
        const gl::Api& g = gl::api();
        for (const Unit& u : units_) {
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(u.unit));
            g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(u.texture));
            if (u.sampler != 0) g.glBindSampler(static_cast<gl::GLuint>(u.unit), static_cast<gl::GLuint>(u.sampler));
        }
        g.glActiveTexture(static_cast<gl::GLenum>(active_));
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_));
        g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_));
        g.glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
        for (size_t i = 0; i < kOff.size(); i++) {
            if (on_[i]) g.glEnable(kOff[i]);
        }
        g.glDepthMask(depth_mask_);
        g.glColorMask(color_mask_[0], color_mask_[1], color_mask_[2], color_mask_[3]);
        g.glUseProgram(static_cast<gl::GLuint>(program_));
        g.glBindVertexArray(static_cast<gl::GLuint>(array_));
    }
    DrawScope(const DrawScope&) = delete;
    DrawScope& operator=(const DrawScope&) = delete;

private:
    static constexpr std::array<gl::GLenum, 4> kOff = {gl::DEPTH_TEST, gl::BLEND, gl::CULL_FACE, gl::SCISSOR_TEST};
    struct Unit {
        int32_t unit;
        gl::GLint texture;
        gl::GLint sampler;
    };
    gl::GLint draw_ = 0, read_ = 0, program_ = 0, array_ = 0, active_ = 0;
    gl::GLint viewport_[4] = {};
    gl::GLboolean depth_mask_ = 0;
    gl::GLboolean color_mask_[4] = {};
    std::array<bool, 4> on_{};
    std::vector<Unit> units_;
};

const char* problem_with(const mvi_columns_desc& d) {
    if (d.vert == nullptr || d.frag == nullptr || d.modules == nullptr || d.targets == nullptr || d.grids == nullptr) {
        return "a column cache needs its shaders, targets and grids";
    }
    if (d.pass_count < 1 || d.pass_count > MVI_COLUMN_PASSES || d.target_count < 1 || d.target_count > MVI_COLUMN_TARGETS
        || d.grid_count < 1 || d.grid_count > MVI_COLUMN_GRIDS || d.texels < 1 || d.texels > kMaxTexels) {
        return "a column cache's passes, targets, grids or texels are out of range";
    }
    std::array<int, MVI_COLUMN_PASSES> outputs{};
    int32_t last = 0;
    for (int i = 0; i < d.target_count; i++) {
        const mvi_column_target& t = d.targets[i];
        if (t.pass < last || t.pass >= d.pass_count) return "a column cache's targets are not in the order of its passes";
        last = t.pass;
        if (++outputs[static_cast<size_t>(t.pass)] > MVI_COLUMN_OUTPUTS) return "a column pass has too many targets";
        if (format_of(t.format) == nullptr || t.format == MVI_RGB16F) return "a column target's format cannot be drawn into";
        if (t.max_level < 0 || t.max_level > 12 || t.unit < -1 || t.unit >= kUnits) return "a column target is out of range";
        if (t.max_level > 0 && t.unit < 0) return "a column target with mips needs a unit";
        for (int k = 0; k < i; k++) {
            if (t.unit >= 0 && d.targets[k].unit == t.unit) return "two column targets share a unit";
        }
    }
    for (int p = 0; p < d.pass_count; p++) {
        if (outputs[static_cast<size_t>(p)] == 0) return "a column pass has no target";
        if (d.modules[p] == nullptr) return "a column pass has no module";
    }
    for (int i = 0; i < d.grid_count; i++) {
        const mvi_column_grid& g = d.grids[i];
        if (!(g.texel > 0) || !std::isfinite(g.texel) || g.snap < 1 || g.every < 1) return "a column grid is out of range";
    }
    return nullptr;
}

}  // namespace

struct mvi_columns {
    int32_t texels = 0;
    std::vector<Pass> passes;
    std::vector<Target> targets;
    std::vector<Grid> grids;
    cenda::render::FullscreenTriangle triangle;
    int64_t frame = 0;
    int64_t origin[2] = {0, 0};
    int64_t gpu_bytes = 0;
    bool placed = false;

    ~mvi_columns() {
        if (!gl::loaded()) return;
        const gl::Api& g = gl::api();
        for (const Pass& p : passes) {
            if (p.program != 0) g.glDeleteProgram(p.program);
            if (p.framebuffer != 0) g.glDeleteFramebuffers(1, &p.framebuffer);
        }
        for (const Target& t : targets) {
            if (t.texture != 0) g.glDeleteTextures(1, &t.texture);
        }
        triangle.destroy();
    }

    void make_texture(Target& t) {
        const gl::Api& g = gl::api();
        const Format& f = *format_of(t.desc.format);
        const auto width = texels * static_cast<int32_t>(grids.size());
        g.glGenTextures(1, &t.texture);
        g.glBindTexture(gl::TEXTURE_2D, t.texture);
        g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(f.internal), width, texels, 0, f.layout, f.type, nullptr);
        const bool mips = t.desc.max_level > 0;
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(mips ? gl::LINEAR_MIPMAP_NEAREST : gl::LINEAR));
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
        g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
        int64_t bytes = static_cast<int64_t>(width) * texels * f.texel_bytes;
        if (mips) {
            g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAX_LEVEL, t.desc.max_level);
            g.glGenerateMipmap(gl::TEXTURE_2D);
            bytes += bytes / 3;
        }
        gpu_bytes += bytes;
    }

    bool make_framebuffer(size_t pass) {
        const gl::Api& g = gl::api();
        gl::GLint draw = 0;
        gl::GLint read = 0;
        g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
        g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
        g.glGenFramebuffers(1, &passes[pass].framebuffer);
        g.glBindFramebuffer(gl::FRAMEBUFFER, passes[pass].framebuffer);
        std::vector<gl::GLenum> buffers;
        for (const Target& t : targets) {
            if (t.desc.pass != static_cast<int32_t>(pass)) continue;
            buffers.push_back(gl::COLOR_ATTACHMENT0 + static_cast<gl::GLenum>(buffers.size()));
            g.glFramebufferTexture2D(gl::FRAMEBUFFER, buffers.back(), gl::TEXTURE_2D, t.texture, 0);
        }
        g.glDrawBuffers(static_cast<gl::GLsizei>(buffers.size()), buffers.data());
        const bool whole = g.glCheckFramebufferStatus(gl::FRAMEBUFFER) == gl::FRAMEBUFFER_COMPLETE;
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw));
        g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read));
        return whole;
    }

    void draw_pass(size_t index) {
        const gl::Api& g = gl::api();
        const Pass& pass = passes[index];
        g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, pass.framebuffer);
        g.glUseProgram(pass.program);
        std::array<float, static_cast<size_t>(3 * MVI_COLUMN_GRIDS)> values{};
        for (size_t i = 0; i < grids.size(); i++) {
            values[3 * i] = grids[i].x;
            values[3 * i + 1] = grids[i].z;
            values[3 * i + 2] = grids[i].desc.texel;
        }
        g.glUniform3fv(pass.grids_at, MVI_COLUMN_GRIDS, values.data());
        g.glUniform1i(pass.texels_at, texels);
        // Neighbouring grids that are both due take one draw.
        for (size_t i = 0; i < grids.size();) {
            size_t end = i;
            while (end < grids.size() && grids[end].due) end++;
            if (end > i) {
                g.glViewport(texels * static_cast<int32_t>(i), 0, texels * static_cast<int32_t>(end - i), texels);
                triangle.draw();
            }
            i = end + 1;
        }
        for (const Target& t : targets) {
            if (t.desc.pass != static_cast<int32_t>(index) || t.desc.unit < 0) continue;
            g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(t.desc.unit));
            g.glBindTexture(gl::TEXTURE_2D, t.texture);
            if (t.desc.max_level > 0) g.glGenerateMipmap(gl::TEXTURE_2D);
        }
    }
};

extern "C" {

mvi_columns* mvi_columns_create(const mvi_columns_desc* desc) {
    try {
        cenda::render::clear_error();
        if (const char* problem = desc == nullptr ? "null description" : problem_with(*desc); problem != nullptr) {
            fail(MVI_ERR_ARG, problem);
            return nullptr;
        }
        std::vector<std::string> sources;
        for (int p = 0; p < desc->pass_count; p++) {
            std::string error;
            sources.push_back(cenda::render::volume::assemble(desc->frag, "the column stage", nullptr, "// @volume-module",
                                                              desc->modules[p], error));
            if (sources.back().empty()) {
                fail(MVI_ERR_ARG, error);
                return nullptr;
            }
        }
        if (!cenda::render::require_gl()) return nullptr;
        auto c = std::make_unique<mvi_columns>();
        c->texels = desc->texels;
        for (int i = 0; i < desc->grid_count; i++) {
            c->grids.emplace_back();
            c->grids.back().desc = desc->grids[i];
        }
        const mason::StateGuard guard("column cache create");
        const gl::Api& g = gl::api();
        c->passes.resize(static_cast<size_t>(desc->pass_count));
        for (size_t p = 0; p < c->passes.size(); p++) {
            Pass& pass = c->passes[p];
            pass.program = cenda::render::link_program(desc->vert, sources[p].c_str(), "volume columns");
            if (pass.program == 0) return nullptr;
            pass.grids_at = g.glGetUniformLocation(pass.program, "uVolColumnGrid");
            pass.texels_at = g.glGetUniformLocation(pass.program, "uVolColumnTexels");
        }
        {
            const TextureScope scope(gl::TEXTURE_2D);
            for (int i = 0; i < desc->target_count; i++) {
                c->targets.emplace_back();
                c->targets.back().desc = desc->targets[i];
                c->make_texture(c->targets.back());
            }
        }
        for (size_t p = 0; p < c->passes.size(); p++) {
            if (!c->make_framebuffer(p)) {
                fail(MVI_ERR_GL, "a column pass' framebuffer is incomplete");
                return nullptr;
            }
        }
        return c->triangle.create() ? c.release() : nullptr;
    } catch (const std::exception& e) {
        fail(MVI_ERR_STATE, e.what());
        return nullptr;
    }
}

void mvi_columns_destroy(mvi_columns* columns) { delete columns; }

int32_t mvi_columns_programs(const mvi_columns* columns, uint32_t* out, int32_t capacity) {
    if (columns == nullptr || out == nullptr || capacity < static_cast<int32_t>(columns->passes.size())) {
        return fail(MVI_ERR_ARG, "no room for the programs");
    }
    for (const Pass& p : columns->passes) *out++ = p.program;
    return static_cast<int32_t>(columns->passes.size());
}

int32_t mvi_columns_textures(const mvi_columns* columns, uint32_t* out, int32_t capacity) {
    if (columns == nullptr || out == nullptr || capacity < static_cast<int32_t>(columns->targets.size())) {
        return fail(MVI_ERR_ARG, "no room for the textures");
    }
    for (const Target& t : columns->targets) *out++ = t.texture;
    return static_cast<int32_t>(columns->targets.size());
}

int64_t mvi_columns_gpu_bytes(const mvi_columns* columns) { return columns != nullptr ? columns->gpu_bytes : 0; }

int32_t mvi_columns_place(mvi_columns* columns, const int64_t origin[3], float center_x, float center_z, float* corners) {
    if (columns == nullptr || origin == nullptr || corners == nullptr || !std::isfinite(center_x) || !std::isfinite(center_z)) {
        return fail(MVI_ERR_ARG, "a column cache cannot be placed there");
    }
    columns->origin[0] = origin[0];
    columns->origin[1] = origin[2];
    int32_t due = 0;
    for (size_t i = 0; i < columns->grids.size(); i++) {
        Grid& g = columns->grids[i];
        const float half = static_cast<float>(columns->texels) * g.desc.texel * 0.5F;
        const float step = static_cast<float>(g.desc.snap) * g.desc.texel;
        g.x = std::floor((center_x - half) / step) * step;
        g.z = std::floor((center_z - half) / step) * step;
        g.due = !g.drawn || g.x != g.drawn_x || g.z != g.drawn_z || g.drawn_origin[0] != origin[0]
                || g.drawn_origin[1] != origin[2] || columns->frame % g.desc.every == 0;
        if (g.due) due |= 1 << i;
        *corners++ = g.x;
        *corners++ = g.z;
    }
    columns->frame++;
    columns->placed = true;
    return due;
}

int32_t mvi_columns_draw(mvi_columns* columns) {
    try {
        cenda::render::clear_error();
        if (columns == nullptr) return fail(MVI_ERR_ARG, "null columns");
        if (!columns->placed) return fail(MVI_ERR_STATE, "a column cache is placed once before each draw");
        columns->placed = false;
        const mason::StateGuard guard("column cache");
        const DrawScope scope(columns->targets);
        for (size_t p = 0; p < columns->passes.size(); p++) columns->draw_pass(p);
        for (Grid& g : columns->grids) {
            if (!g.due) continue;
            g.drawn = true;
            g.drawn_x = g.x;
            g.drawn_z = g.z;
            std::copy_n(columns->origin, 2, g.drawn_origin);
        }
        return MVI_OK;
    } catch (const std::exception& e) {
        return fail(MVI_ERR_STATE, e.what());
    }
}

}  // extern "C"
