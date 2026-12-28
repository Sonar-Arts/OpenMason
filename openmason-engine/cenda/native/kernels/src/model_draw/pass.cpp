// The model pass (mmd_pass): one model, or many instances of it, lit, flat or as a wireframe.

#include "mesh.hpp"
#include "plan.hpp"

#include "mason/atmosphere.h"

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

using namespace mason::model_draw;

namespace {

// Texels every GL gives a buffer texture.
constexpr int32_t kStreamTexels = 65536;

// Poses on their way to the GPU, one after another in buffer textures ("pages"). What a draw may still read is never
// written: a full page is fenced and written again only once the GPU is past it; until then another page takes over.
// (Asking glBufferData for a new store instead is not enough: NVIDIA's driver let an unsynchronized map write into the
// store the last draw had yet to read.)
class PoseStream {
public:
    // Texels for `first` and `second` in one piece; returns where they begin in texture().
    int32_t put(const float* first, int32_t first_texels, const float* second, int32_t second_texels) {
        const gl::Api& g = gl::api();
        const int32_t texels = first_texels + second_texels;
        if (pages_.empty() || used_ + texels > kStreamTexels) turn_page();
        g.glBindBuffer(gl::TEXTURE_BUFFER, pages_[page_].buffer);
        const int32_t at = used_;
        const auto offset = static_cast<gl::GLsizeiptr>(at) * 16;
        const auto split = static_cast<gl::GLsizeiptr>(first_texels) * 16;
        const auto rest = static_cast<gl::GLsizeiptr>(second_texels) * 16;
        void* to = g.glMapBufferRange(gl::TEXTURE_BUFFER, offset, split + rest,
                                      gl::MAP_WRITE_BIT | gl::MAP_INVALIDATE_RANGE_BIT | gl::MAP_UNSYNCHRONIZED_BIT);
        if (to != nullptr) {
            std::memcpy(to, first, static_cast<size_t>(split));
            if (rest > 0) std::memcpy(static_cast<unsigned char*>(to) + split, second, static_cast<size_t>(rest));
        }
        if (to == nullptr || g.glUnmapBuffer(gl::TEXTURE_BUFFER) == 0) {
            g.glBufferSubData(gl::TEXTURE_BUFFER, offset, split, first);
            if (rest > 0) g.glBufferSubData(gl::TEXTURE_BUFFER, offset + split, rest, second);
        }
        g.glBindBuffer(gl::TEXTURE_BUFFER, 0);
        used_ += texels;
        return at;
    }
    [[nodiscard]] gl::GLuint texture() const { return pages_[page_].texture; }
    void destroy() {
        const gl::Api& g = gl::api();
        for (Page& p : pages_) {
            if (p.fence != nullptr) g.glDeleteSync(p.fence);
            g.glDeleteTextures(1, &p.texture);
            g.glDeleteBuffers(1, &p.buffer);
        }
        pages_.clear();
        page_ = 0;
        used_ = 0;
    }

private:
    struct Page {
        gl::GLuint buffer = 0;
        gl::GLuint texture = 0;
        gl::GLsync fence = nullptr;  // behind the last draw that reads the page
    };
    static constexpr size_t kMostPages = 64;  // 1 MiB each; past that a page is waited for

    void turn_page() {
        const gl::Api& g = gl::api();
        used_ = 0;
        if (!pages_.empty()) {
            pages_[page_].fence = g.glFenceSync(gl::SYNC_GPU_COMMANDS_COMPLETE, 0);
            // Pages are used in turn, so the next one is the one left longest ago.
            const size_t oldest = (page_ + 1) % pages_.size();
            gl::GLsync& fence = pages_[oldest].fence;
            const gl::GLuint64 patience = pages_.size() < kMostPages ? 0 : 1'000'000'000;
            const gl::GLenum status = g.glClientWaitSync(fence, gl::SYNC_FLUSH_COMMANDS_BIT, patience);
            if (status == gl::ALREADY_SIGNALED || status == gl::CONDITION_SATISFIED || pages_.size() >= kMostPages) {
                g.glDeleteSync(fence);
                fence = nullptr;
                page_ = oldest;
                return;
            }
            page_++;
        }
        Page fresh;
        g.glGenBuffers(1, &fresh.buffer);
        g.glGenTextures(1, &fresh.texture);
        g.glBindBuffer(gl::TEXTURE_BUFFER, fresh.buffer);
        g.glBufferData(gl::TEXTURE_BUFFER, gl::GLsizeiptr{kStreamTexels} * 16, nullptr, gl::STREAM_DRAW);
        g.glBindTexture(gl::TEXTURE_BUFFER, fresh.texture);
        g.glTexBuffer(gl::TEXTURE_BUFFER, gl::RGBA32F, fresh.buffer);
        pages_.insert(pages_.begin() + static_cast<std::ptrdiff_t>(page_), fresh);
    }

