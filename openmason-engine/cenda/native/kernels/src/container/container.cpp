// A game's asset containers as handles (mason/container.h): omformat/container.hpp behind a C ABI.

#include "mason/container.h"

#include "omformat/container.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace container = cenda::omformat::container;
using cenda::omformat::Value;

static_assert(sizeof(mct_info) == 104 && sizeof(mct_state) == 80 && sizeof(mct_variant) == 24 && sizeof(mct_sound) == 64);
static_assert(sizeof(mct_fx) == 40 && sizeof(mct_fx_parameter) == 32);

struct mct_format {
    container::Description description;
};

struct mct_file {
    // What the manifest says of a state's clip.
    struct Clip {
        std::optional<std::string> name;
        float seconds = 0, fps = 30;
        bool loops = false;
    };

    container::Contents contents;
    int32_t default_state = -1;
    std::optional<std::string> type;
    std::string notes;
    std::vector<Clip> clips;            // one for each state
    struct Sample {
        std::string entry, checksum;
    };
    std::vector<Sample> samples;        // of each sound, empty for a resource

    mutable std::mutex lock;
    mutable std::map<std::string, std::string> json;  // by pointer: what was asked for
};

namespace {

thread_local std::string last_error;

template <class Make>
auto made(const Make& make) -> decltype(make()) {
    try {
        return make();
    } catch (const std::exception& e) {
        last_error = e.what();
    }
    return nullptr;
}

const char* text(const std::string& s) { return s.empty() ? nullptr : s.c_str(); }
const char* text(const std::optional<std::string>& s) { return s ? text(*s) : nullptr; }

void put(const container::Blob& from, const uint8_t*& data, int64_t& size) {
    data = from ? reinterpret_cast<const uint8_t*>(from->data()) : nullptr;
    size = from ? static_cast<int64_t>(from->size()) : 0;
}

template <class T>
const T* at(const std::vector<T>& all, int32_t index) {
    return index >= 0 && static_cast<size_t>(index) < all.size() ? &all[static_cast<size_t>(index)] : nullptr;
}

int32_t nothing_there() {
    last_error = "null argument, or the file has no such thing";
    return -1;
}

mct_file::Clip clip_of(const Value& said) {
    mct_file::Clip out;
    out.name = container::text_at(said, "clipName");
    if (const Value* v = container::given(said, "duration")) out.seconds = static_cast<float>(container::number_of(*v));
    if (const Value* v = container::given(said, "fps")) out.fps = static_cast<float>(container::number_of(*v));
    if (const Value* v = container::given(said, "loop")) out.loops = container::flag_of(*v);
    return out;
}

}  // namespace

