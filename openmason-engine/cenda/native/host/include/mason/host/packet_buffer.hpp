// The body of a packet: written at its end, read from its start, numbers big endian. The same bytes as Java's
// com.openmason.engine.net.PacketBuffer.
//
// Every read checks that the bytes are there, and everything with a length has a limit that is checked before memory is taken for it, so hostile
// bytes end in a PacketError and nothing else. Used by one thread at a time.
#pragma once

#include "mason/host/error.hpp"
#include "mason/host/utf8.hpp"
#include "mason/net.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mason::host {

// Bytes that are not the packet they claim to be, or a packet that breaks the limits of its own fields.
struct PacketError : Error {
    using Error::Error;
};

class PacketBuffer {
public:
    // To write. What was written can be read from the same buffer.
    PacketBuffer() = default;

    // To read. The bytes stay the caller's.
    explicit PacketBuffer(std::span<const uint8_t> view) : view_(view), viewing_(true) {}

    // ---- blobs: bytes at the end of a packet that are compressed for whoever can read that (mnt_blob_* in mason/net.h)

    // Compress for a reader of these methods (its mnt_blob_methods); 0, as at the start, = not at all.
    PacketBuffer& set_peer_methods(int32_t methods) {
        peer_methods_ = methods;
        return *this;
    }

    int32_t peer_methods() const { return peer_methods_; }

    // Leave a blob's bytes as they are, for mnt_send_blob: the socket thread compresses them.
    PacketBuffer& keep_blob_raw() {
        keep_blob_raw_ = true;
        return *this;
    }

    // Where in data() the bytes that were left raw start; -1 = there are none, and data() is the packet as it goes out.
    int32_t raw_blob_at() const { return raw_blob_at_ < 0 ? -1 : static_cast<int32_t>(raw_blob_at_ - static_cast<int64_t>(at_)); }

    // Empties it for the next packet; its memory stays. What the setters above said is forgotten.
    PacketBuffer& clear() {
        own_.clear();
        view_ = {};
        at_ = 0;
        raw_blob_at_ = -1;
        peer_methods_ = 0;
        viewing_ = keep_blob_raw_ = full_ = false;
        return *this;
    }

    // ---- writing

    void u8(uint8_t v) { *grow(1) = v; }
    void boolean(bool v) { u8(v ? 1 : 0); }
    void i16(int16_t v) { number(static_cast<uint16_t>(v)); }
    void i32(int32_t v) { number(static_cast<uint32_t>(v)); }
    void i64(int64_t v) { number(static_cast<uint64_t>(v)); }
    void f32(float v) { number(std::bit_cast<uint32_t>(v)); }
    void f64(double v) { number(std::bit_cast<uint64_t>(v)); }

    // An unsigned LEB128 number: 1 byte below 128, 5 for a negative one.
    void varint(int32_t v) {
        auto left = static_cast<uint32_t>(v);
        for (; left > 0x7F; left >>= 7) u8(static_cast<uint8_t>(left | 0x80));
        u8(static_cast<uint8_t>(left));
    }

    // Bytes without their length.
    void raw(std::span<const uint8_t> bytes) { append(bytes); }

    // UTF-8 behind its length in bytes. The limit counts UTF-16 units, as Java does.
    void string(std::string_view utf8, int32_t most_units) {
        if (const int32_t units = utf16_units(utf8); units > most_units) {
            throw PacketError("String exceeds " + std::to_string(most_units) + " chars (got " + std::to_string(units) + ")");
        }
        varint(static_cast<int32_t>(utf8.size()));
        append({reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size()});
    }

    // Bytes behind their length.
    void bytes(std::span<const uint8_t> bytes, int32_t most) {
        if (bytes.size() > static_cast<size_t>(most)) {
            throw PacketError("Byte array exceeds " + std::to_string(most) + " (got " + std::to_string(bytes.size()) + ")");
        }
        varint(static_cast<int32_t>(bytes.size()));
        append(bytes);
    }

    // Compressed when the peer reads that and it helps. The last thing in a packet.
    void blob(std::span<const uint8_t> raw, int32_t most) {
        if (raw.size() > static_cast<size_t>(most)) {
            throw PacketError("Blob exceeds " + std::to_string(most) + " (got " + std::to_string(raw.size()) + ")");
        }
        const size_t from = own_.size();
        if (keep_blob_raw_) {
            append(raw);
            raw_blob_at_ = static_cast<int64_t>(from);
        } else {
            const auto length = static_cast<int64_t>(raw.size());
            const int64_t room = mnt_blob_bound(length);
            if (room < 0) throw Error(mnt_last_error());
            uint8_t* to = grow(static_cast<size_t>(room));
            const int64_t written = mnt_blob_write(to, room, raw.data(), length, peer_methods_);
            own_.resize(from + static_cast<size_t>(written < 0 ? 0 : written));
            if (written < 0) throw Error(mnt_last_error());
        }
        full_ = true;
    }

