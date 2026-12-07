#include "omformat/byte_reader.hpp"
#include "omformat/version.hpp"
#include "omformat/zip_archive.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

std::array<std::byte, 8> demo_bytes() {
    return {std::byte{0x01}, std::byte{0x02}, std::byte{0x03}, std::byte{0x04},
            std::byte{0x4F}, std::byte{0x4D}, std::byte{0x4F}, std::byte{0x00}};
}

// Entries of every small size come back, and none is written as "stored with a data descriptor": stream readers
// (java.util.zip.ZipInputStream) refuse that pair, and miniz produces it for 1 - 3 byte entries left to itself.
void tiny_zip_entries() {
    using cenda::omformat::ZipEntry;
    std::vector<ZipEntry> entries;
    for (std::size_t n = 0; n <= 5; ++n) {
        ZipEntry e;
        e.name = "e" + std::to_string(n) + ".bin";
        for (std::size_t i = 0; i < n; ++i) e.data.push_back(static_cast<std::byte>(0xA0 + n + i));
        entries.push_back(std::move(e));
    }
    const std::vector<std::byte> zip = cenda::omformat::write_zip(entries);
    const std::vector<ZipEntry> back = cenda::omformat::read_zip(zip);
    check(back.size() == entries.size(), "tiny zip: entry count");
    for (std::size_t i = 0; i < back.size() && i < entries.size(); ++i) {
        check(back[i].name == entries[i].name && back[i].data == entries[i].data, "tiny zip: entry round trip");
    }
    // Central directory records: PK 01 02, general purpose flags at +8, method at +10.
    std::size_t records = 0;
    for (std::size_t i = 0; i + 12 <= zip.size(); ++i) {
        if (zip[i] != std::byte{'P'} || zip[i + 1] != std::byte{'K'} || zip[i + 2] != std::byte{1} ||
            zip[i + 3] != std::byte{2}) {
            continue;
        }
        ++records;
        const unsigned flags = std::to_integer<unsigned>(zip[i + 8]) | (std::to_integer<unsigned>(zip[i + 9]) << 8);
        const unsigned method = std::to_integer<unsigned>(zip[i + 10]) | (std::to_integer<unsigned>(zip[i + 11]) << 8);
        check(!((flags & 0x8u) != 0 && method == 0), "tiny zip: no stored entry carries a data descriptor");
    }
    check(records == entries.size(), "tiny zip: central directory records");
    check(cenda::omformat::write_zip(entries) == zip, "tiny zip: deterministic");
}

} // namespace

int main() {
    tiny_zip_entries();
    using cenda::omformat::bounds_error;
    using cenda::omformat::ByteReader;

    check(!cenda::omformat::library_version().empty(), "library_version non-empty");

    const auto data = demo_bytes();

    {
        ByteReader r{data};
        check(r.u16_be() == 0x0102, "u16_be");
        check(r.u16_le() == 0x0403, "u16_le");
        check(r.utf8(3) == "OMO", "utf8");
        check(r.u8() == 0x00, "u8");
        check(r.remaining() == 0, "fully consumed");
    }

    {
        ByteReader r{data};
        check(r.u32_be() == 0x01020304u, "u32_be");
        check(r.position() == 4, "position after u32");
    }

    {
        // 0x3FC00000 big-endian == 1.5f
        const std::array<std::byte, 4> f{std::byte{0x3F}, std::byte{0xC0}, std::byte{0x00},
                                         std::byte{0x00}};
        ByteReader r{f};
        check(r.f32_be() == 1.5f, "f32_be");
    }

    {
        ByteReader r{data};
        r.skip(6);
        bool threw = false;
        try {
            (void)r.u32_be();
        } catch (const bounds_error&) {
            threw = true;
        }
        check(threw, "bounds_error on over-read");
        check(r.position() == 6, "position unchanged after failed read");
    }

    if (failures == 0) {
        std::puts("omformat_smoke: all checks passed");
        return EXIT_SUCCESS;
    }
    return EXIT_FAILURE;
}