    std::vector<Page> pages_;
    size_t page_ = 0;
    int32_t used_ = 0;
};

// A uniform that is only sent when it changes. Nobody but the pass sets these.
template <size_t N>
class Uniform {
public:
    void find(gl::GLuint program, const char* name) { at_ = gl::api().glGetUniformLocation(program, name); }
    void set(const float* v) {
        if (at_ < 0 || (known_ && std::memcmp(last_.data(), v, sizeof(last_)) == 0)) return;
        std::copy_n(v, N, last_.data());
        known_ = true;
        const gl::Api& g = gl::api();
        if constexpr (N == 1) g.glUniform1f(at_, v[0]);
        if constexpr (N == 3) g.glUniform3f(at_, v[0], v[1], v[2]);
        if constexpr (N == 4) g.glUniform4f(at_, v[0], v[1], v[2], v[3]);
        if constexpr (N == 12) g.glUniform3fv(at_, 4, v);
        if constexpr (N == 16) g.glUniformMatrix4fv(at_, 1, gl::FALSE_, v);
    }

private:
    gl::GLint at_ = -1;
    bool known_ = false;
    std::array<float, N> last_{};
};

class Switch {
public:
    void find(gl::GLuint program, const char* name) { at_ = gl::api().glGetUniformLocation(program, name); }
    void set(int32_t v) {
        if (at_ < 0 || (known_ && last_ == v)) return;
        last_ = v;
        known_ = true;
        gl::api().glUniform1i(at_, v);
    }

private:
    gl::GLint at_ = -1;
    bool known_ = false;
    int32_t last_ = 0;
};

// The names skin.glsl, morph.glsl and normal.glsl give what a mesh brings along.
struct Program {
    gl::GLuint id = 0;
    Uniform<16> view, projection, model;
    Switch skinned, stride, base, rigid, morphed, morph_normals, has_normals, rings;

    bool make(const char* vertex, const char* fragment, const char* label) {
        id = cenda::render::link_program(vertex, fragment, label);
        if (id == 0) {
            set_error(cenda::render::last_error());
            return false;
        }
        const gl::Api& g = gl::api();
        g.glUseProgram(id);
        view.find(id, "view");
        projection.find(id, "projection");
        model.find(id, "model");
        skinned.find(id, "u_skinned");
        stride.find(id, "u_jointStride");
        base.find(id, "u_jointBase");
        rigid.find(id, "u_rigidJoint");
        morphed.find(id, "u_morphed");
        morph_normals.find(id, "u_morphNormals");
        has_normals.find(id, "u_hasNormals");
        rings.find(id, "u_ringNormals");
        int32_t unit = MMD_UNIT_JOINTS;
        for (const char* name : {"u_jointPalette", "u_skinInfluences", "u_morphDeltas", "u_morphNormalDeltas",
                                 "u_morphWeights", "u_ringRanges", "u_ringData", "u_restPositions", "u_skinRanges"}) {
            sampler(name, unit++);
        }
        skinned.set(1);
        return true;
    }
    void sampler(const char* name, int32_t unit) const {
        const gl::GLint at = gl::api().glGetUniformLocation(id, name);
        if (at >= 0) gl::api().glUniform1i(at, unit);
    }
    void destroy() {
        if (id != 0) gl::api().glDeleteProgram(id);
        id = 0;
    }
};

// What a draw changes of the host's state.
class SavedState {
public:
    SavedState() {
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &program_);
        g.glGetIntegerv(gl::VERTEX_ARRAY_BINDING, &vertex_array_);
        g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active_);
        g.glGetIntegerv(gl::DEPTH_FUNC, &depth_func_);
        tested_ = g.glIsEnabled(gl::DEPTH_TEST) != 0;
        culled_ = g.glIsEnabled(gl::CULL_FACE) != 0;
    }
    ~SavedState() {
        const gl::Api& g = gl::api();
        g.glDepthFunc(static_cast<gl::GLenum>(depth_func_));
        if (!tested_) g.glDisable(gl::DEPTH_TEST);
        if (culled_) g.glEnable(gl::CULL_FACE);
        g.glBindVertexArray(static_cast<gl::GLuint>(vertex_array_));
        g.glUseProgram(static_cast<gl::GLuint>(program_));
        g.glActiveTexture(static_cast<gl::GLenum>(active_));
    }
    SavedState(const SavedState&) = delete;
    SavedState& operator=(const SavedState&) = delete;