    // ---- reading

    uint8_t read_u8() { return *take(1); }
    bool read_boolean() { return read_u8() != 0; }
    int16_t read_i16() { return static_cast<int16_t>(read_number<uint16_t>()); }
    int32_t read_i32() { return static_cast<int32_t>(read_number<uint32_t>()); }
    int64_t read_i64() { return static_cast<int64_t>(read_number<uint64_t>()); }
    float read_f32() { return std::bit_cast<float>(read_number<uint32_t>()); }
    double read_f64() { return std::bit_cast<double>(read_number<uint64_t>()); }

    // Bits that do not fit are dropped.
    int32_t read_varint() {
        uint32_t value = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const uint8_t b = read_u8();
            value |= static_cast<uint32_t>(b & 0x7F) << shift;
            if ((b & 0x80) == 0) return static_cast<int32_t>(value);
        }
        throw PacketError("VarInt too large");
    }

    // The next bytes, in the buffer's own memory.
    std::span<const uint8_t> read_raw(int32_t count) { return {take(count), static_cast<size_t>(count)}; }

    // Always well formed: broken UTF-8 is repaired as Java does it.
    std::string read_string(int32_t most_units) {
        const int32_t length = read_varint();
        if (length < 0 || length > most_units * int64_t{4}) throw PacketError("String byte length out of range: " + std::to_string(length));
        const std::span<const uint8_t> from = read_raw(length);
        std::string text = repaired_utf8({reinterpret_cast<const char*>(from.data()), from.size()});
        if (const int32_t units = utf16_units(text); units > most_units) {
            throw PacketError("String exceeds " + std::to_string(most_units) + " chars (got " + std::to_string(units) + ")");
        }
        return text;
    }

    std::vector<uint8_t> read_bytes(int32_t most) {
        const int32_t length = read_varint();
        if (length < 0 || length > most) throw PacketError("Byte array length out of range: " + std::to_string(length));
        const std::span<const uint8_t> from = read_raw(length);
        return {from.begin(), from.end()};
    }

    // What blob() was given.
    std::vector<uint8_t> read_blob(int32_t most) {
        const std::span<const uint8_t> in = data();
        int64_t length = 0, raw_length = 0;
        if (mnt_blob_measure(in.data(), static_cast<int64_t>(in.size()), most, &length, &raw_length) < 0) {
            throw PacketError("Not a blob of up to " + std::to_string(most) + " bytes");
        }
        std::vector<uint8_t> raw(static_cast<size_t>(raw_length));
        if (mnt_blob_read(in.data(), length, raw.data(), raw_length) < 0) throw PacketError("Corrupt blob");
        at_ += static_cast<size_t>(length);
        return raw;
    }

    // How many bytes were not read yet, and those bytes.
    int32_t remaining() const { return static_cast<int32_t>(all().size() - at_); }
    std::span<const uint8_t> data() const { return all().subspan(at_); }

private:
    std::span<const uint8_t> all() const { return viewing_ ? view_ : std::span<const uint8_t>(own_); }

    uint8_t* grow(size_t count) {
        if (full_) throw Error("a blob is the last thing in a packet");
        if (viewing_) throw Error("this buffer only reads");
        const size_t from = own_.size();
        own_.resize(from + count);
        return own_.data() + from;
    }

    void append(std::span<const uint8_t> bytes) {
        if (full_ || viewing_) grow(0);  // says why not
        own_.insert(own_.end(), bytes.begin(), bytes.end());
    }

    template <class T>
    void number(T v) {
        uint8_t* to = grow(sizeof(T));
        for (size_t i = 0; i < sizeof(T); i++) to[i] = static_cast<uint8_t>(v >> (8 * (sizeof(T) - 1 - i)));
    }

    const uint8_t* take(int64_t count) {
        if (count < 0 || remaining() < count) {
            throw PacketError("Truncated packet: need " + std::to_string(count) + ", have " + std::to_string(remaining()));
        }
        const uint8_t* from = all().data() + at_;
        at_ += static_cast<size_t>(count);
        return from;
    }

    template <class T>
    T read_number() {
        const uint8_t* from = take(sizeof(T));
        T v = 0;
        for (size_t i = 0; i < sizeof(T); i++) v = static_cast<T>(static_cast<T>(v << 8) | from[i]);
        return v;
    }

    std::vector<uint8_t> own_;
    std::span<const uint8_t> view_;
    size_t at_ = 0;
    int64_t raw_blob_at_ = -1;
    int32_t peer_methods_ = 0;
    bool viewing_ = false;
    bool keep_blob_raw_ = false;
    bool full_ = false;
};

}  // namespace mason::host
