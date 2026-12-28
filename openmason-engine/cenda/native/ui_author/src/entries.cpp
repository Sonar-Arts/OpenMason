#include "entries.hpp"

#include "json.hpp"
#include "mason/sha256.hpp"
#include "miniz.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <unordered_map>

namespace mason::ui::author {

const std::string& Bytes::sha256() const {
    if (data_->sha.empty()) data_->sha = mason::sha256(data_->bytes);
    return data_->sha;
}

Limits Limits::with_remaining(int64_t remaining) const {
    Limits out = *this;
    out.total_bytes = std::max<int64_t>(0, std::min(total_bytes, remaining));
    return out;
}

const Bytes* Entries::find(std::string_view name) const {
    const auto it = index_.find(name);
    return it == index_.end() ? nullptr : &list_[it->second].second;
}

void Entries::put(std::string name, Bytes bytes) {
    const auto [it, added] = index_.try_emplace(name, list_.size());
    if (added) list_.emplace_back(std::move(name), std::move(bytes));
    else list_[it->second].second = std::move(bytes);
}

void Entries::put_absent(std::string name, Bytes bytes) {
    if (!index_.contains(name)) put(std::move(name), std::move(bytes));
}

int64_t Entries::total_size() const {
    int64_t n = 0;
    for (const auto& [name, bytes] : list_) n += static_cast<int64_t>(bytes.size());
    return n;
}

// --- Names ------------------------------------------------------------------------------------------------

namespace {

constexpr std::size_t kMaxNameBytes = 255;
constexpr std::string_view kDevices[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                                         "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};

// Lower case of the two-byte letters of Latin, Greek, Cyrillic and Armenian, the ones file names meet.
unsigned lower(unsigned c) {
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3AB && c != 0x3A2) || (c >= 0x410 && c <= 0x42F)) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (c >= 0x531 && c <= 0x556) return c + 48;
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c == 0x178) return 0xFF;
    const bool even = (c >= 0x100 && c <= 0x137 && c != 0x130) || (c >= 0x14A && c <= 0x177) || (c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF)
                   || (c >= 0x4D0 && c <= 0x52F) || (c >= 0x1DE && c <= 0x1EF) || (c >= 0x1F8 && c <= 0x21F) || (c >= 0x222 && c <= 0x233);
    if (even) return c | 1U;
    const bool odd = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E) || (c >= 0x1CD && c <= 0x1DC) || (c >= 0x4C1 && c <= 0x4CE);
    return odd && (c & 1U) != 0 ? c + 1 : c;
}

bool manifest_first(std::string_view a, std::string_view b) {
    const bool am = a == "manifest.json", bm = b == "manifest.json";
    return am || bm ? am && !bm : a < b;
}

std::vector<const std::pair<std::string, Bytes>*> in_order(const Entries& entries) {
    std::vector<const std::pair<std::string, Bytes>*> out;
    for (const auto& e : entries) out.push_back(&e);
    std::ranges::sort(out, manifest_first, [](const auto* e) -> std::string_view { return e->first; });
    return out;
}

}  // namespace

std::string path_problem(std::string_view name) {
    if (name.empty()) return "empty name";
    if (name.size() > kMaxNameBytes) return "longer than " + std::to_string(kMaxNameBytes) + " bytes";
    if (name.starts_with('/')) return "absolute path";
    if (name.ends_with('/')) return "directory, not a file";
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7F || std::string_view("\\:*?\"<>|").contains(c)) {
            return std::string("illegal character U+00") + "0123456789ABCDEF"[u >> 4U] + "0123456789ABCDEF"[u & 15U];
        }
    }
    for (std::size_t from = 0; from <= name.size();) {
        const std::size_t to = std::min(name.find('/', from), name.size());
        const std::string segment(name.substr(from, to - from));
        from = to + 1;
        if (segment.empty()) return "empty path segment";
        if (segment == "." || segment == "..") return "'" + segment + "' segment (path traversal)";
        if (segment.starts_with('.')) return "hidden segment '" + segment + "' (source directories ignore dot-files)";
        if (segment.ends_with('.') || segment.ends_with(' ')) return "segment ends with '.' or space";
        const std::string key = collision_key(segment);
        if (std::ranges::find(kDevices, std::string_view(key).substr(0, key.find('.'))) != std::end(kDevices)) return "reserved device name '" + segment + "'";
    }
    return {};
}