extern "C" {

int32_t mct_abi_version(void) { return MCT_ABI_VERSION; }
const char* mct_last_error(void) { return last_error.c_str(); }

mct_format* mct_format_read(const char* json) {
    return made([&] {
        if (json == nullptr) throw std::invalid_argument("null argument");
        std::string error;
        const auto value = cenda::omformat::parse_json(json, &error);
        if (!value) throw std::invalid_argument("asset container: " + error);
        return new mct_format{container::read_description(*value, "asset container")};
    });
}

void mct_format_destroy(mct_format* format) { delete format; }

mct_file* mct_open(const mct_format* format, const uint8_t* bytes, int64_t size, const char* name, uint32_t flags) {
    return made([&] {
        if (format == nullptr || bytes == nullptr || size < 0) throw std::invalid_argument("null argument");
        const container::Description& d = format->description;
        const auto archive = std::span(reinterpret_cast<const std::byte*>(bytes), static_cast<size_t>(size));
        std::vector<std::string> notes;
        auto file = std::make_unique<mct_file>();
        file->contents = container::read(d, archive, name != nullptr ? name : "", (flags & MCT_STRICT) != 0 ? container::Check::refuse : container::Check::note, &notes);
        const container::Contents& c = file->contents;
        for (const std::string& line : notes) file->notes += (file->notes.empty() ? "" : "\n") + line;
        if (d.states.there() && d.states.own() && !c.states.empty()) file->default_state = c.default_state;
        file->type = container::text_at(c.manifest, container::key_of(d.fields, "$type"));

        const Value& rows = c.manifest[container::key_of(d.fields, "$states")];
        const std::string clip = container::key_of(d.states.fields, "$clip");
        for (size_t i = 0; i < c.states.size(); ++i) file->clips.push_back(clip_of((*rows.array())[i][clip]));
        // The rows of a manifest that no sound could be read from are left out in both.
        const Value& sounds = c.manifest[container::key_of(d.fields, "$sounds")];
        size_t row = 0;
        for (const container::Sound& s : c.sounds) {
            while (std::ranges::find(c.odd_sounds, (*sounds.array())[row]) != c.odd_sounds.end()) ++row;
            const Value& said = (*sounds.array())[row++];
            if (s.embedded) file->samples.push_back({container::text_of(said["file"]), container::text_of(said["checksum"])});
            else file->samples.emplace_back();
        }
        return file.release();
    });
}

void mct_close(mct_file* file) { delete file; }

int32_t mct_get(const mct_file* file, mct_info* out) {
    if (file == nullptr || out == nullptr) return nothing_there();
    const container::Contents& c = file->contents;
    *out = {};
    out->id = text(c.id);
    out->name = text(c.name);
    out->type = text(file->type);
    out->notes = text(file->notes);
    put(c.content.bytes, out->content, out->content_size);
    put(c.mesh, out->mesh, out->mesh_size);
    put(c.character.bytes, out->character, out->character_size);
    out->is_model = c.model ? 1 : 0;
    out->default_state = file->default_state;
    out->states = static_cast<int32_t>(c.states.size());
    out->variants = static_cast<int32_t>(c.variants.size());
    out->sounds = static_cast<int32_t>(c.sounds.size());
    out->fx = static_cast<int32_t>(c.fx.size());
    return 0;
}

int32_t mct_state_get(const mct_file* file, int32_t index, mct_state* out) {
    const container::State* s = file != nullptr ? at(file->contents.states, index) : nullptr;
    if (s == nullptr || out == nullptr) return nothing_there();
    *out = {};
    out->name = text(s->name);
    put(s->content.bytes, out->content, out->content_size);
    put(s->mesh, out->mesh, out->mesh_size);
    put(s->clip.bytes, out->clip, out->clip_size);
    if (s->clip) {
        const mct_file::Clip& clip = file->clips[static_cast<size_t>(index)];
        out->clip_name = text(clip.name);
        out->clip_seconds = clip.seconds;
        out->clip_fps = clip.fps;
        out->clip_loops = clip.loops ? 1 : 0;
    }
    return 0;
}

int32_t mct_variant_get(const mct_file* file, int32_t index, mct_variant* out) {
    const container::Variant* v = file != nullptr ? at(file->contents.variants, index) : nullptr;
    if (v == nullptr || out == nullptr) return nothing_there();
    *out = {};
    out->name = text(v->name);
    put(v->model.bytes, out->model, out->model_size);
    return 0;
}

int32_t mct_sound_get(const mct_file* file, int32_t index, mct_sound* out) {
    const container::Sound* s = file != nullptr ? at(file->contents.sounds, index) : nullptr;
    if (s == nullptr || out == nullptr) return nothing_there();
    *out = {};
    out->event = text(s->event);
    const mct_file::Sample& sample = file->samples[static_cast<size_t>(index)];
    out->entry = text(sample.entry);
    out->checksum = text(sample.checksum);
    out->resource = text(s->resource);
    put(s->sample.bytes, out->sample, out->sample_size);
    out->volume = s->volume;
    out->pitch_min = s->pitch_min;
    out->pitch_max = s->pitch_max;
    out->variation = s->variation ? 1 : 0;
    return 0;
}

int32_t mct_fx_get(const mct_file* file, int32_t index, mct_fx* out) {
    const container::FxBinding* b = file != nullptr ? at(file->contents.fx, index) : nullptr;
    if (b == nullptr || out == nullptr) return nothing_there();
    *out = {text(b->event), text(b->fx), {b->offset[0], b->offset[1], b->offset[2]}, b->tint ? 1 : 0, static_cast<int32_t>(b->params.size()), 0};
    return 0;
}

int32_t mct_fx_parameter_get(const mct_file* file, int32_t fx, int32_t index, mct_fx_parameter* out) {
    const container::FxBinding* b = file != nullptr ? at(file->contents.fx, fx) : nullptr;
    const container::FxBinding::Param* p = b != nullptr ? at(b->params, index) : nullptr;
    if (p == nullptr || out == nullptr) return nothing_there();
    *out = {text(p->name), {p->values[0], p->values[1], p->values[2], p->values[3]}, p->components, 0};
    return 0;
}

const char* mct_json(const mct_file* file, const char* pointer) {
    return made([&]() -> const char* {
        if (file == nullptr || pointer == nullptr) throw std::invalid_argument("null argument");
        const Value& v = file->contents.manifest.at_pointer(pointer);
        if (v.is_null()) return nullptr;
        const std::scoped_lock hold(file->lock);
        const auto [found, fresh] = file->json.try_emplace(pointer);
        if (fresh) found->second = cenda::omformat::write_json(v);
        return found->second.c_str();
    });
}

}  // extern "C"
