// The C ABI of the particle runtime (mason/particles.h).

#include "fx_world.hpp"
#include "gpu_source.hpp"
#include "presets.hpp"
#include "renderer.hpp"

#include "../render/gl_util.hpp"

#include "mason/particles.h"
#include "omformat/omfx_wire.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

namespace omfx = cenda::omformat::omfx;
namespace gl = cenda::gl;
using mason::particles::Batch;
using mason::particles::Point;
using mason::particles::Renderer;
using mason::particles::System;
using mason::particles::Vec3;
using mason::particles::World;

struct mfx_bytes {
    omfx::Bytes data;
};
struct mfx_sprites {
    std::shared_ptr<mason::particles::SpriteLayout> layout;
};
struct mfx_world {
    mfx_world(mfx_system& home_, int32_t max);
    mfx_system& home;
    World world;
    std::vector<mfx_light> lights;
};
struct mfx_system {
    mfx_system(int32_t capacity, uint64_t seed) : system(capacity, seed) {}
    System system;
    std::unique_ptr<mfx_world> world;  // goes first
};
mfx_world::mfx_world(mfx_system& home_, int32_t max) : home(home_), world(home_.system, max) {}
// A batch of its own, or a view of a renderer's.
struct mfx_batch {
    Batch own;
    const Batch* shown = &own;
};
struct mfx_renderer {
    mfx_renderer(const char* vertex, const char* fragment) : renderer(vertex, fragment) { batch.shown = &renderer.batch(); }
    Renderer renderer;
    mfx_batch batch;
};

namespace {

thread_local std::string t_error;
thread_local int32_t t_code = MFX_OK;

int32_t fail(int32_t code, const std::string& why) {
    t_error = why;
    t_code = code;
    return code;
}

// Nothing thrown crosses the ABI.
template <class F>
int32_t contained(F&& body) {
    try {
        return body();
    } catch (const std::invalid_argument& e) {
        return fail(MFX_ERR_INVALID, e.what());
    } catch (const cenda::omformat::bounds_error& e) {
        return fail(MFX_ERR_ARG, e.what());
    } catch (const cenda::omformat::format_error& e) {
        return fail(MFX_ERR_FORMAT, e.what());
    } catch (const std::logic_error& e) {
        return fail(MFX_ERR_STATE, e.what());
    } catch (const std::bad_alloc&) {
        return fail(MFX_ERR_MEMORY, "out of memory");
    } catch (const std::exception& e) {
        return fail(MFX_ERR_GL, e.what());
    }
}

// Makes an object, or NULL and the reason.
template <class F>
auto made(F&& body) -> decltype(body()) {
    decltype(body()) out = nullptr;
    contained([&] {
        out = body();
        return static_cast<int32_t>(MFX_OK);
    });
    return out;
}

mfx_bytes* bytes_of(omfx::Bytes data) { return new mfx_bytes{std::move(data)}; }
mfx_bytes* bytes_of(const std::string& text) {
    omfx::Bytes data(text.size());
    if (!text.empty()) std::memcpy(data.data(), text.data(), text.size());
    return bytes_of(std::move(data));
}

std::span<const std::byte> view(const uint8_t* data, int64_t size) {
    if (data == nullptr || size < 0) throw cenda::omformat::bounds_error("null bytes");
    return {reinterpret_cast<const std::byte*>(data), static_cast<size_t>(size)};
}
std::string_view text(const char* data, int64_t size) {
    if (data == nullptr || size < 0) throw cenda::omformat::bounds_error("null text");
    return {data, static_cast<size_t>(size)};
}
template <class T>
T value(const uint8_t* data, int64_t size) {
    return omfx::decode<T>(view(data, size));
}
std::vector<int32_t> ids(const int32_t* values, int32_t count) {
    return values != nullptr && count > 0 ? std::vector<int32_t>(values, values + count) : std::vector<int32_t>{};
}

// An effect runs when it compiles.
void compiles(const omfx::Effect& e) {
    if (e.graph) mason::particles::compile(e);
}

template <class T>
void check(const uint8_t* data, int64_t size) {
    const T v = value<T>(data, size);
    if constexpr (std::is_same_v<T, omfx::Document>) omfx::validate_files(v); else omfx::validate(v);
    if constexpr (std::is_same_v<T, omfx::Effect>) compiles(v);
}

bool has_effect(const mfx_system* s, int32_t id) { return s != nullptr && id >= 0 && id < s->system.effect_count(); }

int32_t no_effect() { return fail(MFX_ERR_ARG, "null system or no such effect"); }

int32_t null_argument() { return fail(MFX_ERR_ARG, "null argument"); }

// Runs `body` on a live instance.
template <class F>
int32_t on_instance(mfx_world* w, int32_t slot, F&& body) {
    if (w == nullptr) return null_argument();
    mason::particles::Instance* i = w->world.instance(slot);
    if (i == nullptr || !i->in_use) return fail(MFX_ERR_STATE, "FX instance was released and returned to the pool");
    return contained([&] {
        body(*i);
        return static_cast<int32_t>(MFX_OK);
    });
}

template <class F>
int32_t on_emitter(mfx_system* s, int32_t id, F&& body) {
    if (s == nullptr) return null_argument();
    if (mason::particles::Emitter* e = s->system.emitter(id)) body(*e);
    return MFX_OK;
}

}  // namespace