private:
    gl::GLint program_ = 0, vertex_array_ = 0, active_ = 0, depth_func_ = 0;
    bool tested_ = false, culled_ = false;
};

class SavedAlbedo {
public:
    SavedAlbedo() {
        const gl::Api& g = gl::api();
        g.glActiveTexture(gl::TEXTURE0 + MMD_UNIT_ALBEDO);
        g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &texture_);
        g.glGetIntegerv(gl::SAMPLER_BINDING, &sampler_);
        // A sampler object the host left would override how the model's pictures are filtered.
        if (sampler_ != 0) g.glBindSampler(MMD_UNIT_ALBEDO, 0);
    }
    ~SavedAlbedo() {
        const gl::Api& g = gl::api();
        g.glActiveTexture(gl::TEXTURE0 + MMD_UNIT_ALBEDO);
        g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(texture_));
        if (sampler_ != 0) g.glBindSampler(MMD_UNIT_ALBEDO, static_cast<gl::GLuint>(sampler_));
    }
    SavedAlbedo(const SavedAlbedo&) = delete;
    SavedAlbedo& operator=(const SavedAlbedo&) = delete;

private:
    gl::GLint texture_ = 0, sampler_ = 0;
};

class Blended {
public:
    explicit Blended(bool on) : on_(on) {
        if (!on_) return;
        const gl::Api& g = gl::api();
        was_ = g.glIsEnabled(gl::BLEND) != 0;
        g.glGetBooleanv(gl::DEPTH_WRITEMASK, &writes_);
        g.glGetIntegerv(gl::BLEND_SRC_RGB, &func_[0]);
        g.glGetIntegerv(gl::BLEND_DST_RGB, &func_[1]);
        g.glGetIntegerv(gl::BLEND_SRC_ALPHA, &func_[2]);
        g.glGetIntegerv(gl::BLEND_DST_ALPHA, &func_[3]);
        g.glEnable(gl::BLEND);
        g.glBlendFuncSeparate(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA, gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
        g.glDepthMask(0);  // what is seen through must not hide what is drawn behind it later
    }
    ~Blended() {
        if (!on_) return;
        const gl::Api& g = gl::api();
        g.glDepthMask(writes_);
        g.glBlendFuncSeparate(static_cast<gl::GLenum>(func_[0]), static_cast<gl::GLenum>(func_[1]),
                              static_cast<gl::GLenum>(func_[2]), static_cast<gl::GLenum>(func_[3]));
        if (!was_) g.glDisable(gl::BLEND);
    }
    Blended(const Blended&) = delete;
    Blended& operator=(const Blended&) = delete;

private:
    bool on_;
    bool was_ = false;
    gl::GLboolean writes_ = 0;
    gl::GLint func_[4] = {};
};

class Lines {
public:
    explicit Lines(int32_t wireframe) : on_(wireframe != MMD_FILLED), tested_(wireframe == MMD_WIRE_TESTED) {
        if (!on_) return;
        const gl::Api& g = gl::api();
        g.glGetIntegerv(gl::POLYGON_MODE, mode_);
        g.glGetFloatv(gl::LINE_WIDTH, &width_);
        if (tested_) {
            // In front of the faces they belong to, whoever drew those.
            g.glGetFloatv(gl::POLYGON_OFFSET_FACTOR, &offset_[0]);
            g.glGetFloatv(gl::POLYGON_OFFSET_UNITS, &offset_[1]);
            g.glEnable(gl::POLYGON_OFFSET_LINE);
            g.glPolygonOffset(-1.0F, -2.0F);
        } else {
            g.glDisable(gl::DEPTH_TEST);
        }
        g.glPolygonMode(gl::FRONT_AND_BACK, gl::LINE);
        // A forward-compatible context refuses lines wider than a pixel.
        constexpr gl::GLint forward_compatible = 1;
        gl::GLint flags = 0;
        g.glGetIntegerv(gl::CONTEXT_FLAGS, &flags);
        if ((flags & forward_compatible) == 0) g.glLineWidth(1.5F);
    }
    // Returns the depth test itself: SavedState only takes it away.
    ~Lines() {
        if (!on_) return;
        const gl::Api& g = gl::api();
        g.glPolygonMode(gl::FRONT_AND_BACK, static_cast<gl::GLenum>(mode_[0]));
        g.glLineWidth(width_);
        if (tested_) {
            g.glDisable(gl::POLYGON_OFFSET_LINE);
            g.glPolygonOffset(offset_[0], offset_[1]);
        }
        g.glEnable(gl::DEPTH_TEST);
    }
    Lines(const Lines&) = delete;
    Lines& operator=(const Lines&) = delete;

private:
    bool on_, tested_;
    gl::GLint mode_[2] = {0, 0};
    gl::GLfloat width_ = 1;
    gl::GLfloat offset_[2] = {0, 0};
};

// The fog block's binding point (matm_fog_create's default) and more bytes than it has.
constexpr gl::GLuint kFogBinding = 0;
constexpr gl::GLsizeiptr kFogBytes = 1024;

constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr float kPlainLook[4] = {1, 0, 0, 0};

int32_t check(const mmd_pass* pass, const mmd_view* view, const mmd_draw* d) {
    if (pass == nullptr || view == nullptr || d == nullptr) return fail(MMD_ERR_ARG, "null pass, view or draw");
    if (d->mesh == nullptr || d->plan == nullptr || !d->plan->has_view(d->mask)) {
        return fail(MMD_ERR_ARG, "null mesh or plan, or no such mask");
    }
    if (d->instances < 1 || d->joints == nullptr || d->joint_count < 1) return fail(MMD_ERR_ARG, "no instance, or no joints");
    if (d->joint_count > (kStreamTexels - 1) / 4) return fail(MMD_ERR_ARG, "more joints than a pose can have");
    if (d->mesh->skin_count == 0 && d->joint_count < d->plan->part_count) {
        return fail(MMD_ERR_ARG, "a mesh without a skin needs a joint for each part");
    }
    if (d->material_count < 0 || (d->material_count > 0 && d->materials == nullptr) || d->part_words < 0
        || d->weight_count < 0) {
        return fail(MMD_ERR_ARG, "bad materials, parts or weights");
    }
    return require_gl();
}

}  // namespace

