// The post chain (mason/post.h): the scene target, and the effects over it in their order.

#include "mason/post.h"

#include "gl_api.hpp"
#include "gl_guard.hpp"
#include "gl_util.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <string>

using namespace cenda;

static_assert(sizeof(mpo_lens) == 24 && sizeof(mpo_camera) == 152 && sizeof(mpo_target_state) == 20 && sizeof(mpo_frame) == 328);

struct mpo_target {
    render::ColorTarget own;
    gl::GLenum format = 0;
    bool with_depth = false;

    mpo_target() = default;
    mpo_target(const mpo_target&) = delete;
    mpo_target& operator=(const mpo_target&) = delete;
    ~mpo_target() {
        if (gl::loaded()) own.destroy();
    }
};

struct mpo_triangle {
    render::FullscreenTriangle own;
};

struct mpo_chain {
    std::unique_ptr<mpo_target> scene;
    cx_post* stack = nullptr;
    cx_godrays* god_rays = nullptr;
    uint32_t frame_index = 0;

    mpo_camera previous{};
    bool has_previous = false;
    bool reset = true;

    // A blit is refused when the display framebuffer has another depth format; known after the first.
    bool copies_depth = true;
    bool depth_tried = false;

    mpo_chain() = default;
    mpo_chain(const mpo_chain&) = delete;
    mpo_chain& operator=(const mpo_chain&) = delete;
    ~mpo_chain() {
        cx_godrays_destroy(god_rays);
        cx_post_destroy(stack);
    }
};

namespace {

thread_local std::string t_error;

// An origin that moves farther than this between two frames is a cut.
constexpr double kCut = 128.0;

int32_t fail(int32_t code, const char* why) {
    t_error = why;
    return code;
}

int32_t checked(int32_t result) { return result == CX_OK ? MPO_OK : fail(MPO_ERR_GL, render::last_error()); }

bool require_gl() {
    if (render::require_gl()) return true;
    t_error = render::last_error();
    return false;
}

bool uses_taa(const cx_post_settings& s) { return s.aa == CX_AA_TAA; }

cx_post_settings settings_of(const mpo_chain& chain) {
    cx_post_settings s{};
    cx_post_get_settings(chain.stack, &s);
    return s;
}

bool is_cut(const mpo_camera& a, const mpo_camera& b) {
    const double x = a.origin[0] - b.origin[0], y = a.origin[1] - b.origin[1], z = a.origin[2] - b.origin[2];
    return x * x + y * y + z * z > kCut * kCut;
}

// The scene's depth into framebuffer 0, for overlays that are hidden by the world. False the first time it is refused.
bool copy_depth(mpo_chain& chain) {
    if (!chain.copies_depth) return true;
    const gl::Api& g = gl::api();
    const render::ColorTarget& scene = chain.scene->own;
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, scene.fbo);
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, 0);
    const bool first = !chain.depth_tried;
    for (int i = 0; first && i < 64 && g.glGetError() != gl::NO_ERROR_; i++) {
    }
    g.glBlitFramebuffer(0, 0, scene.width, scene.height, 0, 0, scene.width, scene.height, gl::DEPTH_BUFFER_BIT, gl::NEAREST);
    chain.depth_tried = true;
    chain.copies_depth = !first || g.glGetError() == gl::NO_ERROR_;
    return chain.copies_depth;
}

int32_t finish(mpo_chain& chain, const mpo_frame& f) {
    const render::ColorTarget& scene = chain.scene->own;
    cx_post_frame post{};
    post.scene_color = scene.texture;
    post.width = scene.width;
    post.height = scene.height;
    post.exposure = f.exposure;
    post.night_adaptation = f.night_adaptation;
    if (uses_taa(settings_of(chain))) {
        post.scene_depth = scene.depth;
        for (size_t i = 0; i < 16; i += 5) post.reprojection[i] = 1.0f;
        const bool reprojected =
            f.has_camera != 0 && chain.has_previous && mpo_reprojection(&chain.previous, &f.camera, post.reprojection) != 0;
        if (f.has_camera != 0) std::copy_n(f.camera.projection, 16, post.projection);
        post.reset = chain.reset || !reprojected || is_cut(f.camera, chain.previous) ? 1 : 0;
        chain.reset = false;
    } else {
        chain.reset = true;
    }
    chain.has_previous = f.has_camera != 0;
    if (chain.has_previous) chain.previous = f.camera;
    return checked(cx_post_finish(chain.stack, &post));
}

