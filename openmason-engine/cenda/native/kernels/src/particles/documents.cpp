// Documents as handles (mason/particles.h): from a file's bytes straight into a particle system, an FX world and its sprites.

#include "abi_types.hpp"
#include "presets.hpp"

#include "omformat/omfx_container.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <set>

namespace omfx = cenda::omformat::omfx;
using namespace mason::particles::abi;

namespace {

uint64_t next_serial() {
    static std::atomic<uint64_t> last{0};
    return ++last;
}

const char* text_or_null(const std::optional<std::string>& s) { return s && !s->empty() ? s->c_str() : nullptr; }

template <class T>
const T* at(const std::vector<T>& all, int32_t index) {
    return index >= 0 && static_cast<size_t>(index) < all.size() ? &all[static_cast<size_t>(index)] : nullptr;
}

static_assert(sizeof(mfx_document_info) == 56 && sizeof(mfx_parameter) == 32 && sizeof(mfx_handler) == 24 && sizeof(mfx_sound) == 64);

int32_t effect_index(const omfx::Document& d, const std::string& name) {
    const auto e = std::find_if(d.effects.begin(), d.effects.end(), [&](const omfx::Effect& x) { return x.name == name; });
    if (e == d.effects.end()) throw std::invalid_argument(d.system.name + ": no effect '" + name + "'");
    return static_cast<int32_t>(e - d.effects.begin());
}

int32_t no_such_thing() { return fail(MFX_ERR_ARG, "null argument, or the document has no such thing"); }

// The textures its effects show, in the order its emitters first need them.
std::vector<std::string> textures_of(const omfx::Document& d) {
    std::vector<std::string> out;
    std::set<std::string> effects, textures;
    const std::function<void(const std::string&)> add = [&](const std::string& name) {
        if (!effects.insert(name).second) return;
        const omfx::Effect& e = d.effects[static_cast<size_t>(effect_index(d, name))];
        if (e.sprite == omfx::Sprite::texture) {
            for (const std::string& t : e.textures) {
                if (textures.insert(t).second) out.push_back(t);
            }
        }
        for (const omfx::SubEmitter& s : e.sub_emitters) add(s.effect);
    };
    for (const omfx::Emitter& e : d.system.emitters) add(e.effect);
    return out;
}

void add_texture(mfx_sprites& s, const omfx::Document& d, const std::string& name) {
    const auto own = std::find_if(d.sprites.begin(), d.sprites.end(), [&](const omfx::EmbeddedSprite& e) { return e.name == name; });
    if (own == d.sprites.end()) {
        if (s.layout->layer_of(name) < 0) s.missing.try_emplace(name, "is in no file");
        return;
    }
    if (s.layout->layer_of(name) >= 0) {
        const auto first = s.sources.find(name);
        if (first != s.sources.end() && first->second != own->bytes) {
            s.clashes.push_back("'" + name + "' of " + d.system.name + " is not the picture another FX has under that name; the first is used");
        }
        return;
    }
    cenda::omformat::RgbaImage image;
    try {
        image = omfx::decode_sprite(*own);
    } catch (const std::exception& e) {
        s.missing.insert_or_assign(name, std::string("cannot be read: ") + e.what());
        return;
    }
    if (s.layout->layer_count() >= MFX_FIRST_PROCEDURAL_FRAME) {
        throw std::invalid_argument("more than " + std::to_string(MFX_FIRST_PROCEDURAL_FRAME) + " particle sprite textures");
    }
    std::vector<uint32_t> rgba(image.pixels.size() / 4);
    for (size_t i = 0; i < rgba.size(); i++) {
        const unsigned char* p = &image.pixels[i * 4];
        rgba[i] = uint32_t{p[0]} << 24U | uint32_t{p[1]} << 16U | uint32_t{p[2]} << 8U | p[3];
    }
    s.layout->add(name, image.width, image.height, rgba.data());
    s.sources.emplace(name, own->bytes);
    s.missing.erase(name);
}

}  // namespace

