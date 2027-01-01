// What is behind the handles of mason/particles.h, and how its functions fail.
#pragma once

#include "fx_world.hpp"
#include "renderer.hpp"

#include "mason/particles.h"
#include "omformat/byte_reader.hpp"
#include "omformat/omfx.hpp"

#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

struct mfx_bytes {
    cenda::omformat::omfx::Bytes data;
};
struct mfx_document {
    mfx_document(cenda::omformat::omfx::Document content_, std::string object_id_);
    const cenda::omformat::omfx::Document content;
    const std::string object_id;
    const uint64_t serial;                 // no other document ever has it
    std::vector<int32_t> emitter_effects;  // which effect each emitter plays
    bool endless = false, gpu = false;
};
struct mfx_sprites {
    std::shared_ptr<mason::particles::SpriteLayout> layout;
    std::map<std::string, cenda::omformat::omfx::Bytes> sources;  // by texture: the picture it was made from
    std::map<std::string, std::string> missing;                   // by texture: why
    std::vector<std::string> clashes;
    std::string problems;
};
struct mfx_world {
    mfx_world(mfx_system& home_, int32_t max);
    mfx_system& home;
    mason::particles::World world;
    std::vector<mfx_light> lights;
    std::unordered_map<uint64_t, int32_t> documents;  // by serial: the system made of it
};
struct mfx_system {
    mfx_system(int32_t capacity, uint64_t seed) : system(capacity, seed) {}
    mason::particles::System system;
    std::unique_ptr<mfx_world> world;                 // goes first
    std::unordered_map<uint64_t, int32_t> documents;  // by serial: its first effect
};
struct mfx_renderer {
    mfx_renderer(const char* vertex, const char* fragment) : renderer(vertex, fragment) {}
    mason::particles::Renderer renderer;
};

namespace mason::particles::abi {

int32_t fail(int32_t code, const std::string& why);  // remembers it for mfx_last_error; returns the code
inline int32_t null_argument() { return fail(MFX_ERR_ARG, "null argument"); }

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

inline mfx_bytes* bytes_of(omfx::Bytes data) { return new mfx_bytes{std::move(data)}; }
inline mfx_bytes* bytes_of(const std::string& text) {
    omfx::Bytes data(text.size());
    if (!text.empty()) std::memcpy(data.data(), text.data(), text.size());
    return bytes_of(std::move(data));
}
inline std::span<const std::byte> view(const uint8_t* data, int64_t size) {
    if (data == nullptr || size < 0) throw cenda::omformat::bounds_error("null bytes");
    return {reinterpret_cast<const std::byte*>(data), static_cast<size_t>(size)};
}

// An effect runs when it compiles.
inline void compiles(const omfx::Effect& e) {
    if (e.graph) compile(e);
}

}  // namespace mason::particles::abi
