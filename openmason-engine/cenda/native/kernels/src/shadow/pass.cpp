// The shadow passes (msd_*, mason/shadow.h): what the sun's cascades and the point lights' faces see, and the depth
// draws into them.

#include "mason/shadow.h"

#include "../lights/lights_internal.hpp"
#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"
#include "casters.hpp"
#include "depth_layers.hpp"
#include "frustum.hpp"
#include "programs.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

using namespace mason::shadow;

namespace {

constexpr int32_t kUnits = 80;  // GL 3.3 has 48 to 192; the driver checks its own
constexpr int32_t kModelUnits = 4;
constexpr int32_t kMostJoints = 16000;  // a pose must fit a page
constexpr int32_t kMostMorphs = 1024;

thread_local std::string g_error;

int32_t fail(int32_t code, const std::string& text) {
    g_error = text;
    return code;
}

// Nothing a function throws (memory) may cross the C ABI.
template <typename F>
int32_t contained(F&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        return fail(MSD_ERR_MEMORY, e.what());
    }
}

bool finite(const float* v, int n) {
    return std::all_of(v, v + n, [](float f) { return std::isfinite(f); });
}

struct Program {
    gl::GLuint id = 0;
    gl::GLint view_projection = -1;
    bool failed = false;

    // Leaves itself bound when it was just made.
    bool make(const char* vertex, const char* fragment, const char* label) {
        if (id != 0) return true;
        if (failed) return false;
        id = cenda::render::link_program(vertex, fragment, label);
        failed = id == 0;
        if (failed) {
            g_error = cenda::render::last_error();
            return false;
        }
        view_projection = gl::api().glGetUniformLocation(id, "u_viewProjection");
        gl::api().glUseProgram(id);
        return true;
    }
    void destroy() {
        if (id != 0) gl::api().glDeleteProgram(id);
        id = 0;
    }
};

struct PassCounters {
    int32_t views = 0;
    int32_t instances = 0;
    int32_t draws = 0;
    int32_t terrain = 0;
};

}  // namespace

struct msd_pass {
    msd_desc desc;
    Casters casters;

    msd_sun_settings sun{};
    bool sun_changed = false;
    DepthLayers map;
    int64_t sun_origin[3] = {0, 0, 0};
    std::vector<msd_sun_view> cascades;  // to draw
    std::vector<CasterView> cascade_views;

    int32_t lights = 0;
    const mlt_pshadow* planned = nullptr;
    std::vector<CasterView> faces;
    std::vector<mlt_pshadow_caster> spheres;
    std::vector<int32_t> sphere_casters;

    Program terrain;
    Program models;
    Casters::Uniforms at;
    SavedPassState saved;
    gl::GLint host_blocks = 0;
    gl::GLint host_sampler = 0;

    int64_t uploaded = 0;
    PassCounters last[2];

    bool make_programs();
    void bind_blocks(uint32_t textures);
    void restore_host();
    void begin_terrain(const float view_projection[16]) const;
    void draw_casters(const CasterView& view, const float view_projection[16], PassCounters& count) const;
};

bool msd_pass::make_programs() {
    const gl::Api& g = gl::api();
    if (terrain.id == 0) {
        if (!terrain.make(kTerrainVertex, kTerrainFragment, "shadow terrain")) return false;
        g.glUniform1i(g.glGetUniformLocation(terrain.id, "u_quads"), desc.quad_unit);
        g.glUniform1i(g.glGetUniformLocation(terrain.id, "u_blocks"), desc.block_unit);
    }
    if (models.id == 0) {
        if (!models.make(kModelVertex, kModelFragment, "shadow casters")) return false;
        int32_t unit = desc.model_unit;
        for (const char* name : {"u_poses", "u_influences", "u_morphs", "u_instances"}) {
            g.glUniform1i(g.glGetUniformLocation(models.id, name), unit++);
        }
        at.first = g.glGetUniformLocation(models.id, "u_first");
        at.weights = g.glGetUniformLocation(models.id, "u_weights");
    }
    return true;
}

// The host may have left a sampler object on the unit: it would override how the array filters and wraps.
void msd_pass::bind_blocks(uint32_t textures) {
    const gl::Api& g = gl::api();
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(desc.block_unit));
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D_ARRAY, &host_blocks);
    g.glGetIntegerv(gl::SAMPLER_BINDING, &host_sampler);
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, textures);
    g.glBindSampler(static_cast<gl::GLuint>(desc.block_unit), 0);
}