mfx_document::mfx_document(omfx::Document content_, std::string object_id_)
    : content(std::move(content_)), object_id(std::move(object_id_)), serial(next_serial()) {
    for (const omfx::Emitter& e : content.system.emitters) {
        emitter_effects.push_back(effect_index(content, e.effect));
        endless = endless || e.duration == omfx::kForever || e.loops == 0;
    }
    for (const omfx::Effect& e : content.effects) gpu = gpu || e.simulation == omfx::Simulation::gpu;
}

extern "C" {

mfx_document* mfx_document_open(const uint8_t* file, int64_t size, const char* container) {
    return made([&] {
        const std::span<const std::byte> bytes = view(file, size);
        if (container != nullptr) {
            omfx::ContainedFx fx = omfx::read_container(omfx::read_container_description(container), bytes, compiles);
            return new mfx_document(std::move(fx.document), std::move(fx.object_id));
        }
        if (omfx::is_archive(bytes)) return new mfx_document(omfx::read(bytes, compiles), "");
        return new mfx_document(omfx::read_text({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, compiles), "");
    });
}

mfx_document* mfx_document_preset(const char* name, int32_t alone) {
    return made([&]() -> mfx_document* {
        const std::string wanted = name != nullptr ? name : "";
        const std::vector<omfx::Effect>& effects = mason::particles::effect_presets();
        if (alone == 0) {
            for (const omfx::Document& d : mason::particles::system_presets()) {
                if (d.system.name == wanted) return new mfx_document(d, "");
            }
        } else {
            for (const omfx::Effect& e : effects) {
                if (e.name == wanted) return new mfx_document(omfx::playing(e, omfx::default_burst(e), effects), "");
            }
        }
        throw std::invalid_argument("the engine has no FX called '" + wanted + "'");
    });
}

void mfx_document_close(mfx_document* d) { delete d; }

mfx_bytes* mfx_document_save(const mfx_document* d, const char* container) {
    return made([&] {
        if (d == nullptr) throw cenda::omformat::bounds_error("null document");
        return bytes_of(container != nullptr ? omfx::write_container(omfx::read_container_description(container), d->content)
                                             : omfx::write(d->content));
    });
}

mfx_bytes* mfx_document_text(const mfx_document* d) {
    return made([&] {
        if (d == nullptr) throw cenda::omformat::bounds_error("null document");
        return bytes_of(omfx::write_text(d->content));
    });
}

int32_t mfx_document_get(const mfx_document* d, mfx_document_info* out) {
    if (d == nullptr || out == nullptr) return null_argument();
    const omfx::System& s = d->content.system;
    const auto count = [](const auto& all) { return static_cast<int32_t>(all.size()); };
    *out = {s.name.c_str(), d->object_id.c_str(), d->content.author.c_str(), count(d->content.effects), count(s.emitters),
            count(s.parameters), count(s.handlers), count(s.cues), count(s.sounds), d->endless ? 1 : 0, d->gpu ? 1 : 0};
    return MFX_OK;
}

const char* mfx_document_effect(const mfx_document* d, int32_t index) {
    const omfx::Effect* e = d != nullptr ? at(d->content.effects, index) : nullptr;
    return e != nullptr ? e->name.c_str() : nullptr;
}

const char* mfx_document_emitter(const mfx_document* d, int32_t index, int32_t* effect) {
    const omfx::Emitter* e = d != nullptr ? at(d->content.system.emitters, index) : nullptr;
    if (e == nullptr) return nullptr;
    if (effect != nullptr) *effect = d->emitter_effects[static_cast<size_t>(index)];
    return e->name.c_str();
}

const char* mfx_document_cue(const mfx_document* d, int32_t index) {
    const omfx::Cue* c = d != nullptr ? at(d->content.system.cues, index) : nullptr;
    return c != nullptr ? c->sound.c_str() : nullptr;
}

int32_t mfx_document_parameter(const mfx_document* d, int32_t index, mfx_parameter* out) {
    const omfx::Parameter* p = d != nullptr ? at(d->content.system.parameters, index) : nullptr;
    if (p == nullptr || out == nullptr) return no_such_thing();
    static_assert(static_cast<int>(omfx::ParameterType::color) == MFX_PARAMETER_COLOR);
    *out = {p->name.c_str(), {p->value[0], p->value[1], p->value[2], p->value[3]}, static_cast<int32_t>(p->type), 0};
    return MFX_OK;
}

int32_t mfx_document_handler(const mfx_document* d, int32_t index, mfx_handler* out) {
    const omfx::EventHandler* h = d != nullptr ? at(d->content.system.handlers, index) : nullptr;
    if (h == nullptr || out == nullptr) return no_such_thing();
    *out = {h->trigger == omfx::EventTrigger::custom ? h->source.c_str() : nullptr, text_or_null(h->forward), text_or_null(h->sound)};
    return MFX_OK;
}

int32_t mfx_document_sound(const mfx_document* d, int32_t index, mfx_sound* out) {
    const omfx::Sound* s = d != nullptr ? at(d->content.system.sounds, index) : nullptr;
    if (s == nullptr || out == nullptr) return no_such_thing();
    *out = {s->event.c_str(), text_or_null(s->file), s->checksum ? s->checksum->c_str() : nullptr, text_or_null(s->resource),
            nullptr, 0, s->volume, s->pitch_min, s->pitch_max, s->variation ? 1 : 0};
    if (s->embedded()) {
        const auto file = d->content.sounds.find(*s->file);
        if (file != d->content.sounds.end()) {
            out->data = reinterpret_cast<const uint8_t*>(file->second.data());
            out->size = static_cast<int64_t>(file->second.size());
        }
    }
    return MFX_OK;
}

// ---- what is made of them ------------------------------------------------------------------------

int32_t mfx_sprites_add_document(mfx_sprites* s, const mfx_document* d) {
    if (s == nullptr || d == nullptr) return null_argument();
    return contained([&] {
        for (const std::string& name : textures_of(d->content)) add_texture(*s, d->content, name);
        s->problems.clear();
        for (const auto& [name, why] : s->missing) s->problems += "'" + name + "' " + why + "\n";
        for (const std::string& clash : s->clashes) s->problems += clash + "\n";
        if (!s->problems.empty()) s->problems.pop_back();
        return s->layout->layer_count();
    });
}

const char* mfx_sprites_problems(const mfx_sprites* s) { return s != nullptr ? s->problems.c_str() : ""; }

int32_t mfx_system_compile_document(mfx_system* s, const mfx_document* d) {
    if (s == nullptr || d == nullptr) return null_argument();
    if (const auto known = s->documents.find(d->serial); known != s->documents.end()) return known->second;
    return contained([&] {
        const int32_t first = s->system.effect_count();
        for (const omfx::Effect& e : d->content.effects) {
            std::vector<int32_t> targets;
            for (const omfx::SubEmitter& sub : e.sub_emitters) targets.push_back(first + effect_index(d->content, sub.effect));
            s->system.compile(e, std::move(targets));
        }
        s->documents.emplace(d->serial, first);
        return first;
    });
}

int32_t mfx_world_compile_document(mfx_world* w, const mfx_document* d) {
    if (w == nullptr || d == nullptr) return null_argument();
    if (const auto known = w->documents.find(d->serial); known != w->documents.end()) return known->second;
    const int32_t first = mfx_system_compile_document(&w->home, d);
    if (first < 0) return first;
    return contained([&] {
        std::vector<int32_t> effects;
        for (const int32_t e : d->emitter_effects) effects.push_back(first + e);
        const int32_t id = w->world.compile(d->content.system, std::move(effects));
        w->documents.emplace(d->serial, id);
        return id;
    });
}

}  // extern "C"