std::string collision_key(std::string_view name) {
    std::string out(name);
    for (std::size_t i = 0; i < out.size(); i++) {
        const auto c = static_cast<unsigned char>(out[i]);
        if (c >= 'A' && c <= 'Z') out[i] = static_cast<char>(c + 32);
        if ((c & 0xE0U) != 0xC0U || i + 1 == out.size()) continue;
        const unsigned l = lower((c & 0x1FU) << 6U | (static_cast<unsigned char>(out[i + 1]) & 0x3FU));
        out[i] = static_cast<char>(0xC0U | l >> 6U);
        out[++i] = static_cast<char>(0x80U | (l & 0x3FU));
    }
    return out;
}

bool file_on_path(const std::string& key, const NameKeys& taken) {
    for (std::size_t i = key.find('/'); i != std::string::npos; i = key.find('/', i + 1)) if (taken.contains(key.substr(0, i))) return true;
    return false;
}

bool name_clashes(std::string_view name, const NameKeys& taken) {
    const std::string key = collision_key(name), folder = key + "/";
    if (taken.contains(key) || file_on_path(key, taken)) return true;
    const auto below = taken.lower_bound(folder);
    return below != taken.end() && below->starts_with(folder);
}

void check_paths(const std::vector<std::string>& names, Findings& d) {
    std::map<std::string, std::string> folded;
    for (const std::string& name : names) {
        if (const std::string problem = path_problem(name); !problem.empty()) {
            d.error("UNSAFE_ENTRY_PATH", name, "", problem);
            continue;
        }
        const auto [it, added] = folded.try_emplace(collision_key(name), name);
        if (!added) d.error("DUPLICATE_ENTRY", name, "", it->second == name ? "Entry appears more than once" : "Collides with '" + it->second + "' on a case-insensitive filesystem");
    }
    for (const auto& [key, name] : folded) {
        for (std::size_t slash = key.find('/'); slash != std::string::npos; slash = key.find('/', slash + 1)) {
            const auto folder = folded.find(key.substr(0, slash));
            if (folder != folded.end()) d.error("DUPLICATE_ENTRY", folder->second, "", "Is both a file and the directory of '" + name + "'");
        }
    }
}

// --- ZIP --------------------------------------------------------------------------------------------------

namespace {

constexpr uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50, kDescriptor = 0x08074b50;

// CRC-32 eight bytes at a time; miniz goes byte by byte, which was a fifth of the time to load a screen.
uint32_t crc32(std::string_view data) {
    static const auto table = [] {
        std::array<std::array<uint32_t, 256>, 8> t{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1U) != 0 ? c >> 1U ^ 0xEDB88320U : c >> 1U;
            t[0][i] = c;
        }
        for (std::size_t k = 1; k < 8; k++) for (std::size_t i = 0; i < 256; i++) t[k][i] = t[k - 1][i] >> 8U ^ t[0][t[k - 1][i] & 0xFFU];
        return t;
    }();
    const auto* p = reinterpret_cast<const unsigned char*>(data.data());
    std::size_t left = data.size();
    uint32_t c = 0xFFFFFFFFU;
    for (; left >= 8; left -= 8, p += 8) {
        c ^= uint32_t{p[0]} | uint32_t{p[1]} << 8U | uint32_t{p[2]} << 16U | uint32_t{p[3]} << 24U;
        c = table[7][c & 0xFFU] ^ table[6][c >> 8U & 0xFFU] ^ table[5][c >> 16U & 0xFFU] ^ table[4][c >> 24U] ^ table[3][p[4]] ^ table[2][p[5]] ^ table[1][p[6]] ^ table[0][p[7]];
    }
    for (; left > 0; left--, p++) c = c >> 8U ^ table[0][(c ^ *p) & 0xFFU];
    return ~c;
}

constexpr uint32_t kDosTime = 0x00210001;  // 1980-01-01 00:00:02

struct Record {  // of the central directory
    std::string name;
    uint32_t crc, size, stored_size;
    std::size_t local;
};

struct Refused {
    std::string code, entry, message;
};

class ZipReader {
public:
    ZipReader(std::string_view bytes, const Limits& limits) : a_(bytes), limits_(limits) {}

