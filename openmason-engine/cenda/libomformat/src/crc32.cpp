// miniz's checksum (USE_EXTERNAL_MZCRC), eight bytes a step: its own takes one, a third of the time a large model took to read.

#include <miniz.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace {

using Tables = std::array<std::array<std::uint32_t, 256>, 8>;

// tables[k][b]: what the byte b does to the checksum k bytes later.
constexpr Tables make_tables() {
    Tables t{};
    for (std::uint32_t b = 0; b < 256; ++b) {
        std::uint32_t c = b;
        for (int bit = 0; bit < 8; ++bit) c = (c >> 1) ^ ((c & 1u) != 0 ? 0xEDB88320u : 0u);
        t[0][b] = c;
    }
    for (std::size_t k = 1; k < 8; ++k) {
        for (std::size_t b = 0; b < 256; ++b) t[k][b] = (t[k - 1][b] >> 8) ^ t[0][t[k - 1][b] & 0xFFu];
    }
    return t;
}

constexpr Tables kTables = make_tables();

// Little-endian, whatever the machine is.
std::uint32_t word(const std::uint8_t* p) {
    return p[0] | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
}

}  // namespace

extern "C" mz_ulong mz_crc32(mz_ulong crc, const mz_uint8* ptr, size_t buf_len) {
    if (ptr == nullptr) return MZ_CRC32_INIT;
    std::uint32_t c = ~static_cast<std::uint32_t>(crc);
    for (; buf_len >= 8; buf_len -= 8, ptr += 8) {
        const std::uint32_t a = word(ptr) ^ c, b = word(ptr + 4);
        c = kTables[7][a & 0xFFu] ^ kTables[6][(a >> 8) & 0xFFu] ^ kTables[5][(a >> 16) & 0xFFu] ^ kTables[4][a >> 24]
            ^ kTables[3][b & 0xFFu] ^ kTables[2][(b >> 8) & 0xFFu] ^ kTables[1][(b >> 16) & 0xFFu] ^ kTables[0][b >> 24];
    }
    for (; buf_len > 0; --buf_len) c = (c >> 8) ^ kTables[0][(c ^ *ptr++) & 0xFFu];
    return static_cast<std::uint32_t>(~c);
}