struct mmd_pass {
    struct Lit : Program {
        Uniform<3> camera, key;
        Uniform<1> ambient, sky, glow, transition;
        Uniform<4> color, look;
        Uniform<12> tints;
        Switch fog, textured, dye, lights;
    };

    Lit lit;
    Program flat;
    Uniform<4> flat_color;
    PoseStream poses;
    std::vector<float> light_texels;
    gl::GLuint no_fog = 0;

    // The lit program declares the frame's fog: something has to stand behind the block even where there is no
    // frame (an editor), or what the draw does is undefined.
    void back_fog_block();
    void bind_mesh(Program& p, const mmd_draw& d) const;
    // Uploads the poses in as many pieces as they need and calls draw(instances) for each.
    template <typename Draw>
    void each_piece(Program& p, const mmd_draw& d, bool with_light, Draw draw);
    // For every part that draws: begin(part), then its ranges.
    template <typename Batch>
    void each_batch(Program& p, const mmd_draw& d, const mmd_plan::List& list, Batch batch) const;
};

void mmd_pass::back_fog_block() {
    const gl::Api& g = gl::api();
    gl::GLint bound = 0;
    g.glGetIntegeri_v(gl::UNIFORM_BUFFER_BINDING, kFogBinding, &bound);
    if (bound != 0) return;
    gl::GLint generic = 0;
    g.glGetIntegerv(gl::UNIFORM_BUFFER_BINDING, &generic);
    if (no_fog == 0) {
        const std::vector<unsigned char> nothing(static_cast<size_t>(kFogBytes));
        g.glGenBuffers(1, &no_fog);
        g.glBindBuffer(gl::UNIFORM_BUFFER, no_fog);
        g.glBufferData(gl::UNIFORM_BUFFER, kFogBytes, nothing.data(), gl::STATIC_DRAW);
    }
    g.glBindBufferBase(gl::UNIFORM_BUFFER, kFogBinding, no_fog);
    g.glBindBuffer(gl::UNIFORM_BUFFER, static_cast<gl::GLuint>(generic));
}