    Entries read(Findings& d) {
        if (a_.size() < 4 || le32(0) != kLocal) {
            if (a_.size() >= 4 && le32(0) == kEnd) return {};  // an empty ZIP: its manifest is what is missing
            throw Refused{"NOT_AN_ARCHIVE", "", "Not a ZIP archive"};
        }
        directory();
        tiles();
        Entries out;
        std::map<std::string, std::string> folded;
        int64_t total = 0;
        for (const Record& r : records_) {
            const bool folder = r.name.ends_with('/');
            if (const std::string problem = path_problem(folder ? r.name.substr(0, r.name.size() - 1) : r.name); !problem.empty()) throw Refused{"UNSAFE_ENTRY_PATH", r.name, problem};
            if (folder) continue;
            const auto [it, added] = folded.try_emplace(collision_key(r.name), r.name);
            if (!added) throw Refused{"DUPLICATE_ENTRY", r.name, it->second == r.name ? "Entry appears more than once" : "Collides with '" + it->second + "' on a case-insensitive filesystem"};
            std::string data = content(r, std::min(limits_.entry_bytes, limits_.total_bytes - total));
            total += static_cast<int64_t>(data.size());
            out.put(r.name, Bytes(std::move(data)));
        }
        std::vector<std::string> names;
        for (const auto& e : out) names.push_back(e.first);
        check_paths(names, d);
        return out;
    }

private:
    uint32_t byte(std::size_t i) const { return static_cast<unsigned char>(a_[i]); }
    uint32_t le16(std::size_t i) const { return byte(i) | byte(i + 1) << 8U; }
    uint32_t le32(std::size_t i) const { return le16(i) | le16(i + 2) << 16U; }
    [[noreturn]] static void damaged(const std::string& entry, const std::string& message) { throw Refused{"TRUNCATED_ARCHIVE", entry, message}; }

    void directory() {
        std::size_t end = std::string_view::npos;
        for (std::size_t i = a_.size() >= 22 ? a_.size() - 22 + 1 : 0, last = a_.size() > 22 + 0xFFFF ? a_.size() - 22 - 0xFFFF : 0; i > last;) {
            if (le32(--i) == kEnd) { end = i; break; }
        }
        if (end == std::string_view::npos) damaged("", "No end-of-central-directory record (truncated archive)");
        const uint32_t count = le16(end + 10), size = le32(end + 12), offset = le32(end + 16);
        if (count == 0xFFFF || size == 0xFFFFFFFF || offset == 0xFFFFFFFF) throw Refused{"LIMIT_EXCEEDED", "", "ZIP64 archives are not supported"};
        if (static_cast<int64_t>(count) > limits_.entries) throw Refused{"LIMIT_EXCEEDED", "", "More than " + std::to_string(limits_.entries) + " entries"};
        if (uint64_t{offset} + size > end) damaged("", "Central directory lies outside the archive");
        directory_ = offset;
        std::size_t p = offset;
        for (uint32_t i = 0; i < count; i++) {
            if (p + 46 > end || le32(p) != kCentral) damaged("", "Damaged central directory");
            const std::size_t name = le16(p + 28);
            if (p + 46 + name > end) damaged("", "Damaged central directory");
            records_.push_back({std::string(a_.substr(p + 46, name)), le32(p + 16), le32(p + 24), le32(p + 20), le32(p + 42)});
            if (!is_utf8(records_.back().name)) damaged("", "Corrupt or truncated archive: an entry name is not valid UTF-8");
            p += 46 + name + le16(p + 30) + le16(p + 32);
        }
    }

    // Every entry begins where the one before it ended, so that no reader can be shown other bytes than another.
    void tiles() const {
        std::size_t expected = 0;
        for (const Record& r : records_) {
            const std::size_t at = r.local;
            if (at != expected || at + 30 > a_.size() || le32(at) != kLocal) damaged(r.name, "Central-directory offset does not point at the next local entry");
            const std::size_t name = le16(at + 26), data = at + 30 + name + le16(at + 28);
            if (data > a_.size() || a_.substr(at + 30, name) != r.name) damaged(r.name, "Local header name differs from its central-directory record");
            std::size_t end = data + r.stored_size;
            if ((le16(at + 6) & 8U) != 0) end += end + 4 <= a_.size() && le32(end) == kDescriptor ? 16U : 12U;
            if (end > directory_) damaged(r.name, "Entry data overlaps the central directory");
            expected = end;
        }
        if (!records_.empty() && expected != directory_) damaged("", "Bytes between the last entry and the central directory");
    }

    std::string content(const Record& r, int64_t max) const {
        const auto corrupt = [&](const char* why) { damaged("", std::string("Corrupt or truncated archive: ") + why); };
        const std::size_t at = r.local;
        const uint32_t flags = le16(at + 6), method = le16(at + 8);
        const std::string_view stored = a_.substr(at + 30 + le16(at + 26) + le16(at + 28), r.stored_size);
        if ((flags & 1U) != 0) corrupt("encrypted entries are not supported");
        // A stored entry has its size twice; readers go by one of them.
        if ((flags & 8U) == 0 && (le32(at + 14) != r.crc || (method != 0 && le32(at + 18) != r.stored_size) || le32(at + 22) != r.size)) {
            damaged(r.name, "Entry content differs from its central-directory record");
        }
        std::string data;
        if (method == 0) {
            if ((flags & 8U) != 0) corrupt("only DEFLATED entries can have EXT descriptor");
            if (static_cast<int64_t>(stored.size()) > max) throw Refused{"LIMIT_EXCEEDED", r.name, "Entry exceeds the size limit"};
            data = stored;
        } else if (method == 8) {
            data = inflated(r, stored, max);
        } else {
            corrupt("unsupported compression method");
        }
        if (data.size() != r.size || crc32(data) != r.crc) {
            damaged(r.name, "Entry content differs from its central-directory record");
        }
        return data;
    }

