// FX values as flat bytes, to hand them across the C ABI (mason/particles.h) in one piece.
//
// Little-endian, field after field in the order `fields` lists them. Numbers, booleans and enum values take 4 bytes; a
// text or a file is its length and its bytes; a list is its count and its elements; what may be missing is 1 or 0, then
// the value if it is 1.
#pragma once

#include "omformat/byte_reader.hpp"
#include "omformat/omfx.hpp"

#include <bit>
#include <type_traits>

namespace cenda::omformat::omfx {

namespace wire {

// clang-format off
template <class A> void fields(A& a, Range& v) { a(v.min, v.max); }
template <class A> void fields(A& a, SizeKey& v) { a(v.t, v.scale); }
template <class A> void fields(A& a, ColorKey& v) { a(v.t, v.rgba); }
template <class A> void fields(A& a, SubEmitter& v) { a(v.effect, v.trigger, v.count, v.rate, v.inherit); }
template <class A> void fields(A& a, Attribute& v) { a(v.name, v.type, v.initial); }
template <class A> void fields(A& a, Node& v) { a(v.id, v.op, v.inputs, v.values, v.attribute); }
template <class A> void fields(A& a, Module& v) { a(v.name, v.builtin, v.nodes); }
template <class A> void fields(A& a, StageStack& v) { a(v.stage, v.modules); }
template <class A> void fields(A& a, Graph& v) { a(v.version, v.attributes, v.stages); }
template <class A> void fields(A& a, Effect& v) {
    a(v.name, v.lifetime, v.rate, v.shape, v.radius, v.half, v.speed, v.direction, v.spread, v.gravity, v.drag, v.wind,
      v.start_size, v.end_size, v.size_keys, v.color_start, v.color_end, v.color_keys, v.color_jitter, v.fade_in, v.fade_out,
      v.additive, v.emissive, v.softness, v.orientation, v.stretch, v.rotation, v.spin, v.sprite, v.textures, v.animate,
      v.collides, v.bounce, v.friction, v.sub_emitters, v.max_live, v.priority, v.lod_distance, v.graph, v.simulation);
}
template <class A> void fields(A& a, Emitter& v) {
    a(v.name, v.effect, v.offset, v.delay, v.duration, v.loops, v.interval, v.burst, v.rate_scale, v.size_scale,
      v.speed_scale, v.tint, v.direction);
}
template <class A> void fields(A& a, Parameter& v) { a(v.name, v.type, v.value); }
template <class A> void fields(A& a, Binding& v) { a(v.parameter, v.target, v.emitter, v.scale, v.bias); }
template <class A> void fields(A& a, EventHandler& v) {
    a(v.trigger, v.source, v.spawn_into, v.count, v.inherit, v.chance, v.forward, v.sound);
}
template <class A> void fields(A& a, LightKey& v) { a(v.time, v.value); }
template <class A> void fields(A& a, Light& v) {
    a(v.color, v.intensity, v.radius, v.keys, v.loop_keys, v.flicker, v.flicker_hz, v.offset);
}
template <class A> void fields(A& a, Sound& v) {
    a(v.event, v.file, v.checksum, v.resource, v.volume, v.pitch_min, v.pitch_max, v.variation);
}
template <class A> void fields(A& a, Cue& v) { a(v.trigger, v.emitter, v.sound, v.volume); }
template <class A> void fields(A& a, System& v) {
    a(v.name, v.emitters, v.parameters, v.bindings, v.handlers, v.light, v.sounds, v.cues);
}
template <class A> void fields(A& a, EmbeddedSprite& v) { a(v.name, v.bytes); }
template <class A> void fields(A& a, Document& v) {
    a(v.author, v.system, v.effects, v.sprites, v.sounds, v.extensions, v.foreign_fields, v.extra);
}
template <class A> void fields(A& a, Atlas& v) { a(v.image, v.columns, v.rows); }
template <class A> void fields(A& a, Image& v) { a(v.state, v.bytes, v.why); }
template <class A> void fields(A& a, Migration& v) { a(v.documents, v.warnings); }
// clang-format on

class Writer {
public:
    template <class... T>
    void operator()(T&... values) {
        (put(values), ...);
    }
    Bytes out;

private:
    void word(std::uint32_t v) {
        for (unsigned shift = 0; shift < 32; shift += 8) out.push_back(static_cast<std::byte>(v >> shift));
    }
    void raw(const void* data, std::size_t size) {
        word(static_cast<std::uint32_t>(size));
        const auto* from = static_cast<const std::byte*>(data);
        out.insert(out.end(), from, from + size);
    }
    template <class T>
    void put(T& v) {
        if constexpr (std::is_same_v<T, float>) word(std::bit_cast<std::uint32_t>(v));
        else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) word(static_cast<std::uint32_t>(v));
        else fields(*this, v);
    }
    void put(std::string& v) { raw(v.data(), v.size()); }
    void put(Bytes& v) { raw(v.data(), v.size()); }
    template <class T>
    void put(std::vector<T>& v) {
        word(static_cast<std::uint32_t>(v.size()));
        for (T& e : v) put(e);
    }
    template <class T, std::size_t N>
    void put(std::array<T, N>& v) {
        for (T& e : v) put(e);
    }
    template <class T>
    void put(std::optional<T>& v) {
        word(v.has_value() ? 1 : 0);
        if (v) put(*v);
    }
    template <class A, class B>
    void put(std::pair<A, B>& v) {
        put(v.first);
        put(v.second);
    }
    void put(Files& v) {
        word(static_cast<std::uint32_t>(v.size()));
        for (auto& [path, data] : v) {
            raw(path.data(), path.size());
            put(data);
        }
    }
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> data) : in_(data) {}
    template <class... T>
    void operator()(T&... values) {
        (get(values), ...);
    }
    [[nodiscard]] bool done() const { return in_.remaining() == 0; }

private:
    // Every element takes at least a word, so a damaged count cannot ask for more than there is.
    std::size_t count() {
        const std::uint32_t n = in_.u32_le();
        if (n > in_.remaining()) throw bounds_error("FX wire: a list longer than its bytes");
        return n;
    }
    template <class T>
    void get(T& v) {
        if constexpr (std::is_same_v<T, float>) v = in_.f32_le();
        else if constexpr (std::is_same_v<T, bool>) v = in_.u32_le() != 0;
        else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) v = static_cast<T>(in_.u32_le());
        else fields(*this, v);
    }
    void get(std::string& v) { v = in_.utf8(in_.u32_le()); }
    void get(Bytes& v) {
        const auto bytes = in_.bytes(in_.u32_le());
        v.assign(bytes.begin(), bytes.end());
    }
    template <class T>
    void get(std::vector<T>& v) {
        v.resize(count());
        for (T& e : v) get(e);
    }
    template <class T, std::size_t N>
    void get(std::array<T, N>& v) {
        for (T& e : v) get(e);
    }
    template <class T>
    void get(std::optional<T>& v) {
        v.reset();
        if (in_.u32_le() != 0) get(v.emplace());
    }
    template <class A, class B>
    void get(std::pair<A, B>& v) {
        get(v.first);
        get(v.second);
    }
    void get(Files& v) {
        v.clear();
        for (std::size_t n = count(); n > 0; n--) {
            std::string path;
            get(path);
            get(v[path]);
        }
    }

    ByteReader in_;
};

}  // namespace wire

template <class T>
Bytes encode(const T& value) {
    wire::Writer w;
    w(const_cast<T&>(value));  // the field lists serve both ways; writing changes nothing
    return std::move(w.out);
}

// Throws bounds_error for bytes that are no T.
template <class T>
T decode(std::span<const std::byte> bytes) {
    wire::Reader r(bytes);
    T value{};
    r(value);
    if (!r.done()) throw bounds_error("FX wire: bytes left over");
    return value;
}

}  // namespace cenda::omformat::omfx
