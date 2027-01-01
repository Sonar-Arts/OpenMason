// Mason lights (mlt_pshadow): omnidirectional point-light shadows. Six depth views per light into
// two depth texture arrays: CACHED terrain (redrawn only when the light or its terrain changed)
// and LIVE (a fresh copy of the cached layer every frame, with the moving casters drawn on top,
// never accumulated). The engine plans; the host draws terrain and casters with its own shaders.
//
// Ported from Stonebreak's TorchShadowRenderer + TorchTerrainSnapshot and the engine's Java
// PointShadowCache / PointShadowProjection / CascadedShadowMap. The view and culling math is
// JOML's (setLookAt, setPerspective, mulPerspectiveAffine, FrustumIntersection with normalized
// planes), operation for operation and without FMA, so the planned matrices and the cube sets are
// the ones the Java pass produced.

#include "lights_internal.hpp"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"
#include "../shadow/depth_layers.hpp"
#include "../shadow/frustum.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <vector>

using namespace cenda;
using namespace mason::lights;
using mason::shadow::DepthLayers;
using mason::shadow::Frustum;
using mason::shadow::invsqrt;
using mason::shadow::SavedPassState;

namespace {

// ---- JOML float math ------------------------------------------------------------------------

// m[c * 4 + r] = JOML m<c><r>.
void set_perspective(float fovy, float aspect, float z_near, float z_far, float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    float h = static_cast<float>(std::tan(static_cast<double>(fovy * 0.5f)));
    m[0] = 1.0f / (h * aspect);
    m[5] = 1.0f / h;
    m[10] = (z_far + z_near) / (z_near - z_far);
    m[14] = (z_far + z_far) * z_near / (z_near - z_far);
    m[11] = -1.0f;
}

void set_look_at(float eye_x, float eye_y, float eye_z, float center_x, float center_y, float center_z, float up_x,
                 float up_y, float up_z, float m[16]) {
    float dir_x = eye_x - center_x;
    float dir_y = eye_y - center_y;
    float dir_z = eye_z - center_z;
    float inv_dir = invsqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z);
    dir_x *= inv_dir;
    dir_y *= inv_dir;
    dir_z *= inv_dir;
    float left_x = up_y * dir_z - up_z * dir_y;
    float left_y = up_z * dir_x - up_x * dir_z;
    float left_z = up_x * dir_y - up_y * dir_x;
    float inv_left = invsqrt(left_x * left_x + left_y * left_y + left_z * left_z);
    left_x *= inv_left;
    left_y *= inv_left;
    left_z *= inv_left;
    float upn_x = dir_y * left_z - dir_z * left_y;
    float upn_y = dir_z * left_x - dir_x * left_z;
    float upn_z = dir_x * left_y - dir_y * left_x;
    m[0] = left_x;
    m[1] = upn_x;
    m[2] = dir_x;
    m[3] = 0.0f;
    m[4] = left_y;
    m[5] = upn_y;
    m[6] = dir_y;
    m[7] = 0.0f;
    m[8] = left_z;
    m[9] = upn_z;
    m[10] = dir_z;
    m[11] = 0.0f;
    m[12] = -(left_x * eye_x + left_y * eye_y + left_z * eye_z);
    m[13] = -(upn_x * eye_x + upn_y * eye_y + upn_z * eye_z);
    m[14] = -(dir_x * eye_x + dir_y * eye_y + dir_z * eye_z);
    m[15] = 1.0f;
}

// JOML Matrix4f.mulPerspectiveAffine: p (a symmetric perspective) * v (affine).
void mul_perspective_affine(const float p[16], const float v[16], float out[16]) {
    const float m00 = p[0], m11 = p[5], m22 = p[10], m23 = p[11], m32 = p[14];
    out[0] = m00 * v[0];
    out[1] = m11 * v[1];
    out[2] = m22 * v[2];
    out[3] = m23 * v[2];
    out[4] = m00 * v[4];
    out[5] = m11 * v[5];
    out[6] = m22 * v[6];
    out[7] = m23 * v[6];
    out[8] = m00 * v[8];
    out[9] = m11 * v[9];
    out[10] = m22 * v[10];
    out[11] = m23 * v[10];
    out[12] = m00 * v[12];
    out[13] = m11 * v[13];
    out[14] = m22 * v[14] + m32;
    out[15] = m23 * v[14];
}