void mmd_pass::bind_mesh(Program& p, const mmd_draw& d) const {
    const gl::Api& g = gl::api();
    const mmd_mesh& mesh = *d.mesh;
    for (int t = 0; t < mmd_mesh::kTextures; t++) {
        if (mesh.textures[t].texture == 0) continue;
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(MMD_UNIT_INFLUENCES + t));
        g.glBindTexture(gl::TEXTURE_BUFFER, mesh.textures[t].texture);
    }
    p.model.set(d.model != nullptr ? d.model : kIdentity);
    p.stride.set(d.joint_count);
    p.morphed.set(mesh.morphs != nullptr ? 1 : 0);
    p.morph_normals.set(mesh.textures[mmd_mesh::kRecordNormals].texture != 0 ? 1 : 0);
    p.has_normals.set(mesh.normal_count > 0 ? 1 : 0);
    p.rings.set(mesh.has_rings() ? 1 : 0);
    g.glBindVertexArray(mesh.vertex_array);
}

template <typename Draw>
void mmd_pass::each_piece(Program& p, const mmd_draw& d, bool with_light, Draw draw) {
    const gl::Api& g = gl::api();
    const int32_t texels = d.joint_count * 4 + (with_light ? 1 : 0);
    const int32_t most = kStreamTexels / texels;
    for (int32_t first = 0; first < d.instances; first += most) {
        const int32_t n = std::min(most, d.instances - first);
        const int32_t joint_texels = n * d.joint_count * 4;
        if (with_light) {
            light_texels.assign(static_cast<size_t>(n) * 4, 0.0F);
            for (size_t i = 0; i < static_cast<size_t>(n); i++) {
                std::copy_n(d.light + (static_cast<size_t>(first) + i) * 2, 2, light_texels.data() + i * 4);
            }
        }
        g.glActiveTexture(gl::TEXTURE0 + MMD_UNIT_JOINTS);
        const int32_t at = poses.put(d.joints + static_cast<size_t>(first) * static_cast<size_t>(d.joint_count) * 16,
                                     joint_texels, light_texels.data(), with_light ? n : 0);
        g.glBindTexture(gl::TEXTURE_BUFFER, poses.texture());
        p.base.set(at);
        draw(n, at + joint_texels);
    }
}

template <typename Batch>
void mmd_pass::each_batch(Program& p, const mmd_draw& d, const mmd_plan::List& list, Batch batch) const {
    for (int32_t part = 0; part < d.plan->part_count; part++) {
        if (!part_draws(d.parts, d.part_words, part)) continue;
        const int32_t from = list.starts[static_cast<size_t>(part)];
        const int32_t to = list.starts[static_cast<size_t>(part) + 1];
        if (from == to) continue;
        p.rigid.set(d.mesh->skin_count == 0 ? part + 1 : 0);
        for (int32_t i = from; i < to; i++) batch(part, list.batches[static_cast<size_t>(i)]);
    }
}

namespace {

void draw_range(const mmd_batch& b, int32_t instances) {
    const gl::Api& g = gl::api();
    const void* offset = reinterpret_cast<const void*>(static_cast<intptr_t>(b.first) * 4);
    if (instances == 1) {
        g.glDrawElements(gl::TRIANGLES, b.count, gl::UNSIGNED_INT, offset);
    } else {
        g.glDrawElementsInstanced(gl::TRIANGLES, b.count, gl::UNSIGNED_INT, offset, instances);
    }
}

mason::StateGuard& own_units(mason::StateGuard& guard) {
    for (int32_t u = MMD_UNIT_DYE; u <= MMD_UNIT_SKIN_RANGES; u++) guard.leaves_unit(u);
    return guard;
}

}  // namespace

