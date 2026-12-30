// Bytes compressed for the wire (mnt_blob_*).
#include "host.hpp"

#include <zstd.h>

#include <cstring>

using namespace mason::net;

namespace {

enum : uint8_t { kRaw = 0, kZstd = 1 };  // 2 was DEFLATE, for peers without this library

constexpr int64_t kWorthIt = 256;  // under this the head eats the gain
constexpr int kLevel = 3;

struct Head {
    uint8_t method = kRaw;
    int64_t raw = 0, stored = 0;
    size_t size = 0;  // the bytes before the stored ones
};

bool read_head(const uint8_t* at, int64_t length, int64_t max_raw, Head* out) {
    if (!at || length < 1) return false;
    const auto size = static_cast<size_t>(length);
    out->method = at[0];
    if (out->method > kZstd) return false;
    int32_t value = 0;
    size_t used = 1, n = read_varint(at + used, size - used, &value);
    if (n == 0 || value < 0 || value > max_raw) return false;
    used += n;
    out->raw = out->stored = value;
    if (out->method != kRaw) {
        if (value == 0) return false;
        n = read_varint(at + used, size - used, &value);
        if (n == 0 || value < 0 || value > max_raw) return false;
        used += n;
        out->stored = value;
    }
    out->size = used;
    return out->stored <= length - static_cast<int64_t>(used);
}

}  // namespace

extern "C" {

int32_t mnt_blob_methods(void) { return 1 << kZstd; }

int64_t mnt_blob_bound(int64_t length) {
    return length < 0 ? int64_t{MNT_ERR_ARG} : static_cast<int64_t>(ZSTD_compressBound(static_cast<size_t>(length)) + 1 + 2 * kMaxVarint);
}

int64_t mnt_blob_write(uint8_t* out, int64_t capacity, const uint8_t* raw, int64_t length, int32_t peer_methods) {
    if (!out || length < 0 || length > INT32_MAX || (length > 0 && !raw) || capacity < mnt_blob_bound(length)) return MNT_ERR_ARG;
    const auto size = static_cast<size_t>(length);
    uint8_t* at = out + 1;
    at += write_varint(at, static_cast<int32_t>(length));
    if (length >= kWorthIt && (peer_methods & (1 << kZstd)) != 0) {
        // The compressed length comes before the bytes: leave the most it can take, then move them down.
        uint8_t* const room = at + kMaxVarint;
        const size_t stored = ZSTD_compress(room, static_cast<size_t>(capacity - (room - out)), raw, size, kLevel);
        if (!ZSTD_isError(stored) && stored < size) {
            out[0] = kZstd;
            at += write_varint(at, static_cast<int32_t>(stored));
            std::memmove(at, room, stored);
            return at - out + static_cast<int64_t>(stored);
        }
    }
    out[0] = kRaw;
    if (size > 0) std::memcpy(at, raw, size);
    return at - out + length;
}

int32_t mnt_blob_measure(const uint8_t* bytes, int64_t length, int64_t max_raw, int64_t* blob_length, int64_t* raw_length) {
    Head head;
    if (!blob_length || !raw_length || !read_head(bytes, length, max_raw, &head)) return MNT_ERR_DATA;
    *blob_length = static_cast<int64_t>(head.size) + head.stored;
    *raw_length = head.raw;
    return MNT_OK;
}

int32_t mnt_blob_read(const uint8_t* bytes, int64_t blob_length, uint8_t* out, int64_t raw_length) {
    Head head;
    if (!read_head(bytes, blob_length, raw_length, &head) || head.raw != raw_length || (raw_length > 0 && !out)) return MNT_ERR_DATA;
    const uint8_t* const stored = bytes + head.size;
    if (head.method == kRaw) {
        if (raw_length > 0) std::memcpy(out, stored, static_cast<size_t>(raw_length));
        return MNT_OK;
    }
    const size_t n = ZSTD_decompress(out, static_cast<size_t>(raw_length), stored, static_cast<size_t>(head.stored));
    return ZSTD_isError(n) || n != static_cast<size_t>(raw_length) ? MNT_ERR_DATA : MNT_OK;
}

}  // extern "C"
