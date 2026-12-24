// Shared by the parts of Mason entity replication (mason/replication.h): errors, the schema, reading
// and writing bytes, and the pose encodings both ends of the wire must agree on.
#pragma once

#include "mason/replication.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <string_view>
#include <vector>

static_assert(std::endian::native == std::endian::little, "the streams are written in native byte order");

namespace mason::replication {

int32_t fail(int32_t code, const char* text);
void clear_error();
const char* error_text();

// Runs an ABI call's body: nothing thrown leaves the library.
template <class Body>
int32_t guarded(Body&& body) {
    clear_error();
    try {
        return body();
    } catch (const std::bad_alloc&) {
        return fail(MRP_ERR_ALLOC, "out of memory");
    }
}

struct Value {
    int64_t number = 0;
    std::string text;
    bool operator==(const Value&) const = default;
};

struct Field {
    int32_t kind = MRP_INT;
    int32_t flags = 0;
    Value initial;
};

struct Type {
    std::vector<Field> fields;
    uint32_t resync = 0;  // fields sent with every absolute pose
};

using Schema = std::map<int32_t, Type>;
using Values = std::vector<Value>;

struct Pose {
    double x = 0, y = 0, z = 0;
    float yaw = 0;
};

inline bool finite(const Pose& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(p.yaw);
}

// ── bytes ───────────────────────────────────────────────────────────────────

using Bytes = std::vector<uint8_t>;

template <class T>
void put(Bytes& out, T value) {
    const auto raw = std::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
    out.insert(out.end(), raw.begin(), raw.end());
}

inline void put_bytes(Bytes& out, std::string_view data) { out.insert(out.end(), data.begin(), data.end()); }

inline void put_varint(Bytes& out, uint64_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<uint8_t>(v | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<uint8_t>(v));
}

inline void put_signed(Bytes& out, int64_t v) {
    put_varint(out, (static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63));
}

// Reads never pass the end: a short read returns zeros and clears `ok`.
struct Reader {
    const uint8_t* at;
    const uint8_t* end;
    bool ok = true;

    Reader(const void* data, int32_t bytes)
        : at(static_cast<const uint8_t*>(data)), end(at + (bytes > 0 ? bytes : 0)) {}

    [[nodiscard]] bool more() const { return ok && at != end; }

    bool need(size_t n) {
        if (ok && static_cast<size_t>(end - at) >= n) return true;
        ok = false;
        return false;
    }

    template <class T>
    T get() {
        T value{};
        if (need(sizeof(T))) {
            std::memcpy(&value, at, sizeof(T));
            at += sizeof(T);
        }
        return value;
    }

    std::string_view bytes(uint64_t n) {
        if (n > MRP_MAX_RECORD || !need(static_cast<size_t>(n))) {
            ok = false;
            return {};
        }
        const std::string_view view(reinterpret_cast<const char*>(at), static_cast<size_t>(n));
        at += n;
        return view;
    }

    uint64_t varint() {
        uint64_t v = 0;
        for (int shift = 0; shift < 70; shift += 7) {
            const uint8_t b = get<uint8_t>();
            if (!ok) return 0;
            v |= static_cast<uint64_t>(b & 0x7F) << shift;
            if ((b & 0x80) == 0) return v;
        }
        ok = false;
        return 0;
    }

    int64_t signed_varint() {
        const uint64_t v = varint();
        return static_cast<int64_t>(v >> 1) ^ -static_cast<int64_t>(v & 1);
    }

    // An id or type: 0..INT32_MAX.
    int32_t id() {
        const uint64_t v = varint();
        if (v > INT32_MAX) ok = false;
        return ok ? static_cast<int32_t>(v) : 0;
    }
};

// ── the wire ────────────────────────────────────────────────────────────────

// A stream is a row of records: a kind, the entity's id, then
//   SPAWN     type, pose, length + spawn data, mask of the fields that follow, their values
//   DESPAWN   -
//   MOVE      three position deltas and the yaw, fixed point, 16 bits each
//   ABSOLUTE  pose
//   FIELDS    mask, values
// Around everything a viewer asked to hear again, both without an id:
//   RESEND    the numbers of the common texts start over
//   RESENT    whatever was not spawned since RESEND is gone
enum Record : uint8_t { kSpawn = 1, kDespawn = 2, kMove = 3, kAbsolute = 4, kFields = 5, kResend = 6, kResent = 7 };

// A MRP_FIELD_COMMON text is a byte: 0 = a new one follows, n = the nth new one of this connection.
// Both ends number the new ones alike, until the table is full.
constexpr size_t kMaxCommon = 255;
constexpr size_t kMaxCommonBytes = 64;

// Deltas: 1/4096 unit, so +-8 units a move; yaw: 1/10 degree.
constexpr float kMoveScale = 4096.0f;
constexpr float kYawScale = 10.0f;
constexpr float kMaxMove = 7.99f;  // a margin under INT16_MAX / kMoveScale

inline int16_t fixed(float scaled) {
    const double rounded = std::floor(static_cast<double>(scaled) + 0.5);
    return static_cast<int16_t>(std::fmin(std::fmax(rounded, INT16_MIN), INT16_MAX));
}
inline int16_t encode_move(float units) { return fixed(units * kMoveScale); }
inline float decode_move(int16_t raw) { return static_cast<float>(raw) / kMoveScale; }
// Wrapped to a turn first: a yaw that is never wrapped runs out of the 16 bits.
inline int16_t encode_yaw(float degrees) { return fixed(std::fmod(degrees, 360.0f) * kYawScale); }
inline float decode_yaw(int16_t raw) { return static_cast<float>(raw) / kYawScale; }

// An axis of a position: the whole unit it is in, exact at any distance, and how far into it.
inline void put_axis(Bytes& out, double value) {
    double whole = std::fmin(std::fmax(std::floor(value), -9.0e18), 9.0e18);
    float part = static_cast<float>(std::fmin(std::fmax(value - whole, 0.0), 1.0));
    if (part >= 1.0f) {  // rounded up to the next one
        whole += 1.0;
        part = 0.0f;
    }
    put_signed(out, static_cast<int64_t>(whole));
    put(out, part);
}

inline double get_axis(Reader& in) {
    const auto whole = static_cast<double>(in.signed_varint());
    const float part = in.get<float>();
    if (!(part >= 0.0f && part < 1.0f)) in.ok = false;
    return whole + static_cast<double>(part);
}

inline void put_pose(Bytes& out, const Pose& p) {
    put_axis(out, p.x);
    put_axis(out, p.y);
    put_axis(out, p.z);
    put(out, p.yaw);
}

inline Pose get_pose(Reader& in) {
    Pose p;
    p.x = get_axis(in);
    p.y = get_axis(in);
    p.z = get_axis(in);
    p.yaw = in.get<float>();
    if (!std::isfinite(p.yaw)) in.ok = false;
    return p;
}

}  // namespace mason::replication

struct mrp_schema {
    mason::replication::Schema types;
};