extern "C" {

mmd_pass* mmd_pass_create(const mmd_pass_desc* desc) {
    if (desc == nullptr || desc->lit_vertex == nullptr || desc->lit_fragment == nullptr || desc->flat_vertex == nullptr
        || desc->flat_fragment == nullptr) {
        fail(MMD_ERR_ARG, "null description or shader");
        return nullptr;
    }
    if (require_gl() != MMD_OK) return nullptr;
    mmd_pass* pass = nullptr;
    contained([&] {
        auto made = std::make_unique<mmd_pass>();
        const gl::Api& g = gl::api();
        gl::GLint before = 0;
        g.glGetIntegerv(gl::CURRENT_PROGRAM, &before);
        const bool ok = made->lit.make(desc->lit_vertex, desc->lit_fragment, "lit model")
                     && made->flat.make(desc->flat_vertex, desc->flat_fragment, "flat model");
        if (ok) {
            made->flat_color.find(made->flat.id, "u_color");
            mmd_pass::Lit& lit = made->lit;
            g.glUseProgram(lit.id);
            const gl::GLuint fog = g.glGetUniformBlockIndex(lit.id, "MasonFog");
            if (fog != gl::INVALID_INDEX) g.glUniformBlockBinding(lit.id, fog, kFogBinding);
            lit.sampler("u_albedo", MMD_UNIT_ALBEDO);
            lit.sampler("u_dyeMask", MMD_UNIT_DYE);
            lit.sampler("masonFogMap", MATM_FOG_MAP_UNIT);
            lit.camera.find(lit.id, "u_cameraPos");
            lit.key.find(lit.id, "u_keyDirection");
            lit.ambient.find(lit.id, "u_ambientLight");
            lit.sky.find(lit.id, "u_skyLight");
            lit.glow.find(lit.id, "u_selfGlow");
            lit.transition.find(lit.id, "u_transition");
            lit.color.find(lit.id, "u_materialColor");
            lit.look.find(lit.id, "u_partLook");
            lit.tints.find(lit.id, "u_dyeTints[0]");
            lit.fog.find(lit.id, "u_fog");
            lit.textured.find(lit.id, "u_useTexture");
            lit.dye.find(lit.id, "u_dyeMode");
            lit.lights.find(lit.id, "u_instanceLights");
        } else {
            made->lit.destroy();
            made->flat.destroy();
        }
        g.glUseProgram(static_cast<gl::GLuint>(before));
        if (ok) pass = made.release();
        return MMD_OK;
    });
    return pass;
}

void mmd_pass_destroy(mmd_pass* pass) {
    if (pass == nullptr) return;
    pass->lit.destroy();
    pass->flat.destroy();
    pass->poses.destroy();
    if (pass->no_fog != 0) gl::api().glDeleteBuffers(1, &pass->no_fog);
    delete pass;
}

uint32_t mmd_pass_program(const mmd_pass* pass) { return pass == nullptr ? 0 : pass->lit.id; }

int32_t mmd_draw_lit(mmd_pass* pass, const mmd_view* view, const mmd_draw* draw) {
    if (const int32_t e = check(pass, view, draw); e != MMD_OK) return e;
    const mmd_draw& d = *draw;
    if (d.mesh->index_count == 0) return 0;
    mason::StateGuard guard("lit model", mason::kResetsBuffers);
    own_units(guard).leaves_uniform_buffer(kFogBinding);
    return contained([&] {
        const gl::Api& g = gl::api();
        if (view->fog == 0) pass->back_fog_block();
        const SavedState state;
        const SavedAlbedo albedo;
        const Blended blended((d.flags & MMD_TRANSLUCENT) != 0);
        g.glEnable(gl::DEPTH_TEST);
        g.glDepthFunc(gl::LESS);
        g.glDisable(gl::CULL_FACE);
        const_cast<mmd_mesh*>(d.mesh)->upload_weights(d.weights, d.weight_count);

        mmd_pass::Lit& p = pass->lit;
        g.glUseProgram(p.id);
        p.view.set(view->view);
        p.projection.set(view->projection);
        p.camera.set(view->camera);
        p.key.set(view->key_direction);
        p.ambient.set(&view->ambient);
        p.fog.set(view->fog != 0 ? 1 : 0);
        const float transition = (d.flags & MMD_TRANSITION) != 0 ? std::clamp(d.transition, 0.0F, 1.0F) : -1.0F;
        p.transition.set(&transition);
        pass->bind_mesh(p, d);

        int32_t calls = 0;
        const bool each_lit = d.light != nullptr && d.instances > 1;
        if (!each_lit) {
            static constexpr float kOpenSky[2] = {1, 0};
            const float* light = d.light != nullptr ? d.light : kOpenSky;
            p.sky.set(light);
            p.glow.set(light + 1);
        }
        pass->each_piece(p, d, each_lit, [&](int32_t instances, int32_t lights_at) {
            p.lights.set(each_lit ? lights_at + 1 : 0);
            g.glActiveTexture(gl::TEXTURE0 + MMD_UNIT_ALBEDO);
            const mmd_material* material = nullptr;
            gl::GLuint picture = 0;
            pass->each_batch(p, d, d.plan->views[static_cast<size_t>(d.mask)].lit, [&](int32_t part, const mmd_batch& b) {
                if (material == nullptr || material->id != b.material) {
                    const mmd_material* end = d.materials + d.material_count;
                    const mmd_material* found =
                        std::find_if(d.materials, end, [&](const mmd_material& m) { return m.id == b.material; });
                    if (found == end) return;
                    material = found;
                    p.textured.set(material->texture != 0 ? 1 : 0);
                    p.color.set(material->color);
                    p.dye.set(material->dye);
                    if (material->dye != 0) p.tints.set(material->tints);
                    if (material->dye == 2) {
                        g.glActiveTexture(gl::TEXTURE0 + MMD_UNIT_DYE);
                        g.glBindTexture(gl::TEXTURE_2D, material->dye_mask);
                        g.glActiveTexture(gl::TEXTURE0 + MMD_UNIT_ALBEDO);
                    }
                    if (material->texture != 0 && material->texture != picture) {
                        picture = material->texture;
                        g.glBindTexture(gl::TEXTURE_2D, picture);
                    }
                }
                p.look.set(d.looks != nullptr ? d.looks + static_cast<size_t>(part) * 4 : kPlainLook);
                draw_range(b, instances);
                calls++;
            });
        });
        return calls;
    });
}

int32_t mmd_draw_flat(mmd_pass* pass, const mmd_view* view, const mmd_draw* draw, const float color[4], int32_t wireframe) {
    if (const int32_t e = check(pass, view, draw); e != MMD_OK) return e;
    if (color == nullptr || wireframe < MMD_FILLED || wireframe > MMD_WIRE_TESTED) {
        return fail(MMD_ERR_ARG, "null colour, or no such wireframe");
    }
    const mmd_draw& d = *draw;
    if (d.mesh->index_count == 0) return 0;
    mason::StateGuard guard(wireframe != 0 ? "model wireframe" : "flat model", mason::kResetsBuffers);
    own_units(guard);
    return contained([&] {
        const gl::Api& g = gl::api();
        const SavedState state;
        g.glEnable(gl::DEPTH_TEST);
        g.glDepthFunc(gl::LESS);
        g.glDisable(gl::CULL_FACE);
        const Lines lines(wireframe);
        const_cast<mmd_mesh*>(d.mesh)->upload_weights(d.weights, d.weight_count);

        Program& p = pass->flat;
        g.glUseProgram(p.id);
        p.view.set(view->view);
        p.projection.set(view->projection);
        pass->flat_color.set(color);
        pass->bind_mesh(p, d);
        int32_t calls = 0;
        pass->each_piece(p, d, false, [&](int32_t instances, int32_t) {
            pass->each_batch(p, d, d.plan->views[static_cast<size_t>(d.mask)].all, [&](int32_t, const mmd_batch& b) {
                draw_range(b, instances);
                calls++;
            });
        });
        return calls;
    });
}

}  // extern "C"