int32_t draw_god_rays(mpo_chain& chain, const mpo_frame& f) {
    const render::ColorTarget& scene = chain.scene->own;
    cx_godrays_frame rays{};
    rays.scene_depth = scene.depth;
    rays.sky_transmittance = f.transmittance;
    rays.width = scene.width;
    rays.height = scene.height;
    std::copy_n(f.view, 16, rays.view);
    std::copy_n(f.projection, 16, rays.projection);
    std::copy_n(f.sun_direction, 3, rays.sun_direction);
    std::copy_n(f.sun_color, 3, rays.sun_color);
    rays.strength = f.god_rays;
    return checked(cx_godrays_apply(chain.god_rays, &rays));
}

}  // namespace

extern "C" {

int32_t mpo_abi_version(void) { return MPO_ABI_VERSION; }

const char* mpo_last_error(void) { return t_error.c_str(); }

// ---- targets ----

mpo_target* mpo_target_create(int32_t width, int32_t height, uint32_t color_format, int32_t with_depth) {
    t_error.clear();
    if (!require_gl()) return nullptr;
    const mason::StateGuard guard("target create");
    std::unique_ptr<mpo_target> target(new (std::nothrow) mpo_target());
    if (target == nullptr) {
        t_error = "out of memory";
        return nullptr;
    }
    target->format = color_format;
    target->with_depth = with_depth != 0;
    if (!target->own.create(std::max(width, 1), std::max(height, 1), color_format, target->with_depth)) {
        t_error = render::last_error();
        return nullptr;
    }
    return target.release();
}

void mpo_target_destroy(mpo_target* target) { delete target; }

int32_t mpo_target_resize(mpo_target* target, int32_t width, int32_t height) {
    t_error.clear();
    if (target == nullptr) return fail(MPO_ERR_ARG, "no target");
    if (width <= 0 || height <= 0 || (width == target->own.width && height == target->own.height)) return MPO_OK;
    if (!require_gl()) return MPO_ERR_GL;
    target->own.destroy();  // not under the guard: it may be the framebuffer bound
    const mason::StateGuard guard("target resize");
    if (!target->own.create(width, height, target->format, target->with_depth)) return fail(MPO_ERR_GL, render::last_error());
    return MPO_OK;
}

void mpo_target_bind(const mpo_target* target) {
    if (target == nullptr || !gl::loaded()) return;
    gl::api().glBindFramebuffer(gl::FRAMEBUFFER, target->own.fbo);
    gl::api().glViewport(0, 0, target->own.width, target->own.height);
}

int32_t mpo_target_get(const mpo_target* target, mpo_target_state* out) {
    t_error.clear();
    if (target == nullptr || out == nullptr) return fail(MPO_ERR_ARG, "no target or output");
    *out = {target->own.fbo, target->own.texture, target->own.depth, target->own.width, target->own.height};
    return MPO_OK;
}

mpo_triangle* mpo_triangle_create(void) {
    t_error.clear();
    if (!require_gl()) return nullptr;
    const mason::StateGuard guard("triangle create");
    auto* triangle = new (std::nothrow) mpo_triangle();
    if (triangle != nullptr && triangle->own.create()) return triangle;
    t_error = triangle != nullptr ? render::last_error() : "out of memory";
    delete triangle;
    return nullptr;
}

void mpo_triangle_destroy(mpo_triangle* triangle) {
    if (triangle != nullptr && gl::loaded()) triangle->own.destroy();
    delete triangle;
}

void mpo_triangle_draw(const mpo_triangle* triangle) {
    if (triangle != nullptr) triangle->own.draw();
}

// ---- the chain ----

mpo_chain* mpo_create(int32_t width, int32_t height, const mpo_sources* sources) {
    t_error.clear();
    if (sources == nullptr) {
        t_error = "no shaders";
        return nullptr;
    }
    std::unique_ptr<mpo_chain> chain(new (std::nothrow) mpo_chain());
    if (chain == nullptr) {
        t_error = "out of memory";
        return nullptr;
    }
    chain->scene.reset(mpo_target_create(width, height, gl::R11F_G11F_B10F, 1));
    if (chain->scene == nullptr) return nullptr;
    chain->stack = cx_post_create(&sources->post);
    if (chain->stack != nullptr) {
        chain->god_rays =
            cx_godrays_create(sources->post.vertex, sources->god_rays_occlusion, sources->god_rays_blur);
    }
    const render::ColorTarget& scene = chain->scene->own;
    if (chain->god_rays == nullptr || cx_post_ambient_attach(chain->stack, scene.fbo, scene.width, scene.height) != CX_OK) {
        t_error = render::last_error();
        return nullptr;
    }
    return chain.release();
}

void mpo_destroy(mpo_chain* chain) { delete chain; }

cx_post* mpo_stack(mpo_chain* chain) { return chain != nullptr ? chain->stack : nullptr; }

const mpo_target* mpo_scene(const mpo_chain* chain) { return chain != nullptr ? chain->scene.get() : nullptr; }

int32_t mpo_resize(mpo_chain* chain, int32_t width, int32_t height) {
    t_error.clear();
    if (chain == nullptr) return fail(MPO_ERR_ARG, "no chain");
    if (width <= 0 || height <= 0) return MPO_OK;
    chain->reset = true;
    const int32_t result = mpo_target_resize(chain->scene.get(), width, height);
    if (result != MPO_OK) return result;
    return checked(cx_post_ambient_attach(chain->stack, chain->scene->own.fbo, width, height));
}

void mpo_reset_history(mpo_chain* chain) {
    if (chain != nullptr) chain->reset = true;
}

int32_t mpo_jitter(mpo_chain* chain, float out[2]) {
    t_error.clear();
    if (chain == nullptr || out == nullptr) return fail(MPO_ERR_ARG, "no chain or output");
    return checked(cx_post_jitter(chain->stack, chain->scene->own.width, chain->scene->own.height, out));
}

int32_t mpo_begin_frame(mpo_chain* chain) {
    t_error.clear();
    if (chain == nullptr) return fail(MPO_ERR_ARG, "no chain");
    if (!require_gl()) return MPO_ERR_GL;
    mpo_target_bind(chain->scene.get());
    gl::api().glClear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
    chain->frame_index++;
    return checked(cx_post_begin_frame(chain->stack, chain->scene->own.fbo));
}

int32_t mpo_ambient_capture(mpo_chain* chain, int32_t on) {
    t_error.clear();
    if (chain == nullptr) return fail(MPO_ERR_ARG, "no chain");
    return checked(cx_post_ambient_capture(chain->stack, chain->scene->own.fbo, on));
}

int32_t mpo_ambient_occlusion(mpo_chain* chain, const float projection[16]) {
    t_error.clear();
    if (chain == nullptr || projection == nullptr) return fail(MPO_ERR_ARG, "no chain or projection");
    if (settings_of(*chain).ao == 0) return MPO_OK;
    const render::ColorTarget& scene = chain->scene->own;
    cx_post_ao_frame f{};
    f.scene_color = scene.texture;
    f.scene_depth = scene.depth;
    f.width = scene.width;
    f.height = scene.height;
    std::copy_n(projection, 16, f.projection);
    f.frame_index = chain->frame_index;
    return checked(cx_post_ambient_occlusion(chain->stack, &f));
}

int32_t mpo_end_frame(mpo_chain* chain, const mpo_frame* frame) {
    t_error.clear();
    if (chain == nullptr || frame == nullptr) return fail(MPO_ERR_ARG, "no chain or frame");
    if (!require_gl()) return MPO_ERR_GL;
    mason::StateGuard guard("post chain", mason::kResetsObjects | mason::kResetsBlend,
                            mason::kLeavesFramebuffers | mason::kLeavesViewport | mason::kLeavesDepth);
    guard.resets_unit(0).resets_unit(1).resets_unit(2);
    const gl::Api& g = gl::api();
    const render::ColorTarget& scene = chain->scene->own;

    mpo_target_bind(chain->scene.get());
    int32_t result = draw_god_rays(*chain, *frame);  // into the scene, so that they are tone mapped with it
    const bool depth_refused = !copy_depth(*chain);
    g.glBindFramebuffer(gl::FRAMEBUFFER, 0);
    g.glViewport(0, 0, scene.width, scene.height);
    const int32_t finished = finish(*chain, *frame);
    if (result == MPO_OK) result = finished;

    g.glBindFramebuffer(gl::FRAMEBUFFER, 0);
    g.glViewport(0, 0, scene.width, scene.height);
    g.glEnable(gl::DEPTH_TEST);
    g.glDepthFunc(gl::LESS);
    g.glDepthMask(gl::TRUE_);
    g.glDisable(gl::BLEND);
    g.glUseProgram(0);
    g.glBindVertexArray(0);
    g.glActiveTexture(gl::TEXTURE0);
    g.glBindTexture(gl::TEXTURE_2D, 0);
    return result == MPO_OK && depth_refused ? 1 : result;
}

}  // extern "C"