extern "C" {

int32_t mfx_abi_version(void) { return MFX_ABI_VERSION; }
const char* mfx_last_error(void) { return t_error.c_str(); }
int32_t mfx_last_code(void) { return t_code; }

const uint8_t* mfx_bytes_data(const mfx_bytes* b) {
    return b != nullptr ? reinterpret_cast<const uint8_t*>(b->data.data()) : nullptr;
}
int64_t mfx_bytes_size(const mfx_bytes* b) { return b != nullptr ? static_cast<int64_t>(b->data.size()) : 0; }
void mfx_bytes_free(mfx_bytes* b) { delete b; }

// ---- documents -----------------------------------------------------------------------------------

int32_t mfx_check(int32_t kind, const uint8_t* wire, int64_t size) {
    using Check = void (*)(const uint8_t*, int64_t);
    static constexpr Check kChecks[] = {
        check<omfx::Range>,   check<omfx::SizeKey>,   check<omfx::ColorKey>, check<omfx::SubEmitter>, check<omfx::Attribute>,
        check<omfx::Node>,    check<omfx::Module>,    check<omfx::Graph>,    check<omfx::Effect>,     check<omfx::Emitter>,
        check<omfx::Parameter>, check<omfx::Binding>, check<omfx::EventHandler>, check<omfx::LightKey>, check<omfx::Light>,
        check<omfx::Cue>,     check<omfx::System>,    check<omfx::EmbeddedSprite>, check<omfx::Document>};
    static_assert(std::size(kChecks) == MFX_VALUE_DOCUMENT + 1);
    if (kind < 0 || kind > MFX_VALUE_DOCUMENT) return fail(MFX_ERR_ARG, "no such kind of value");
    return contained([&] {
        kChecks[kind](wire, size);
        return static_cast<int32_t>(MFX_OK);
    });
}

mfx_bytes* mfx_document_read(const uint8_t* file, int64_t size) {
    return made([&] { return bytes_of(omfx::encode(omfx::read(view(file, size), compiles))); });
}

mfx_bytes* mfx_document_write(const uint8_t* document, int64_t size) {
    return made([&] { return bytes_of(omfx::write(value<omfx::Document>(document, size))); });
}

mfx_bytes* mfx_document_json(const uint8_t* document, int64_t size) {
    return made([&] { return bytes_of(omfx::system_json(value<omfx::Document>(document, size))); });
}

mfx_bytes* mfx_document_with_json(const uint8_t* document, int64_t size, const char* json, int64_t json_size) {
    return made([&] {
        return bytes_of(omfx::encode(omfx::with_system_json(value<omfx::Document>(document, size), text(json, json_size), compiles)));
    });
}

mfx_bytes* mfx_effects_read(const char* json, int64_t json_size, const uint8_t* known, int64_t known_size) {
    return made([&] {
        std::vector<std::string> names;
        if (known != nullptr) names = value<std::vector<std::string>>(known, known_size);
        const auto is_known = [&](const std::string& n) { return std::find(names.begin(), names.end(), n) != names.end(); };
        return bytes_of(omfx::encode(omfx::read_effects(text(json, json_size), is_known, compiles)));
    });
}

mfx_bytes* mfx_effects_write(const uint8_t* effects, int64_t size) {
    return made([&] { return bytes_of(omfx::write_effects(value<std::vector<omfx::Effect>>(effects, size))); });
}

mfx_bytes* mfx_effect_write(const uint8_t* effect, int64_t size) {
    return made([&] { return bytes_of(omfx::write_effect(value<omfx::Effect>(effect, size))); });
}

mfx_bytes* mfx_graph_read(const char* json, int64_t json_size) {
    return made([&] { return bytes_of(omfx::encode(omfx::read_graph(text(json, json_size)))); });
}

mfx_bytes* mfx_graph_write(const uint8_t* graph, int64_t size) {
    return made([&] { return bytes_of(omfx::write_graph(value<omfx::Graph>(graph, size))); });
}

mfx_bytes* mfx_migrate(const char* json, int64_t json_size, const char* author, const uint8_t* atlas, int64_t atlas_size,
                       const uint8_t* images, int64_t images_size, const int32_t* bursts, int32_t burst_count) {
    return made([&] {
        omfx::MigrationOptions options;
        if (author != nullptr) options.author = author;
        if (atlas != nullptr) options.atlas = value<omfx::Atlas>(atlas, atlas_size);
        if (images == nullptr) {
            std::vector<omfx::Effect> effects;
            for (const omfx::Document& d : omfx::migrate(text(json, json_size), options, compiles).documents) {
                effects.push_back(d.effects.back());  // what it spawns comes before it
            }
            return bytes_of(omfx::encode(effects));
        }
        const auto given = value<std::vector<std::pair<std::string, omfx::Image>>>(images, images_size);
        options.sprites = [&](const std::string& name) {
            const auto at = std::find_if(given.begin(), given.end(), [&](const auto& g) { return g.first == name; });
            return at != given.end() ? at->second : omfx::Image{};
        };
        int32_t next = 0;
        if (bursts != nullptr) {
            options.burst = [&](const omfx::Effect& e) { return next < burst_count ? bursts[next++] : omfx::default_burst(e); };
        }
        return bytes_of(omfx::encode(omfx::migrate(text(json, json_size), options, compiles)));
    });
}

mfx_bytes* mfx_sprite_decode(const uint8_t* sprite, int64_t size, int32_t* width, int32_t* height) {
    return made([&]() -> mfx_bytes* {
        if (width == nullptr || height == nullptr) throw cenda::omformat::bounds_error("null size");
        const cenda::omformat::RgbaImage image = omfx::decode_sprite(value<omfx::EmbeddedSprite>(sprite, size));
        *width = image.width;
        *height = image.height;
        return bytes_of(std::string(reinterpret_cast<const char*>(image.pixels.data()), image.pixels.size()));
    });
}

mfx_bytes* mfx_presets(void) {
    return made([] {
        return bytes_of(omfx::encode(std::pair(mason::particles::effect_presets(), mason::particles::system_presets())));
    });
}

// ---- sprites -------------------------------------------------------------------------------------

mfx_sprites* mfx_sprites_create(int32_t cell) {
    return made([&] {
        if (cell < 1 || cell > MFX_MAX_CELL) {
            throw std::invalid_argument("sprite cell size must be in [1, " + std::to_string(MFX_MAX_CELL) + "]: " + std::to_string(cell));
        }
        return new mfx_sprites{std::make_shared<mason::particles::SpriteLayout>(cell)};
    });
}

void mfx_sprites_destroy(mfx_sprites* s) { delete s; }

int32_t mfx_sprites_add(mfx_sprites* s, const char* name, int32_t width, int32_t height, const uint32_t* rgba) {
    if (s == nullptr || name == nullptr || rgba == nullptr || width < 1 || height < 1) return null_argument();
    return contained([&] {
        if (s->layout->layer_count() >= MFX_FIRST_PROCEDURAL_FRAME) {
            throw std::invalid_argument("more than " + std::to_string(MFX_FIRST_PROCEDURAL_FRAME) + " particle sprite textures");
        }
        return s->layout->add(name, width, height, rgba);
    });
}

int32_t mfx_sprites_layer(const mfx_sprites* s, const char* name) {
    return s != nullptr && name != nullptr ? s->layout->layer_of(name) : -1;
}
int32_t mfx_sprites_count(const mfx_sprites* s) { return s != nullptr ? s->layout->layer_count() : 0; }
const uint8_t* mfx_sprites_pixels(const mfx_sprites* s) { return s != nullptr ? s->layout->pixels().data() : nullptr; }

int32_t mfx_sprites_upload(const mfx_sprites* s, uint32_t* texture) {
    if (s == nullptr || texture == nullptr) return null_argument();
    *texture = 0;
    const int32_t layers = s->layout->layer_count(), cell = s->layout->cell();
    if (layers == 0) return MFX_OK;
    if (!gl::loaded()) return fail(MFX_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
    const gl::Api& g = gl::api();
    gl::GLint most_layers = 0, most_size = 0;
    g.glGetIntegerv(gl::MAX_ARRAY_TEXTURE_LAYERS, &most_layers);
    g.glGetIntegerv(gl::MAX_TEXTURE_SIZE, &most_size);
    if (layers > most_layers || cell > most_size) {
        return fail(MFX_ERR_GL, "particle sprites need " + std::to_string(layers) + " layers of " + std::to_string(cell)
                                    + " texels; this GL allows " + std::to_string(most_layers) + " of " + std::to_string(most_size));
    }
    const mason::StateGuard guard("particle sprites");
    const cenda::render::TextureScope scope(gl::TEXTURE_2D_ARRAY);
    g.glGenTextures(1, texture);
    g.glBindTexture(gl::TEXTURE_2D_ARRAY, *texture);
    g.glTexImage3D(gl::TEXTURE_2D_ARRAY, 0, gl::RGBA8, cell, cell, layers, 0, gl::RGBA, gl::UNSIGNED_BYTE, s->layout->pixels().data());
    g.glGenerateMipmap(gl::TEXTURE_2D_ARRAY);
    const auto set = [&](gl::GLenum what, gl::GLenum to) { g.glTexParameteri(gl::TEXTURE_2D_ARRAY, what, static_cast<gl::GLint>(to)); };
    set(gl::TEXTURE_MIN_FILTER, gl::LINEAR_MIPMAP_LINEAR);
    set(gl::TEXTURE_MAG_FILTER, gl::LINEAR);
    set(gl::TEXTURE_WRAP_S, gl::CLAMP_TO_EDGE);
    set(gl::TEXTURE_WRAP_T, gl::CLAMP_TO_EDGE);
    return MFX_OK;
}

// ---- the particle system -------------------------------------------------------------------------

mfx_system* mfx_system_create(int32_t capacity, uint64_t seed) {
    return made([&] {
        if (capacity < 1 || capacity > MFX_MAX_PARTICLES) {
            throw std::invalid_argument("capacity must be in [1, " + std::to_string(MFX_MAX_PARTICLES) + "]: " + std::to_string(capacity));
        }
        return new mfx_system(capacity, seed);
    });
}

void mfx_system_destroy(mfx_system* s) { delete s; }

int32_t mfx_system_compile(mfx_system* s, const uint8_t* effect, int64_t size, const int32_t* targets, int32_t count) {
    if (s == nullptr) return null_argument();
    return contained([&] {
        const auto e = value<omfx::Effect>(effect, size);
        omfx::validate(e);
        return s->system.compile(e, ids(targets, count));
    });
}

int32_t mfx_system_replace(mfx_system* s, int32_t id, const uint8_t* effect, int64_t size, const int32_t* targets, int32_t count) {
    if (!has_effect(s, id)) return no_effect();
    return contained([&] {
        const auto e = value<omfx::Effect>(effect, size);
        omfx::validate(e);
        s->system.replace(id, e, ids(targets, count));
        return static_cast<int32_t>(MFX_OK);
    });
}

int32_t mfx_system_effect_live(const mfx_system* s, int32_t id) { return has_effect(s, id) ? s->system.effect(id).live : 0; }

int32_t mfx_system_sprites(mfx_system* s, const mfx_sprites* sprites) {
    if (s == nullptr) return null_argument();
    s->system.set_sprites(sprites != nullptr ? sprites->layout : nullptr);
    return MFX_OK;
}

int32_t mfx_system_burst(mfx_system* s, int32_t effect, double x, double y, double z, int32_t count) {
    if (!has_effect(s, effect)) return no_effect();
    return contained([&] { return s->system.burst(effect, {x, y, z}, nullptr, count, 0xFFFFFFFFU); });
}

int32_t mfx_system_burst_tinted(mfx_system* s, int32_t effect, double x, double y, double z, float dx, float dy, float dz,
                                int32_t count, uint32_t tint) {
    if (!has_effect(s, effect)) return no_effect();
    const Vec3 direction{dx, dy, dz};
    return contained([&] { return s->system.burst(effect, {x, y, z}, &direction, count, tint); });
}

int32_t mfx_system_update(mfx_system* s, float dt) {
    if (s == nullptr) return null_argument();
    return contained([&] {
        s->system.update(dt);
        return static_cast<int32_t>(MFX_OK);
    });
}

int32_t mfx_system_clear(mfx_system* s, int32_t emitters_too) {
    if (s == nullptr) return null_argument();
    if (emitters_too != 0) s->system.clear(); else s->system.clear_particles();
    return MFX_OK;
}

int32_t mfx_system_anchor(mfx_system* s, double x, double y, double z) {
    if (s == nullptr) return null_argument();
    s->system.set_anchor({x, y, z});
    return MFX_OK;
}

int32_t mfx_system_viewer(mfx_system* s, double x, double y, double z) {
    if (s == nullptr) return null_argument();
    const Point viewer{x, y, z};
    s->system.set_viewer(&viewer);
    return MFX_OK;
}

int32_t mfx_system_no_viewer(mfx_system* s) {
    if (s == nullptr) return null_argument();
    s->system.set_viewer(nullptr);
    return MFX_OK;
}

int32_t mfx_system_wind(mfx_system* s, float x, float y, float z) {
    if (s == nullptr) return null_argument();
    s->system.set_wind({x, y, z});
    return MFX_OK;
}

int32_t mfx_system_seed(mfx_system* s, uint64_t seed) {
    if (s == nullptr) return null_argument();
    s->system.set_seed(seed);
    return MFX_OK;
}

int32_t mfx_system_collider(mfx_system* s, mfx_collider collider, void* user) {
    if (s == nullptr) return null_argument();
    s->system.set_collider(collider, user);
    return MFX_OK;
}

int32_t mfx_system_gpu(mfx_system* s, int32_t on) {
    if (s == nullptr) return null_argument();
    return contained([&] {
        if (on != 0) s->system.start_gpu(); else s->system.fall_back_to_cpu();
        return static_cast<int32_t>(MFX_OK);
    });
}

int32_t mfx_system_gpu_on(const mfx_system* s) { return s != nullptr && const_cast<mfx_system*>(s)->system.gpu() != nullptr ? 1 : 0; }

int32_t mfx_system_get(const mfx_system* s, mfx_system_info* out) {
    if (s == nullptr || out == nullptr) return null_argument();
    const System& y = s->system;
    *out = {};
    out->spawned = y.spawned;
    out->dropped = y.dropped;
    out->lod_skipped = y.lod_skipped;
    out->events_dropped = y.events_dropped;
    out->memory_bytes = y.memory_bytes();
    out->live = y.live();
    out->slots = y.slots();
    out->emitters = y.emitter_count();
    out->effects = y.effect_count();
    if (const mason::particles::GpuQueue* q = const_cast<mfx_system*>(s)->system.gpu()) {
        out->gpu_requests_dropped = q->requests_dropped;
        out->gpu_events_dropped = q->events_dropped;
        out->gpu_held = q->held();
    }
    return MFX_OK;
}

int32_t mfx_system_particles(mfx_system* s, mfx_particles* out) {
    if (s == nullptr || out == nullptr) return null_argument();
    System& y = s->system;
    using namespace mason::particles;
    const auto column = [&](size_t c) { return y.columns[c].data(); };
    *out = {{column(kPx), column(kPy), column(kPz)}, {column(kVx), column(kVy), column(kVz)}, column(kAge), column(kInvLife),
            column(kRot), column(kSpin), {column(kSize0), column(kSize1)}, y.tint.data(), y.effect_id.data(), y.owner.data(), y.live(), 0};
    return MFX_OK;
}

const float* mfx_system_attribute(const mfx_system* s, const char* name) {
    if (s == nullptr || name == nullptr) return nullptr;
    const auto& names = s->system.custom_names;
    const auto at = std::find(names.begin(), names.end(), name);
    return at != names.end() ? s->system.custom[static_cast<size_t>(at - names.begin())].data() : nullptr;
}

mfx_bytes* mfx_system_program(const mfx_system* s, int32_t effect, int32_t stage, int32_t* instructions, int32_t* registers) {
    if (!has_effect(s, effect)) {
        no_effect();
        return nullptr;
    }
    const mason::particles::Programs& all = s->system.effect(effect).programs;
    const mason::particles::Program* p = stage == 1 ? &all.update : stage == 0 && all.spawn ? &*all.spawn
                                         : stage == 2 && all.emitter ? &*all.emitter : nullptr;
    if (p == nullptr) {
        fail(MFX_ERR_ARG, "the effect has no such program");
        return nullptr;
    }
    if (instructions != nullptr) *instructions = mason::particles::instruction_count(p->lane_code);
    if (registers != nullptr) *registers = p->lane_registers;
    return made([&] { return bytes_of(mason::particles::disassemble(*p)); });
}

mfx_bytes* mfx_system_kernel(const mfx_system* s, int32_t effect, const char* kernel) {
    if (kernel == nullptr || (effect >= 0 && !has_effect(s, effect))) {
        null_argument();
        return nullptr;
    }
    return made([&] {
        return bytes_of(effect < 0 ? mason::particles::merged_source(kernel)
                                   : mason::particles::kernel_source(s->system.effect(effect), kernel));
    });
}

// ---- emitters ------------------------------------------------------------------------------------

int32_t mfx_emitter_create(mfx_system* s, int32_t effect, double x, double y, double z) {
    if (!has_effect(s, effect)) return no_effect();
    return contained([&] { return s->system.create_emitter(effect, {x, y, z}); });
}

int32_t mfx_emitter_remove(mfx_system* s, int32_t id) {
    if (s == nullptr) return null_argument();
    s->system.remove_emitter(id);
    return MFX_OK;
}

int32_t mfx_emitter_position(mfx_system* s, int32_t id, double x, double y, double z) {
    return on_emitter(s, id, [&](auto& e) { e.at = {x, y, z}; });
}

int32_t mfx_emitter_direction(mfx_system* s, int32_t id, float x, float y, float z) {
    return on_emitter(s, id, [&](auto& e) {
        const float length = std::sqrt(x * x + y * y + z * z);
        e.aimed = length >= 1e-6F;
        if (e.aimed) e.direction = {x / length, y / length, z / length};
    });
}

int32_t mfx_emitter_rate(mfx_system* s, int32_t id, float scale) {
    if (!(scale >= 0.F) || !std::isfinite(scale)) return fail(MFX_ERR_INVALID, "rate scale must be finite and >= 0");
    return on_emitter(s, id, [&](auto& e) { e.rate_scale = scale; });
}

int32_t mfx_emitter_tint(mfx_system* s, int32_t id, uint32_t rgba) {
    return on_emitter(s, id, [&](auto& e) { e.tint = rgba; });
}

int32_t mfx_emitter_duration(mfx_system* s, int32_t id, float seconds, int32_t then_remove) {
    return on_emitter(s, id, [&](auto& e) {
        e.remaining = seconds;
        e.remove_when_stopped = then_remove != 0;
    });
}

int32_t mfx_emitter_active(mfx_system* s, int32_t id, int32_t active) {
    return on_emitter(s, id, [&](auto& e) { e.active = active != 0; });
}

int32_t mfx_emitter_burst(mfx_system* s, int32_t id, int32_t count) {
    if (s == nullptr) return null_argument();
    mason::particles::Emitter* e = s->system.emitter(id);
    if (e == nullptr) return 0;
    return contained([&] { return s->system.burst(*e, count); });
}

int32_t mfx_emitter_state(mfx_system* s, int32_t id) {
    const mason::particles::Emitter* e = s != nullptr ? s->system.emitter(id) : nullptr;
    return e == nullptr ? MFX_EMITTER_GONE : e->active ? MFX_EMITTER_ACTIVE : MFX_EMITTER_PAUSED;
}

// ---- the FX world --------------------------------------------------------------------------------

mfx_world* mfx_world_create(mfx_system* s, int32_t max_instances) {
    if (s == nullptr) {
        null_argument();
        return nullptr;
    }
    return made([&] {
        if (max_instances < 1 || max_instances > MFX_MAX_INSTANCES) {
            throw std::invalid_argument("maxInstances must be in [1, " + std::to_string(MFX_MAX_INSTANCES)
                                        + "]: " + std::to_string(max_instances));
        }
        auto world = std::make_unique<mfx_world>(*s, max_instances);
        s->world = std::move(world);
        return s->world.get();
    });
}

void mfx_world_destroy(mfx_world* w) {
    if (w != nullptr) w->home.world.reset();
}

int32_t mfx_world_compile(mfx_world* w, const uint8_t* fx, int64_t size, const int32_t* effects, int32_t count) {
    if (w == nullptr) return null_argument();
    return contained([&] { return w->world.compile(value<omfx::System>(fx, size), ids(effects, count)); });
}

int32_t mfx_world_play(mfx_world* w, int32_t fx, double x, double y, double z) {
    if (w == nullptr || w->world.fx(fx) == nullptr) return fail(MFX_ERR_ARG, "null world or no such FX system");
    return contained([&] {
        const int32_t slot = w->world.play(fx, {x, y, z});
        return slot >= 0 ? slot : static_cast<int32_t>(MFX_ERR_FULL);
    });
}

int32_t mfx_world_stop_all(mfx_world* w, float fade) {
    if (w == nullptr) return null_argument();
    w->world.stop_all(fade);
    return MFX_OK;
}

int32_t mfx_world_phase(mfx_world* w, int32_t phase, float dt) {
    if (w == nullptr) return null_argument();
    if (phase < MFX_PHASE_START || phase > MFX_PHASE_RETIRE) return fail(MFX_ERR_ARG, "no such phase");
    return contained([&] {
        w->world.phase(phase, dt);
        return static_cast<int32_t>(w->world.outputs.size());
    });
}

const mfx_output* mfx_world_outputs(const mfx_world* w) { return w != nullptr ? w->world.outputs.data() : nullptr; }

int32_t mfx_world_lights(mfx_world* w, const mfx_light** out) {
    if (w == nullptr || out == nullptr) return null_argument();
    return contained([&] {
        w->world.lights(w->lights);
        *out = w->lights.data();
        return static_cast<int32_t>(w->lights.size());
    });
}

int32_t mfx_world_get(const mfx_world* w, mfx_world_info* out) {
    if (w == nullptr || out == nullptr) return null_argument();
    *out = {w->world.events_dropped, w->world.events_handled, w->world.plays_refused, w->world.instance_count(), w->world.pooled()};
    return MFX_OK;
}

int32_t mfx_instance_get(mfx_world* w, int32_t slot, mfx_instance* out) {
    if (w == nullptr || out == nullptr) return null_argument();
    const mason::particles::Instance* i = w->world.instance(slot);
    if (i == nullptr) return fail(MFX_ERR_ARG, "no such instance");
    *out = {i->at.x, i->at.y, i->at.z, i->time, i->live,
            (i->in_use ? MFX_INSTANCE_IN_USE : 0) | (i->alive() ? MFX_INSTANCE_ALIVE : 0) | (i->stopping ? MFX_INSTANCE_STOPPING : 0)};
    return MFX_OK;
}

int32_t mfx_instance_move(mfx_world* w, int32_t slot, double x, double y, double z) {
    return on_instance(w, slot, [&](auto& i) { i.at = {x, y, z}; });
}

int32_t mfx_instance_set(mfx_world* w, int32_t slot, int32_t parameter, float x, float y, float z, float v) {
    return on_instance(w, slot, [&](auto& i) {
        if (parameter < 0 || static_cast<size_t>(parameter) >= i.parameters.size()) {
            throw std::invalid_argument("parameter index out of range: " + std::to_string(parameter));
        }
        i.parameters[static_cast<size_t>(parameter)] = {x, y, z, v};
        i.dirty = true;
    });
}

int32_t mfx_instance_value(mfx_world* w, int32_t slot, int32_t parameter, float out[4]) {
    return on_instance(w, slot, [&](auto& i) {
        if (out == nullptr || parameter < 0 || static_cast<size_t>(parameter) >= i.parameters.size()) {
            throw std::invalid_argument("parameter index out of range: " + std::to_string(parameter));
        }
        std::copy_n(i.parameters[static_cast<size_t>(parameter)].begin(), 4, out);
    });
}

int32_t mfx_instance_raise(mfx_world* w, int32_t slot, int32_t handler) {
    return on_instance(w, slot, [&](auto& i) {
        const mason::particles::CompiledFx& fx = *w->world.fx(i.fx);
        if (handler < 0 || static_cast<size_t>(handler) >= fx.source.handlers.size()
            || fx.source.handlers[static_cast<size_t>(handler)].trigger != omfx::EventTrigger::custom) {
            throw std::invalid_argument("no custom event handler " + std::to_string(handler));
        }
        w->world.raise(i, handler);
    });
}

int32_t mfx_instance_stop(mfx_world* w, int32_t slot, float fade) {
    return on_instance(w, slot, [&](auto& i) { World::stop(i, fade); });
}

int32_t mfx_instance_release(mfx_world* w, int32_t slot) {
    return on_instance(w, slot, [](auto& i) { i.retained = false; });
}

int32_t mfx_instance_retarget(mfx_world* w, int32_t slot, int32_t fx) {
    if (w == nullptr || w->world.fx(fx) == nullptr) return fail(MFX_ERR_ARG, "null world or no such FX system");
    bool freed = false;
    const int32_t result = on_instance(w, slot, [&](auto& i) { freed = w->world.retarget(i, fx); });
    return result != MFX_OK ? result : freed ? 1 : 0;
}

// ---- drawing -------------------------------------------------------------------------------------

mfx_batch* mfx_batch_create(void) {
    return made([] { return new mfx_batch(); });
}
void mfx_batch_destroy(mfx_batch* b) { delete b; }

int32_t mfx_batch_prepare(mfx_batch* b, mfx_system* s, const mfx_frame* frame) {
    if (b == nullptr || s == nullptr || frame == nullptr) return null_argument();
    return contained([&] { return b->own.prepare(s->system, *frame); });
}

int32_t mfx_batch_pack(const mfx_batch* b, void* records) {
    if (b == nullptr || (records == nullptr && b->shown->count() > 0)) return null_argument();
    b->shown->pack(records);
    return MFX_OK;
}

int32_t mfx_batch_get(const mfx_batch* b, mfx_batch_info* out) {
    if (b == nullptr || out == nullptr) return null_argument();
    *out = {b->shown->scratch_bytes(), b->shown->count(), b->shown->behind(), b->shown->sorted() ? 1 : 0, 0, b->shown->order()};
    return MFX_OK;
}

mfx_bytes* mfx_vertex_source(const char* vertex, const char* hooks, int32_t flags) {
    static constexpr const char* kMarker = "//@PARTICLE_LIGHT";
    return made([&] {
        const std::string glsl = hooks != nullptr ? hooks : "";
        const bool blank = glsl.find_first_not_of(" \t\r\n") == std::string::npos;
        const bool light = (flags & MFX_HOOK_LIGHT) != 0, color = (flags & MFX_HOOK_COLOR) != 0;
        if (blank == (light || color)) {
            throw std::invalid_argument(blank ? "particle shader extension declares a hook but has no GLSL"
                                              : "particle shader extension GLSL declares no hook (particleLight / particleColor)");
        }
        for (const auto& [declared, name] : {std::pair(light, "particleLight"), std::pair(color, "particleColor")}) {
            if (declared && glsl.find(name) == std::string::npos) {
                throw std::invalid_argument(std::string("particle shader extension declares ") + name + " but does not define it");
            }
        }
        std::string in = blank ? "" : glsl + "\n";
        if (!light) in += "vec3 particleLight(vec3 renderPos) { return vec3(u_ambient); }\n";
        if (!color) in += "vec4 particleColor(vec4 color, vec3 renderPos) { return color; }\n";
        if (vertex == nullptr) return bytes_of(in);
        std::string source = vertex;
        const size_t at = source.find(kMarker);
        if (at == std::string::npos) throw std::invalid_argument("the particle vertex shader lost its place for hooks");
        return bytes_of(source.replace(at, std::strlen(kMarker), in));
    });
}

mfx_renderer* mfx_renderer_create(const char* vertex, const char* fragment) {
    if (vertex == nullptr || fragment == nullptr) {
        null_argument();
        return nullptr;
    }
    if (!gl::loaded()) {
        fail(MFX_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
        return nullptr;
    }
    return made([&] { return new mfx_renderer(vertex, fragment); });
}

void mfx_renderer_destroy(mfx_renderer* r) { delete r; }

uint32_t mfx_renderer_program(const mfx_renderer* r) { return r != nullptr ? r->renderer.program() : 0; }

int32_t mfx_renderer_restores(mfx_renderer* r, int32_t restores) {
    if (r == nullptr) return null_argument();
    r->renderer.set_restores(restores != 0);
    return MFX_OK;
}

int32_t mfx_renderer_prepare(mfx_renderer* r, mfx_system* s, const mfx_frame* frame) {
    if (r == nullptr || s == nullptr || frame == nullptr) return null_argument();
    return contained([&] { return r->renderer.prepare(s->system, *frame); });
}

int32_t mfx_renderer_begin(mfx_renderer* r, int32_t part, uint32_t depth) {
    if (r == nullptr || part < MFX_DRAW_ALL || part > MFX_DRAW_FRONT) return null_argument();
    return contained([&] { return r->renderer.begin(part, depth) ? 1 : 0; });
}

int32_t mfx_renderer_end(mfx_renderer* r) {
    if (r == nullptr) return null_argument();
    return contained([&] { return r->renderer.end(); });
}

int32_t mfx_renderer_get(const mfx_renderer* r, mfx_renderer_info* out) {
    if (r == nullptr || out == nullptr) return null_argument();
    *out = r->renderer.info();
    return MFX_OK;
}

const mfx_batch* mfx_renderer_batch(const mfx_renderer* r) { return r != nullptr ? &r->batch : nullptr; }

int32_t mfx_renderer_volume(mfx_renderer* r, int32_t x, int32_t y, int32_t z, int32_t size_x, int32_t size_y, int32_t size_z,
                            const uint8_t* heights) {
    if (r == nullptr) return null_argument();
    if (r->renderer.gpu() == nullptr) return fail(MFX_ERR_STATE, "the renderer runs no GPU effects");
    if (heights != nullptr
        && (size_x <= 0 || size_y <= 0 || size_z <= 0 || int64_t{size_x} * size_y > (int64_t{1} << 26)
            || int64_t{size_x} * size_y * size_z > (int64_t{1} << 26))) {
        return fail(MFX_ERR_INVALID, "a collision volume has 1 to 2^26 cells");
    }
    const int32_t origin[3] = {x, y, z}, size[3] = {size_x, size_y, size_z};
    return contained([&] {
        r->renderer.gpu()->set_volume(origin, size, heights);
        return static_cast<int32_t>(MFX_OK);
    });
}

int32_t mfx_renderer_ground(mfx_renderer* r, double x, double z, float cell, int32_t width, int32_t depth, const float* heights) {
    if (r == nullptr) return null_argument();
    if (r->renderer.gpu() == nullptr) return fail(MFX_ERR_STATE, "the renderer runs no GPU effects");
    if (heights != nullptr && (width <= 0 || depth <= 0 || !(cell > 0.F))) {
        return fail(MFX_ERR_INVALID, "a height field needs heights and a positive cell size");
    }
    return contained([&] {
        r->renderer.gpu()->set_ground(x, z, cell, width, depth, heights);
        return static_cast<int32_t>(MFX_OK);
    });
}

int32_t mfx_renderer_event_capacity(const mfx_renderer* r, int32_t effect) {
    return r != nullptr && r->renderer.gpu() != nullptr ? r->renderer.gpu()->event_capacity(effect) : 0;
}

}  // extern "C"