    // In steps: what a header claims about the size is not to be trusted.
    std::string inflated(const Record& r, std::string_view in, int64_t max) const {
        std::string out;
        const auto inflator = std::make_unique<tinfl_decompressor>();
        const auto window = std::make_unique<std::array<mz_uint8, TINFL_LZ_DICT_SIZE>>();
        tinfl_init(inflator.get());
        const auto* next = reinterpret_cast<const mz_uint8*>(in.data());
        std::size_t left = in.size(), at = 0;
        while (true) {
            std::size_t read = left, written = window->size() - at;
            const tinfl_status status = tinfl_decompress(inflator.get(), next, &read, window->data(), window->data() + at, &written, 0);
            next += read;
            left -= read;
            if (static_cast<int64_t>(out.size() + written) > max) throw Refused{"LIMIT_EXCEEDED", r.name, "Entry exceeds the size limit"};
            out.append(reinterpret_cast<const char*>(window->data() + at), written);
            at = (at + written) & (window->size() - 1);
            if (status == TINFL_STATUS_DONE) break;
            if (status != TINFL_STATUS_HAS_MORE_OUTPUT) damaged("", "Corrupt or truncated archive: invalid compressed data");
        }
        if (left != 0) damaged("", "Corrupt or truncated archive: bytes after the compressed data");
        return out;
    }

    std::string_view a_;
    const Limits& limits_;
    std::vector<Record> records_;
    std::size_t directory_ = 0;
};

void put16(std::string& out, uint32_t v) { out += static_cast<char>(v & 0xFFU), out += static_cast<char>(v >> 8U & 0xFFU); }
void put32(std::string& out, uint32_t v) { put16(out, v & 0xFFFFU), put16(out, v >> 16U); }

}  // namespace

Entries read_zip(std::string_view archive, const Limits& limits, Findings& d, std::string_view what) {
    Entries out;
    try {
        out = ZipReader(archive, limits).read(d);
    } catch (const Refused& r) {
        d.error(r.code, r.entry, "", r.message);
    }
    d.throw_if_errors(what);
    return out;
}

std::string write_zip(const Entries& entries) {
    std::string out, directory;
    std::map<std::string, std::string> folded;
    for (const auto* e : in_order(entries)) {
        const auto& [name, bytes] = *e;
        if (const std::string problem = path_problem(name); !problem.empty()) throw std::invalid_argument("Invalid entry name '" + name + "': " + problem);
        const auto [it, added] = folded.try_emplace(collision_key(name), name);
        if (!added) throw std::invalid_argument("Entries '" + it->second + "' and '" + name + "' collide on a case-insensitive filesystem");
        const auto size = static_cast<uint32_t>(bytes.size());
        // Version 1.0, names in UTF-8, stored, a fixed time: the bytes follow from the entries alone.
        std::string header;
        put16(header, 10), put16(header, 0x0800), put16(header, 0), put32(header, kDosTime);
        put32(header, crc32(bytes.text()));
        put32(header, size), put32(header, size), put16(header, static_cast<uint32_t>(name.size())), put16(header, 0);
        put32(directory, kCentral), put16(directory, 10);
        directory += header;
        put16(directory, 0), put16(directory, 0), put16(directory, 0), put32(directory, 0), put32(directory, static_cast<uint32_t>(out.size()));
        directory += name;
        put32(out, kLocal);
        out.append(header).append(name).append(bytes.text());
    }
    const auto at = static_cast<uint32_t>(out.size()), count = static_cast<uint32_t>(entries.size());
    out += directory;
    put32(out, kEnd), put32(out, 0), put16(out, count), put16(out, count), put32(out, static_cast<uint32_t>(directory.size())), put32(out, at), put16(out, 0);
    return out;
}

std::string digest(const Entries& entries) {
    std::string all;
    for (const auto* e : in_order(entries)) all.append(e->first).append(1, '\0').append(e->second.sha256()).append(1, '\n');
    return mason::sha256(all);
}

}  // namespace mason::ui::author
