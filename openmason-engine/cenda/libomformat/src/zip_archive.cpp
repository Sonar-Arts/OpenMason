#include "omformat/zip_archive.hpp"

#include <miniz.h>

#include <cstring>
#include <memory>
#include <unordered_set>

namespace cenda::omformat {

namespace {

struct ReaderGuard {
    mz_zip_archive* zip;
    ~ReaderGuard() { mz_zip_reader_end(zip); }
};

struct WriterGuard {
    mz_zip_archive* zip;
    bool active = true;
    ~WriterGuard() {
        if (active) mz_zip_writer_end(zip);
    }
};

std::string zip_error(mz_zip_archive& zip) {
    return mz_zip_get_error_string(mz_zip_get_last_error(&zip));
}

// add(name, size, unpack): unpack(place) fills that many bytes and says whether it could.
template <typename Add>
void each_entry(std::span<const std::byte> archive, const Add& add) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
        throw format_error("not a zip archive: " + zip_error(zip));
    }
    ReaderGuard guard{&zip};

    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
            throw format_error("zip entry " + std::to_string(i) + ": " + zip_error(zip));
        }
        if (stat.m_is_directory) continue;
        if (stat.m_is_encrypted) throw format_error(std::string("encrypted zip entry: ") + stat.m_filename);
        if (!stat.m_is_supported) throw format_error(std::string("unsupported zip entry: ") + stat.m_filename);
        if (stat.m_uncomp_size > kMaxZipEntryBytes) {
            throw format_error(std::string("zip entry too large: ") + stat.m_filename);
        }
        const auto size = static_cast<std::size_t>(stat.m_uncomp_size);
        bool good = true;
        add(stat.m_filename, size, [&](void* place) { good = size == 0 || mz_zip_reader_extract_to_mem(&zip, i, place, size, 0) != MZ_FALSE; });
        if (!good) throw format_error(std::string("zip entry ") + stat.m_filename + ": " + zip_error(zip));
    }
}

}  // namespace

std::vector<ZipEntry> read_zip(std::span<const std::byte> archive) {
    std::vector<ZipEntry> entries;
    each_entry(archive, [&](const char* name, std::size_t size, const auto& unpack) {
        entries.push_back({name, std::vector<std::byte>(size)});
        unpack(entries.back().data.data());
    });
    return entries;
}

std::vector<std::pair<std::string, std::string>> read_zip_texts(std::span<const std::byte> archive) {
    std::vector<std::pair<std::string, std::string>> entries;
    each_entry(archive, [&](const char* name, std::size_t size, const auto& unpack) {
        entries.emplace_back(name, std::string());
        // Without zeros first: a model has megabytes. What a failed one leaves is thrown away with it.
        entries.back().second.resize_and_overwrite(size, [&](char* place, std::size_t n) {
            unpack(place);
            return n;
        });
    });
    return entries;
}

std::optional<std::string> read_zip_text(std::span<const std::byte> archive, const std::string& name) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) throw format_error("not a zip archive: " + zip_error(zip));
    ReaderGuard guard{&zip};
    const int at = mz_zip_reader_locate_file(&zip, name.c_str(), nullptr, MZ_ZIP_FLAG_CASE_SENSITIVE);
    if (at < 0) return std::nullopt;
    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(at), &stat)) throw format_error("zip entry " + name + ": " + zip_error(zip));
    if (stat.m_uncomp_size > kMaxZipEntryBytes) throw format_error("zip entry too large: " + name);
    std::string content(static_cast<std::size_t>(stat.m_uncomp_size), '\0');
    if (!content.empty() && !mz_zip_reader_extract_to_mem(&zip, static_cast<mz_uint>(at), content.data(), content.size(), 0)) {
        throw format_error("zip entry " + name + ": " + zip_error(zip));
    }
    return content;
}

std::vector<std::byte> write_zip(const std::vector<ZipEntry>& entries) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) {
        throw format_error("zip writer: " + zip_error(zip));
    }
    WriterGuard guard{&zip};

    std::unordered_set<std::string> names;
    for (const ZipEntry& entry : entries) {
        if (entry.name.empty()) throw format_error("zip entry without a name");
        if (!names.insert(entry.name).second) throw format_error("duplicate zip entry: " + entry.name);
        const std::size_t size = entry.data.size();
        mz_bool added = MZ_FALSE;
        if (size >= 1 && size <= 3) {
            // miniz STORES an entry of 1 - 3 bytes and still flags it with a data descriptor. Stream readers
            // (java.util.zip.ZipInputStream: "only DEFLATED entries can have EXT descriptor") refuse that pair,
            // so such an entry goes in as DEFLATE data instead: one final stored block (01, LEN, ~LEN, bytes).
            unsigned char block[5 + 3] = {0x01, static_cast<unsigned char>(size), 0x00,
                                          static_cast<unsigned char>(~size & 0xff), 0xff};
            std::memcpy(block + 5, entry.data.data(), size);
            const mz_uint32 crc = static_cast<mz_uint32>(
                    mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(entry.data.data()), size));
            added = mz_zip_writer_add_mem_ex(&zip, entry.name.c_str(), block, 5 + size, nullptr, 0,
                                             MZ_ZIP_FLAG_COMPRESSED_DATA, size, crc);
        } else {
            const mz_uint level =
                    static_cast<mz_uint>(entry.precompressed ? int{MZ_BEST_SPEED} : int{MZ_DEFAULT_LEVEL});
            added = mz_zip_writer_add_mem(&zip, entry.name.c_str(), entry.data.data(), size, level);
        }
        if (!added) {
            throw format_error("zip entry " + entry.name + ": " + zip_error(zip));
        }
    }

    void* buffer = nullptr;
    std::size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size)) {
        throw format_error("zip finalize: " + zip_error(zip));
    }
    std::vector<std::byte> out(size);
    if (size > 0) std::memcpy(out.data(), buffer, size);
    // finalize_heap_archive hands the buffer to the caller (it clears the state's pointer): free it here.
    zip.m_pFree(zip.m_pAlloc_opaque, buffer);
    return out;
}

}  // namespace cenda::omformat