// Faces +X, -X, +Y, -Y, +Z, -Z (JOML lookAt targets and up vectors of PointShadowProjection).
constexpr float kFaceAxis[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
constexpr float kFaceUp[6][3] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

void face_view(const float position[3], int face, float out[16]) {
    float x = position[0], y = position[1], z = position[2];
    set_look_at(x, y, z, x + kFaceAxis[face][0], y + kFaceAxis[face][1], z + kFaceAxis[face][2], kFaceUp[face][0],
                kFaceUp[face][1], kFaceUp[face][2], out);
}

// ---- the plan ---------------------------------------------------------------------------------

struct FacePlan {
    float view[16];
    float view_projection[16];
    std::vector<int32_t> cubes;
    std::vector<int32_t> casters;
};

struct LightPlan {
    float position[3];
    bool refresh = false;
    std::vector<uint64_t> nearby;  // identities of the near cubes, in the order passed
    FacePlan faces[MLT_SHADOW_FACES];
};

// What a slot's cached terrain layers were drawn from.
struct Cached {
    bool valid = false;
    float position[3] = {0.0f, 0.0f, 0.0f};
    std::vector<uint64_t> identities;
};

int32_t check_settings(const mlt_pshadow_settings* s) {
    if (s == nullptr) return bad("null settings");
    if (s->capacity < 1 || s->capacity > MLT_MAX_NEAR) return bad("capacity must be 1.." + std::to_string(MLT_MAX_NEAR));
    if (s->resolution < 16 || s->resolution > 4096) return bad("resolution must be 16..4096");
    if (!(s->near_plane > 0.0f) || !std::isfinite(s->near_plane)) return bad("near_plane must be > 0");
    if (!(s->radius > s->near_plane) || !std::isfinite(s->radius)) return bad("radius must be > near_plane");
    if (!(s->cube_edge > 0.0f) || !std::isfinite(s->cube_edge)) return bad("cube_edge must be > 0");
    if (!std::isfinite(s->offset_factor) || !std::isfinite(s->offset_units)) return bad("offsets must be finite");
    return MLT_OK;
}

}  // namespace

struct mlt_pshadow {
    mlt_pshadow_settings settings{};
    float projection[16] = {};
    std::vector<Cached> cache;
    std::vector<LightPlan> plan;  // capacity entries; the first `planned` are this frame's
    int32_t planned = 0;
    bool committed = true;
    DepthLayers terrain;
    DepthLayers live;
    bool reallocate = true;
    bool open = false;
    bool drawn = false;  // the live array holds a frame
    SavedPassState saved;
    mason::SplitGuard guard;
    int64_t refreshes = 0;
    std::vector<char> still;  // by layer: the live layer IS the cached terrain, nothing drawn over it
    int64_t copies = 0;
};

namespace {

constexpr const char* kIncomplete = "point-shadow framebuffer incomplete";

// Makes the live layer the cached terrain again and leaves it bound.
bool copy_terrain(mlt_pshadow* s, int32_t layer) {
    const gl::Api& g = gl::api();
    const int32_t res = s->settings.resolution;
    // A full depth blit overwrites the live layer: no clear needed.
    if (!s->live.bind_layer(layer)) {
        set_error(kIncomplete);
        return false;
    }
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, s->terrain.fbo);
    g.glFramebufferTextureLayer(gl::READ_FRAMEBUFFER, gl::DEPTH_ATTACHMENT, s->terrain.texture, 0, layer);
    g.glBlitFramebuffer(0, 0, res, res, 0, 0, res, res, gl::DEPTH_BUFFER_BIT, gl::NEAREST);
    g.glBindFramebuffer(gl::FRAMEBUFFER, s->live.fbo);
    s->copies++;
    return true;
}

void apply_settings(mlt_pshadow* s, const mlt_pshadow_settings& settings) {
    bool resized = s->settings.resolution != settings.resolution || s->settings.capacity != settings.capacity;
    s->settings = settings;
    // (float) Math.PI / 2f, as PointShadowProjection.projection.
    set_perspective(static_cast<float>(3.141592653589793) / 2.0f, 1.0f, settings.near_plane, settings.radius,
                    s->projection);
    s->cache.assign(static_cast<size_t>(settings.capacity), Cached{});
    s->plan.resize(static_cast<size_t>(settings.capacity));
    s->planned = 0;
    s->committed = true;
    if (resized) s->reallocate = true;
}

int32_t check_light_face(const mlt_pshadow* s, int32_t light, int32_t face) {
    if (s == nullptr) return bad("null shadows");
    if (light < 0 || light >= s->planned) return bad("light must be 0..planned count-1");
    if (face < 0 || face >= MLT_SHADOW_FACES) return bad("face must be 0..5");
    return MLT_OK;
}

}  // namespace