void msd_pass::restore_host() {
    const gl::Api& g = gl::api();
    for (int32_t i = 0; i < kModelUnits; i++) {
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(desc.model_unit + i));
        g.glBindTexture(gl::TEXTURE_BUFFER, 0);
    }
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(desc.block_unit));
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, static_cast<gl::GLuint>(host_blocks));
    g.glBindSampler(static_cast<gl::GLuint>(desc.block_unit), static_cast<gl::GLuint>(host_sampler));
}

void msd_pass::begin_terrain(const float view_projection[16]) const {
    const gl::Api& g = gl::api();
    g.glUseProgram(terrain.id);
    g.glUniformMatrix4fv(terrain.view_projection, 1, gl::FALSE_, view_projection);
}

void msd_pass::draw_casters(const CasterView& view, const float view_projection[16], PassCounters& count) const {
    if (view.draws.empty()) return;
    const gl::Api& g = gl::api();
    g.glUseProgram(models.id);
    g.glUniformMatrix4fv(models.view_projection, 1, gl::FALSE_, view_projection);
    count.views++;
    count.draws += casters.draw(view, at, desc.model_unit);
    for (const CasterDraw& d : view.draws) count.instances += d.count;
}

extern "C" {

int32_t msd_abi_version(void) { return MSD_ABI_VERSION; }

const char* msd_last_error(void) { return g_error.c_str(); }

msd_pass* msd_create(const msd_desc* desc) {
    if (desc == nullptr) {
        fail(MSD_ERR_ARG, "null description");
        return nullptr;
    }
    const int32_t first = desc->model_unit;
    const auto in_models = [&](int32_t unit) { return unit >= first && unit < first + kModelUnits; };
    if (desc->block_unit < 0 || desc->block_unit >= kUnits || desc->quad_unit < 0 || desc->quad_unit >= kUnits || first < 0
        || first + kModelUnits > kUnits || desc->block_unit == desc->quad_unit || in_models(desc->block_unit)
        || in_models(desc->quad_unit)) {
        fail(MSD_ERR_ARG, "texture units out of range, or one used twice");
        return nullptr;
    }
    msd_pass* pass = nullptr;
    contained([&] {
        pass = new msd_pass{};
        pass->desc = *desc;
        return MSD_OK;
    });
    return pass;
}

void msd_destroy(msd_pass* pass) {
    if (pass == nullptr) return;
    pass->casters.destroy();
    pass->map.destroy();
    pass->terrain.destroy();
    pass->models.destroy();
    delete pass;
}

// ---- casters --------------------------------------------------------------------------------------------------

int32_t msd_casters_clear(msd_pass* pass) {
    if (pass == nullptr) return fail(MSD_ERR_ARG, "null pass");
    pass->casters.clear();
    pass->cascades.clear();
    pass->lights = 0;
    pass->planned = nullptr;
    return MSD_OK;
}

int32_t msd_casters_add(msd_pass* pass, const msd_caster* casters, int32_t count) {
    if (pass == nullptr || count < 0 || (count > 0 && casters == nullptr)) return fail(MSD_ERR_ARG, "null pass or casters");
    for (int32_t i = 0; i < count; i++) {
        const msd_caster& c = casters[i];
        if (!mason::lights::finite3(c.center) || !std::isfinite(c.radius) || c.radius < 0.0f || !std::isfinite(c.sun_margin)
            || (c.views & ~static_cast<uint32_t>(MSD_SUN | MSD_POINT)) != 0) {
            return fail(MSD_ERR_ARG, "caster " + std::to_string(i) + ": bad sphere, margin or views");
        }
    }
    return contained([&] {
        const auto first = static_cast<int32_t>(pass->casters.all().size());
        for (int32_t i = 0; i < count; i++) pass->casters.add(casters[i]);
        return first;
    });
}

int32_t msd_casters_wanted(msd_pass* pass, int32_t* out, int32_t capacity) {
    if (pass == nullptr || out == nullptr || capacity < 1) return fail(MSD_ERR_ARG, "null pass or output, or no room");
    return pass->casters.wanted(out, capacity);
}

int32_t msd_casters_model(msd_pass* pass, int32_t caster, const msd_model* model) {
    if (pass == nullptr || model == nullptr) return fail(MSD_ERR_ARG, "null pass or model");
    if (caster < 0 || static_cast<size_t>(caster) >= pass->casters.all().size()) return fail(MSD_ERR_ARG, "no such caster");
    if (model->vertex_array == 0) return fail(MSD_ERR_ARG, "a model without a vertex array");
    if (model->joint_count < 1 || model->joint_count > kMostJoints || model->joints == nullptr) {
        return fail(MSD_ERR_ARG, "a model needs 1 to " + std::to_string(kMostJoints) + " joints");
    }
    if (model->morph_count < 0 || model->morph_count > kMostMorphs
        || (model->morph_records != 0 && model->morph_count > 0 && model->morph_weights == nullptr)) {
        return fail(MSD_ERR_ARG, "bad morph targets");
    }
    if (model->range_count < 0 || model->range_count > 1 << 20 || (model->range_count > 0 && model->ranges == nullptr)) {
        return fail(MSD_ERR_ARG, "bad index ranges");
    }
    for (int32_t i = 0; i < model->range_count * 2; i++) {
        if (model->ranges[i] < 0) return fail(MSD_ERR_ARG, "a negative index range");
    }
    return contained([&] {
        pass->casters.model(caster, *model);
        return MSD_OK;
    });
}

// ---- the sun ----------------------------------------------------------------------------------------------------

int32_t msd_sun_set(msd_pass* pass, const msd_sun_settings* settings) {
    if (pass == nullptr || settings == nullptr) return fail(MSD_ERR_ARG, "null pass or settings");
    if (settings->resolution < 16 || settings->resolution > 16384 || settings->layers < 1
        || settings->layers > MLT_MAX_CASCADES || !std::isfinite(settings->offset_factor)
        || !std::isfinite(settings->offset_units)) {
        return fail(MSD_ERR_ARG, "bad sun map size or offsets");
    }
    if (settings->resolution != pass->sun.resolution || settings->layers != pass->sun.layers) {
        pass->sun_changed = true;
        pass->cascades.clear();
    }
    pass->sun = *settings;
    return MSD_OK;
}

int32_t msd_sun_plan(msd_pass* pass, const int64_t origin[3], const msd_sun_view* views, int32_t count) {
    if (pass == nullptr || origin == nullptr || (count > 0 && views == nullptr)) return fail(MSD_ERR_ARG, "null pass, origin or views");
    if (pass->sun.layers == 0) return fail(MSD_ERR_STATE, "the sun map has no size yet: msd_sun_set");
    if (count < 0 || count > pass->sun.layers) return fail(MSD_ERR_ARG, "more views than layers");
    for (int32_t i = 0; i < count; i++) {
        const msd_sun_view& v = views[i];
        if (v.layer < 0 || v.layer >= pass->sun.layers || !finite(v.view_projection, 16) || !finite(v.center, 3)
            || !std::isfinite(v.radius) || v.radius < 0.0f) {
            return fail(MSD_ERR_ARG, "sun view " + std::to_string(i) + ": no such layer, or not finite");
        }
    }
    return contained([&] {
        std::copy_n(origin, 3, pass->sun_origin);
        pass->cascades.assign(views, views + count);
        pass->cascade_views.resize(static_cast<size_t>(count));
        for (size_t i = 0; i < static_cast<size_t>(count); i++) {
            const msd_sun_view& v = pass->cascades[i];
            CasterView& seen = pass->cascade_views[i];
            seen.casters.clear();
            Frustum frustum{};
            frustum.set(v.view_projection);
            frustum.open_near();  // however far toward the sun it stands, it casts
            const std::vector<Casters::Caster>& all = pass->casters.all();
            for (size_t c = 0; c < all.size(); c++) {
                const msd_caster& caster = all[c].given;
                if ((caster.views & MSD_SUN) == 0) continue;
                const float x = mason::lights::render_coord(caster.center[0], origin[0]);
                const float y = mason::lights::render_coord(caster.center[1], origin[1]);
                const float z = mason::lights::render_coord(caster.center[2], origin[2]);
                if (caster.sun_margin >= 0.0f) {
                    const float reach = v.radius + caster.sun_margin;
                    const float dx = x - v.center[0];
                    const float dz = z - v.center[2];
                    if (dx * dx + dz * dz > reach * reach) continue;
                }
                if (frustum.test_sphere(x, y, z, caster.radius)) seen.casters.push_back(static_cast<int32_t>(c));
            }
            pass->casters.want(seen);
        }
        return MSD_OK;
    });
}

int32_t msd_sun_draw(msd_pass* pass, mtr_cubes* cubes, uint32_t block_textures) {
    if (pass == nullptr) return fail(MSD_ERR_ARG, "null pass");
    if (!gl::loaded()) return fail(MSD_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
    if (pass->cascades.empty()) return MSD_OK;
    return contained([&] {
        mason::StateGuard guard("sun shadows", mason::kResetsBuffers | mason::kResetsTextures | mason::kResetsIndexed);
        guard.checks_unit(pass->desc.block_unit);
        PassCounters& count = pass->last[0] = {};
        pass->casters.schedule(pass->cascade_views.data(), pass->cascades.size());
        pass->saved.save();
        pass->bind_blocks(block_textures);
        int32_t result = MSD_OK;
        if (pass->sun_changed || pass->map.texture == 0) {
            pass->map.destroy();
            if (pass->map.create(pass->sun.resolution, pass->sun.layers, "sun shadow map")) {
                pass->sun_changed = false;
            } else {
                pass->map.destroy();
                result = fail(MSD_ERR_GL, "the sun shadow map could not be made");
            }
        }
        if (result == MSD_OK && !pass->make_programs()) result = MSD_ERR_GL;
        if (result == MSD_OK) {
            pass->uploaded += pass->casters.upload();
            set_depth_state(pass->sun.offset_factor, pass->sun.offset_units, true);
        }
        for (size_t i = 0; result == MSD_OK && i < pass->cascades.size(); i++) {
            const msd_sun_view& v = pass->cascades[i];
            if (!pass->map.bind_layer(v.layer)) {
                result = fail(MSD_ERR_GL, "sun shadow framebuffer incomplete");
                break;
            }
            gl::api().glClear(gl::DEPTH_BUFFER_BIT);
            if (cubes != nullptr) {
                pass->begin_terrain(v.view_projection);
                // Whatever the camera sees: what lies outside its view still shades it.
                if (mtr_cubes_draw_light(cubes, v.view_projection, pass->sun_origin) != MTR_OK) {
                    result = fail(MSD_ERR_GL, std::string("sun shadow terrain: ") + mtr_last_error());
                }
                count.terrain++;
            }
            pass->draw_casters(pass->cascade_views[i], v.view_projection, count);
        }
        pass->restore_host();
        pass->saved.restore();
        return result;
    });
}

int32_t msd_sun_bind(const msd_pass* pass, int32_t unit) {
    if (pass == nullptr || unit < 0 || unit >= kUnits) return fail(MSD_ERR_ARG, "null pass or no such unit");
    if (pass->map.texture == 0) return MSD_OK;
    mason::StateGuard guard("sun shadow bind");
    guard.leaves_unit(unit);
    const gl::Api& g = gl::api();
    gl::GLint active = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, pass->map.texture);
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    return MSD_OK;
}

// ---- point lights -------------------------------------------------------------------------------------------------

int32_t msd_point_plan(msd_pass* pass, mtr_cubes* cubes, mlt_pshadow* shadows, const int64_t origin[3],
                       const float* positions, int32_t count, const msd_exclusion* exclusions, int32_t exclusion_count) {
    if (pass == nullptr || shadows == nullptr || origin == nullptr) return fail(MSD_ERR_ARG, "null pass, shadows or origin");
    if (count < 0 || count > MLT_MAX_NEAR || (count > 0 && positions == nullptr)) return fail(MSD_ERR_ARG, "bad lights");
    if (exclusion_count < 0 || (exclusion_count > 0 && exclusions == nullptr)) return fail(MSD_ERR_ARG, "bad exclusions");
    pass->lights = 0;
    pass->planned = nullptr;
    return contained([&] {
        pass->spheres.clear();
        pass->sphere_casters.clear();
        const std::vector<Casters::Caster>& all = pass->casters.all();
        for (size_t c = 0; c < all.size(); c++) {
            const msd_caster& caster = all[c].given;
            if ((caster.views & MSD_POINT) == 0) continue;
            pass->spheres.push_back({{caster.center[0], caster.center[1], caster.center[2]}, caster.radius, 0});
            pass->sphere_casters.push_back(static_cast<int32_t>(c));
        }
        const auto spheres = static_cast<int32_t>(pass->spheres.size());
        if (cubes != nullptr) {
            if (mtr_cubes_plan_shadows(cubes, shadows, origin, positions, count, pass->spheres.data(), spheres) != MTR_OK) {
                return fail(MSD_ERR_ARG, mtr_last_error());
            }
        } else if (mlt_pshadow_plan(shadows, origin, positions, count, nullptr, 0, pass->spheres.data(), spheres) != MLT_OK) {
            return fail(MSD_ERR_ARG, mlt_last_error());
        }
        pass->faces.resize(static_cast<size_t>(count) * MLT_SHADOW_FACES);
        for (int32_t light = 0; light < count; light++) {
            for (int32_t face = 0; face < MLT_SHADOW_FACES; face++) {
                mlt_pshadow_view view;
                if (mlt_pshadow_view_of(shadows, light, face, &view) != MLT_OK) return fail(MSD_ERR_ARG, mlt_last_error());
                CasterView& seen = pass->faces[static_cast<size_t>(light) * MLT_SHADOW_FACES + static_cast<size_t>(face)];
                seen.casters.clear();
                for (int32_t i = 0; i < view.caster_count; i++) {
                    const int32_t caster = pass->sphere_casters[static_cast<size_t>(view.casters[i])];
                    const bool excluded = std::any_of(exclusions, exclusions + exclusion_count, [&](const msd_exclusion& e) {
                        return e.light == light && e.caster == caster;
                    });
                    if (!excluded) seen.casters.push_back(caster);
                }
                pass->casters.want(seen);
            }
        }
        pass->lights = count;
        pass->planned = shadows;
        return static_cast<int32_t>(MSD_OK);
    });
}

int32_t msd_point_draw(msd_pass* pass, mtr_cubes* cubes, mlt_pshadow* shadows, uint32_t block_textures, int32_t unit) {
    if (pass == nullptr || shadows == nullptr) return fail(MSD_ERR_ARG, "null pass or shadows");
    if (unit < 0 || unit >= kUnits) return fail(MSD_ERR_ARG, "no such unit");
    if (shadows != pass->planned) return fail(MSD_ERR_STATE, "these point shadows are not planned: msd_point_plan");
    if (!gl::loaded()) return fail(MSD_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
    return contained([&] {
        mason::StateGuard guard("point shadow pass", mason::kResetsBuffers | mason::kResetsTextures | mason::kResetsIndexed);
        guard.checks_unit(pass->desc.block_unit).leaves_unit(unit);
        PassCounters& count = pass->last[1] = {};
        pass->casters.schedule(pass->faces.data(), static_cast<size_t>(pass->lights) * MLT_SHADOW_FACES);
        pass->saved.save();
        if (!pass->make_programs()) {
            pass->saved.restore();
            return static_cast<int32_t>(MSD_ERR_GL);
        }
        pass->uploaded += pass->casters.upload();
        if (mlt_pshadow_begin(shadows) != MLT_OK) {
            pass->saved.restore();
            return fail(MSD_ERR_GL, mlt_last_error());
        }
        pass->bind_blocks(block_textures);
        int32_t result = MSD_OK;
        for (int32_t at = 0; result == MSD_OK && at < pass->lights * MLT_SHADOW_FACES; at++) {
            const int32_t light = at / MLT_SHADOW_FACES;
            const int32_t face = at % MLT_SHADOW_FACES;
            const CasterView& seen = pass->faces[static_cast<size_t>(at)];
            mlt_pshadow_view view;
            bool ok = mlt_pshadow_view_of(shadows, light, face, &view) == MLT_OK;
            if (ok && view.refresh != 0) {
                ok = mlt_pshadow_terrain(shadows, light, face) == MLT_OK;
                if (ok && view.cube_count > 0 && cubes != nullptr) {
                    pass->begin_terrain(view.view_projection);
                    if (mtr_cubes_draw_shadow(cubes, shadows, light, face) != MTR_OK) {
                        result = fail(MSD_ERR_GL, std::string("point shadow terrain: ") + mtr_last_error());
                    }
                    count.terrain++;
                }
            }
            // A face nothing moves in shows the cached terrain; most of most torches' are like that.
            if (ok && seen.draws.empty()) {
                ok = mlt_pshadow_no_casters(shadows, light, face) == MLT_OK;
            } else if (ok) {
                ok = mlt_pshadow_casters(shadows, light, face) == MLT_OK;
                if (ok) pass->draw_casters(seen, view.view_projection, count);
            }
            if (!ok) result = fail(MSD_ERR_GL, mlt_last_error());
        }
        pass->restore_host();
        if (mlt_pshadow_end(shadows, unit) != MLT_OK && result == MSD_OK) result = fail(MSD_ERR_GL, mlt_last_error());
        pass->saved.restore();  // making the programs came before mlt_pshadow_begin
        if (result != MSD_OK) mlt_pshadow_invalidate(shadows);  // half a cache is none
        return result;
    });
}

// ---- counters ------------------------------------------------------------------------------------------------------

int32_t msd_stats_of(const msd_pass* pass, msd_stats* out) {
    if (pass == nullptr || out == nullptr) return fail(MSD_ERR_ARG, "null pass or output");
    *out = msd_stats{};
    out->uploaded_bytes = pass->uploaded;
    out->casters = static_cast<int32_t>(pass->casters.all().size());
    out->models = pass->casters.model_count();
    for (int i = 0; i < 2; i++) {
        out->views[i] = pass->last[i].views;
        out->instances[i] = pass->last[i].instances;
        out->draws[i] = pass->last[i].draws;
        out->terrain[i] = pass->last[i].terrain;
    }
    return MSD_OK;
}

}  // extern "C"