extern "C" {

int32_t mlt_pshadow_settings_default(mlt_pshadow_settings* out) {
    clear_error();
    if (out == nullptr) return bad("null out");
    *out = mlt_pshadow_settings{};
    out->capacity = MLT_MAX_NEAR;
    out->resolution = 256;
    out->radius = 9.5f;
    out->near_plane = 0.05f;
    out->cube_edge = 32.0f;
    out->offset_factor = 1.0f;
    out->offset_units = 1.0f;
    return MLT_OK;
}

mlt_pshadow* mlt_pshadow_create(const mlt_pshadow_settings* settings) {
    clear_error();
    if (check_settings(settings) != MLT_OK) return nullptr;
    mlt_pshadow* s = new (std::nothrow) mlt_pshadow();
    if (s == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    apply_settings(s, *settings);
    return s;
}

int32_t mlt_pshadow_set_settings(mlt_pshadow* shadows, const mlt_pshadow_settings* settings) {
    clear_error();
    if (shadows == nullptr) return bad("null shadows");
    if (int32_t r = check_settings(settings); r != MLT_OK) return r;
    if (shadows->open) return out_of_order("settings change inside begin .. end");
    if (std::memcmp(&shadows->settings, settings, sizeof(*settings)) == 0) return MLT_OK;
    apply_settings(shadows, *settings);
    return MLT_OK;
}

int32_t mlt_pshadow_plan(mlt_pshadow* shadows, const int64_t origin[3], const float* positions, int32_t count,
                         const mlt_pshadow_cube* cubes, int32_t cube_count, const mlt_pshadow_caster* casters,
                         int32_t caster_count) {
    clear_error();
    if (shadows == nullptr || origin == nullptr) return bad("null argument");
    if (shadows->open) return out_of_order("plan inside begin .. end");
    const mlt_pshadow_settings& st = shadows->settings;
    if (count < 0 || count > st.capacity) return bad("count must be 0..capacity");
    if (count > 0 && positions == nullptr) return bad("null positions");
    if (cube_count < 0 || (cube_count > 0 && cubes == nullptr)) return bad("bad cubes");
    if (caster_count < 0 || (caster_count > 0 && casters == nullptr)) return bad("bad casters");
    for (int32_t i = 0; i < count * 3; i++) {
        if (!std::isfinite(positions[i])) return bad("non-finite light position");
    }

    // Slots past the frame's lights are forgotten (Java PointShadowCache.retain + snapshot clear).
    for (size_t i = static_cast<size_t>(count); i < shadows->cache.size(); i++) shadows->cache[i] = Cached{};

    const float edge = st.cube_edge;
    const float radius_sq = st.radius * st.radius;
    // Render-space boxes and caster spheres, once for every light.
    thread_local std::vector<float> box;
    box.resize(static_cast<size_t>(cube_count) * 3);
    for (int32_t c = 0; c < cube_count; c++) {
        box[static_cast<size_t>(c) * 3 + 0] = static_cast<float>(cubes[c].min[0] - origin[0]);
        box[static_cast<size_t>(c) * 3 + 1] = static_cast<float>(cubes[c].min[1] - origin[1]);
        box[static_cast<size_t>(c) * 3 + 2] = static_cast<float>(cubes[c].min[2] - origin[2]);
    }
    thread_local std::vector<float> sphere;
    sphere.resize(static_cast<size_t>(caster_count) * 4);
    for (int32_t c = 0; c < caster_count; c++) {
        if (!finite3(casters[c].center) || !(casters[c].radius >= 0.0f)) return bad("bad caster");
        sphere[static_cast<size_t>(c) * 4 + 0] = render_coord(casters[c].center[0], origin[0]);
        sphere[static_cast<size_t>(c) * 4 + 1] = render_coord(casters[c].center[1], origin[1]);
        sphere[static_cast<size_t>(c) * 4 + 2] = render_coord(casters[c].center[2], origin[2]);
        sphere[static_cast<size_t>(c) * 4 + 3] = casters[c].radius;
    }

    thread_local std::vector<int32_t> nearby_index;
    for (int32_t i = 0; i < count; i++) {
        LightPlan& lp = shadows->plan[static_cast<size_t>(i)];
        const float* p = positions + static_cast<size_t>(i) * 3;
        lp.position[0] = p[0];
        lp.position[1] = p[1];
        lp.position[2] = p[2];
        // The cubes within the light's reach, in the order passed (TorchShadowRenderer.collectNearbyChunks).
        nearby_index.clear();
        lp.nearby.clear();
        for (int32_t c = 0; c < cube_count; c++) {
            float x = box[static_cast<size_t>(c) * 3 + 0];
            float y = box[static_cast<size_t>(c) * 3 + 1];
            float z = box[static_cast<size_t>(c) * 3 + 2];
            float dx = p[0] - std::clamp(p[0], x, x + edge);
            float dy = p[1] - std::clamp(p[1], y, y + edge);
            float dz = p[2] - std::clamp(p[2], z, z + edge);
            if (dx * dx + dy * dy + dz * dz < radius_sq) {
                nearby_index.push_back(c);
                lp.nearby.push_back(cubes[c].identity);
            }
        }
        const Cached& cached = shadows->cache[static_cast<size_t>(i)];
        lp.refresh = !cached.valid || cached.position[0] != p[0] || cached.position[1] != p[1]
                  || cached.position[2] != p[2] || cached.identities != lp.nearby;
        for (int f = 0; f < MLT_SHADOW_FACES; f++) {
            FacePlan& fp = lp.faces[f];
            face_view(p, f, fp.view);
            mul_perspective_affine(shadows->projection, fp.view, fp.view_projection);
            Frustum frustum;
            frustum.set(fp.view_projection);
            fp.cubes.clear();
            if (lp.refresh) {
                for (int32_t c : nearby_index) {
                    float x = box[static_cast<size_t>(c) * 3 + 0];
                    float y = box[static_cast<size_t>(c) * 3 + 1];
                    float z = box[static_cast<size_t>(c) * 3 + 2];
                    if (frustum.test_aab(x, y, z, x + edge, y + edge, z + edge)) fp.cubes.push_back(c);
                }
            }
            fp.casters.clear();
            for (int32_t c = 0; c < caster_count; c++) {
                const float* s = sphere.data() + static_cast<size_t>(c) * 4;
                float dx = s[0] - p[0], dy = s[1] - p[1], dz = s[2] - p[2];
                float reach = st.radius + s[3];
                if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
                if (frustum.test_sphere(s[0], s[1], s[2], s[3])) fp.casters.push_back(c);
            }
        }
    }
    shadows->planned = count;
    shadows->committed = false;
    return MLT_OK;
}

int32_t mlt_pshadow_view_of(const mlt_pshadow* shadows, int32_t light, int32_t face, mlt_pshadow_view* out) {
    clear_error();
    if (int32_t r = check_light_face(shadows, light, face); r != MLT_OK) return r;
    if (out == nullptr) return bad("null out");
    const LightPlan& lp = shadows->plan[static_cast<size_t>(light)];
    const FacePlan& fp = lp.faces[face];
    std::memcpy(out->view, fp.view, sizeof(fp.view));
    std::memcpy(out->projection, shadows->projection, sizeof(shadows->projection));
    std::memcpy(out->view_projection, fp.view_projection, sizeof(fp.view_projection));
    out->refresh = lp.refresh ? 1 : 0;
    out->layer = light * MLT_SHADOW_FACES + face;
    out->cubes = fp.cubes.empty() ? nullptr : fp.cubes.data();
    out->cube_count = static_cast<int32_t>(fp.cubes.size());
    out->casters = fp.casters.empty() ? nullptr : fp.casters.data();
    out->caster_count = static_cast<int32_t>(fp.casters.size());
    return MLT_OK;
}

int32_t mlt_pshadow_commit(mlt_pshadow* shadows) {
    clear_error();
    if (shadows == nullptr) return bad("null shadows");
    if (shadows->committed) return MLT_OK;
    for (int32_t i = 0; i < shadows->planned; i++) {
        const LightPlan& lp = shadows->plan[static_cast<size_t>(i)];
        if (!lp.refresh) continue;
        Cached& cached = shadows->cache[static_cast<size_t>(i)];
        cached.valid = true;
        std::memcpy(cached.position, lp.position, sizeof(cached.position));
        cached.identities = lp.nearby;
        shadows->refreshes += MLT_SHADOW_FACES;
    }
    shadows->committed = true;
    return MLT_OK;
}

int32_t mlt_pshadow_begin(mlt_pshadow* shadows) {
    clear_error();
    if (shadows == nullptr) return bad("null shadows");
    if (shadows->open) return out_of_order("begin twice");
    if (!require_gl()) return MLT_ERR_GL;
    shadows->guard.begin("point shadows", 0, mason::kLeavesHostDraws);
    shadows->saved.save();
    if (shadows->reallocate || shadows->terrain.texture == 0) {
        shadows->terrain.destroy();
        shadows->live.destroy();
        int32_t layers = shadows->settings.capacity * MLT_SHADOW_FACES;
        if (!shadows->terrain.create(shadows->settings.resolution, layers, "point shadow arrays")
            || !shadows->live.create(shadows->settings.resolution, layers, "point shadow arrays")) {
            shadows->terrain.destroy();
            shadows->live.destroy();
            shadows->saved.restore();
            shadows->guard.end();
            set_error("point-shadow depth arrays failed");
            return MLT_ERR_GL;
        }
        // New arrays only follow a settings change, which dropped the cache and the plan, so every
        // light planned since refreshes its terrain.
        shadows->reallocate = false;
        shadows->still.assign(static_cast<size_t>(layers), 0);
        shadows->drawn = false;
    }
    mason::shadow::set_depth_state(shadows->settings.offset_factor, shadows->settings.offset_units, false);
    shadows->open = true;
    return MLT_OK;
}

int32_t mlt_pshadow_terrain(mlt_pshadow* shadows, int32_t light, int32_t face) {
    clear_error();
    if (int32_t r = check_light_face(shadows, light, face); r != MLT_OK) return r;
    if (!shadows->open) return out_of_order("terrain outside begin .. end");
    if (!shadows->plan[static_cast<size_t>(light)].refresh) return out_of_order("terrain of a light that does not refresh");
    const int32_t layer = light * MLT_SHADOW_FACES + face;
    shadows->still[static_cast<size_t>(layer)] = 0;
    if (!shadows->terrain.bind_layer(layer)) {
        set_error(kIncomplete);
        return MLT_ERR_GL;
    }
    gl::api().glClear(gl::DEPTH_BUFFER_BIT);
    return MLT_OK;
}

int32_t mlt_pshadow_casters(mlt_pshadow* shadows, int32_t light, int32_t face) {
    clear_error();
    if (int32_t r = check_light_face(shadows, light, face); r != MLT_OK) return r;
    if (!shadows->open) return out_of_order("casters outside begin .. end");
    const int32_t layer = light * MLT_SHADOW_FACES + face;
    shadows->still[static_cast<size_t>(layer)] = 0;  // the host draws over it
    return copy_terrain(shadows, layer) ? MLT_OK : MLT_ERR_GL;
}

int32_t mlt_pshadow_no_casters(mlt_pshadow* shadows, int32_t light, int32_t face) {
    clear_error();
    if (int32_t r = check_light_face(shadows, light, face); r != MLT_OK) return r;
    if (!shadows->open) return out_of_order("no_casters outside begin .. end");
    const int32_t layer = light * MLT_SHADOW_FACES + face;
    char& still = shadows->still[static_cast<size_t>(layer)];
    if (still != 0) return MLT_OK;
    if (!copy_terrain(shadows, layer)) return MLT_ERR_GL;
    still = 1;
    return MLT_OK;
}

int32_t mlt_pshadow_end(mlt_pshadow* shadows, int32_t unit) {
    clear_error();
    if (shadows == nullptr) return bad("null shadows");
    if (!shadows->open) return out_of_order("end without begin");
    if (unit < 0 || unit > 79) return bad("unit must be 0..79");
    mlt_pshadow_commit(shadows);
    shadows->saved.restore();
    shadows->open = false;
    shadows->guard.end();
    shadows->drawn = true;
    return mlt_pshadow_bind(shadows, unit);
}

int32_t mlt_pshadow_bind(const mlt_pshadow* shadows, int32_t unit) {
    clear_error();
    if (shadows == nullptr) return bad("null shadows");
    if (unit < 0 || unit > 79) return bad("unit must be 0..79");
    if (!require_gl()) return MLT_ERR_GL;
    if (shadows->live.texture == 0) return MLT_OK;
    mason::StateGuard guard("point shadow bind");
    guard.leaves_unit(unit);
    const gl::Api& g = gl::api();
    gl::GLint active = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, shadows->live.texture);
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    return MLT_OK;
}

void mlt_pshadow_invalidate(mlt_pshadow* shadows) {
    if (shadows == nullptr) return;
    for (Cached& c : shadows->cache) c = Cached{};
    shadows->planned = 0;
    shadows->committed = true;
}

int64_t mlt_pshadow_copies(const mlt_pshadow* shadows) { return shadows == nullptr ? 0 : shadows->copies; }

int64_t mlt_pshadow_refreshes(const mlt_pshadow* shadows) { return shadows == nullptr ? 0 : shadows->refreshes; }

void mlt_pshadow_destroy(mlt_pshadow* shadows) {
    if (shadows == nullptr) return;
    shadows->terrain.destroy();
    shadows->live.destroy();
    delete shadows;
}

}  // extern "C"
